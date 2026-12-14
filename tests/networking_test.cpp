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

    ByteStreamSimulator byteStreamSimulator(records);
    ByteStreamHandler byteStreamHandler(&byteStreamSimulator);

    std::vector<Message> received;
    byteStreamHandler.start([&received](const Message& msg) {
        received.push_back(msg);
    });
    EXPECT_EQ(received, records);
}

TEST(NetworkTest, TestMessageTimingOffline) {
    // Make sure market data quotes are emitted at the right time
    using namespace std::chrono_literals;
    using time_point = std::chrono::time_point<std::chrono::steady_clock>;

    std::vector<std::pair<uint64_t, time_point>> records;
    MarketDataClient marketDataClient{
        std::move([&records](const Quote& quote)->void {
            records.emplace_back(quote.ts_ns, std::chrono::steady_clock::now());
        })
    };
    OrderEntryClient orderEntryClient{
        std::move([&records](const Trade& trade)->void {
            records.emplace_back(trade.ts_ns, std::chrono::steady_clock::now());
        })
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