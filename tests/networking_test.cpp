#include <vector>
#include <gtest/gtest.h>

#include "../lib/csv_reader.h"
#include "../lib/libslipstream_codec.h"
#include "../lib/networking.h"
#include "message_examples.h"
#include "../clients/clients.h"

TEST(NetworkTest, TestByteStreamSimulator) {
    // Read a few entries from the CSV and see if we can accurately read them out
    // with the ByteStreamHandler
    CsvReader reader;
    std::vector<Message> records;
    for (int i = 0; i < 4; ++i) {
        const auto record = reader.readNextRecord();
        ASSERT_TRUE(record.has_value()) << "Missing CSV record " << i + 1;
        records.push_back(*record);
    }
    records.emplace_back(NewOrderExamples::sampleNewOrder);
    records.emplace_back(HeartbeatExamples::sampleHeartbeat);
    records.emplace_back(SessionControlExamples::sampleSessionControl);

    ByteStreamSimulator byteStreamSimulator(records, {}); // randomly generate some package sizes
    ByteStreamHandler byteStreamHandler(&byteStreamSimulator);

    std::vector<Message> received;
    byteStreamHandler.start([&received](const Message& msg) {
        received.push_back(msg);
    });
    EXPECT_EQ(received, records);
}
namespace {
    void expectReconstructedMessages(
        const std::vector<Message>& messages,
        const std::vector<size_t>& packetSizes
    ) {
        ByteStreamSimulator simulator(messages, packetSizes);
        ByteStreamHandler handler(&simulator);

        std::vector<Message> received;

        handler.start([&received](const Message& msg) {
            received.push_back(msg);
        });

        // Verify that every message was reconstructed correctly,
        // in the original order, without duplicates or omissions.
        EXPECT_EQ(received, messages);
    }
}

TEST(NetworkTest, FragmentedHeader) {
    const Quote quote = parseQuoteString(QuoteExamples::sampleQuoteRow);

    // Read 1: First two bytes of the four-byte header.
    // Read 2: Remaining two header bytes and entire body.
    expectReconstructedMessages({quote}, {2, 46});
}

TEST(NetworkTest, FragmentedBody) {
    const Quote quote = parseQuoteString(QuoteExamples::sampleQuoteRow);

    // Read 1: Entire header and first 10 bytes of the body.
    // Read 2: Next 20 bytes of the body.
    // Read 3: Remaining 14 bytes of the body.
    expectReconstructedMessages({quote}, {14, 20, 14});
}

TEST(NetworkTest, MultipleMessagesSingleRead) {
    const Quote quote = parseQuoteString(QuoteExamples::sampleQuoteRow);
    const Trade trade = parseTradeString(TradeExamples::sampleTradeRow);
    const Heartbeat heartbeat = HeartbeatExamples::sampleHeartbeat;

    // Deliver all three complete frames in a single read.
    constexpr size_t totalBytes =
        3 * sizeof(FrameHeader) +
        sizeof(Quote) +
        sizeof(Trade) +
        sizeof(Heartbeat);

    expectReconstructedMessages({quote, trade, heartbeat}, {totalBytes});
}

TEST(NetworkTest, OneByteAtATime) {
    const Quote quote = parseQuoteString(QuoteExamples::sampleQuoteRow);

    constexpr size_t frameSize = sizeof(FrameHeader) + sizeof(Quote);

    // Create a vector containing 48 elements, each with value 1.
    const std::vector<size_t> packetSizes(frameSize, 1);

    expectReconstructedMessages({quote}, packetSizes);
}

TEST(NetworkTest, TestMessageTimingOffline) {
    // Make sure market data quotes are emitted at the right time
    using namespace std::chrono_literals;
    using time_point = std::chrono::time_point<std::chrono::steady_clock>;

    std::vector<std::pair<uint64_t, time_point>> records;
    MarketDataClient marketDataClient{
        [&records](std::span<const std::byte> byteView)->void {
            //simply decode the quote. later on we'll check if the
            Quote quote = byteArrayToMessage<Quote>(byteView.data());
            records.emplace_back(quote.ts_ns, std::chrono::steady_clock::now());
        }
    };

    OrderEntryClient orderEntryClient{
        [&records](std::span<const std::byte> byteView)->void {
            //simply decode the trade. later on we'll check if the
            Trade quote = byteArrayToMessage<Trade>(byteView.data());
            records.emplace_back(quote.ts_ns, std::chrono::steady_clock::now());
        }
    };
    CsvReader csvReader{};

    TradeQuoteEmitter tradeQuoteEmitter{&csvReader, &marketDataClient, &orderEntryClient};
    std::jthread emitterThread([&tradeQuoteEmitter](std::stop_token token) {
        tradeQuoteEmitter.run(token);
    });
    std::this_thread::sleep_for(5s);
    emitterThread.request_stop();
    emitterThread.join();

    for (auto& [messageTimestamp, actualDepartureTime] : records) {
        std::chrono::nanoseconds expectedFlightTime = std::chrono::nanoseconds(messageTimestamp) - tradeQuoteEmitter.firstMessageTime.value();
        std::chrono::nanoseconds actualFlightTime = actualDepartureTime - tradeQuoteEmitter.startTime;
        // Timestamps are only accurate up to a millisecond
        // Therefore the actual flight time should be within one millisecond of the expected flight time
        ASSERT_NEAR(expectedFlightTime.count(), actualFlightTime.count(), 1e6);
    }
}
