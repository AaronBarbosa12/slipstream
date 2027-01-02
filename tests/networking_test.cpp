#include <gtest/gtest.h>
#include <vector>

#include "../clients/clients.h"
#include "../lib/csv_reader.h"
#include "../lib/libslipstream_codec.h"
#include "../lib/networking.h"
#include "message_examples.h"

TEST(NetworkTest, TestByteStreamSimulator) {
    // Read a few entries from the CSV and see if we can accurately read them out
    // with the ByteStreamHandler
    CsvReader reader("SYNTH3");
    std::vector<Message> records;
    for (int i = 0; i < 4; ++i) {
        const auto record = reader.readNextRecord();
        ASSERT_TRUE(record.has_value()) << "Missing CSV record " << i + 1;
        records.push_back(*record);
    }
    records.emplace_back(NewOrderExamples::sampleNewOrder);
    records.emplace_back(HeartbeatExamples::sampleHeartbeat);
    records.emplace_back(SessionControlExamples::sampleSessionControl);

    std::vector<Message> received;

    ByteStreamSimulator byteStreamSimulator(records, {}); // randomly generate some package sizes
    ByteStreamHandler byteStreamHandler(
        &byteStreamSimulator, [&received](const Message& msg) { received.push_back(msg); });

    const std::size_t totalSize = byteStreamSimulator.getSize();
    while (byteStreamHandler.processAvailableBytes(totalSize / 2) != StreamStatus::Completed) {
    }
    EXPECT_EQ(received, records);
}
namespace {
void expectReconstructedMessages(const std::vector<Message>& messages,
                                 const std::vector<size_t>& packetSizes) {
    std::vector<Message> received;

    ByteStreamSimulator byteStreamSimulator(messages, packetSizes);
    ByteStreamHandler byteStreamHandler(
        &byteStreamSimulator, [&received](const Message& msg) { received.push_back(msg); });

    const std::size_t totalSize = byteStreamSimulator.getSize();
    while (byteStreamHandler.processAvailableBytes(totalSize) != StreamStatus::Completed) {
    }

    // Verify that every message was reconstructed correctly,
    // in the original order, without duplicates or omissions.
    EXPECT_EQ(received, messages);
}
} // namespace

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
        3 * sizeof(FrameHeader) + sizeof(Quote) + sizeof(Trade) + sizeof(Heartbeat);

    expectReconstructedMessages({quote, trade, heartbeat}, {totalBytes});
}

TEST(NetworkTest, OneByteAtATime) {
    const Quote quote = parseQuoteString(QuoteExamples::sampleQuoteRow);

    constexpr size_t frameSize = sizeof(FrameHeader) + sizeof(Quote);

    // Create a vector containing 48 elements, each with value 1.
    const std::vector<size_t> packetSizes(frameSize, 1);

    expectReconstructedMessages({quote}, packetSizes);
}

TEST(NetworkTest, IncompleteFrameAtEOF) {
    // Deliver only the header of a Quote to simulate a disconnection
    ByteStreamSimulator simulator({QuoteExamples::sampleQuote}, {sizeof(FrameHeader)},
                                  false // Disable packet size validation
    );

    bool messageReceived = false;
    ByteStreamHandler handler(&simulator,
                              [&messageReceived](const Message&) { messageReceived = true; });

    auto run = [&handler, &simulator]() -> void {
        const auto byteStreamSize = simulator.getSize();
        while (handler.processAvailableBytes(byteStreamSize / 3) != StreamStatus::Completed) {
        }
    };
    EXPECT_THROW(run(), std::runtime_error);
    EXPECT_FALSE(messageReceived);
}

class TimingTestTransportStrategy : public IMessageTransportStrategy {
  private:
    std::stop_source& stopSource;
    std::vector<std::chrono::steady_clock::time_point>& arrivalTimes;
    std::vector<std::chrono::nanoseconds>& expectedFlightTimes;

  public:
    TimingTestTransportStrategy(std::stop_source& stopSource,
                                std::vector<std::chrono::steady_clock::time_point>& arrivalTimes,
                                std::vector<std::chrono::nanoseconds>& expectedFlightTimes)
        : stopSource{stopSource}, arrivalTimes(arrivalTimes),
          expectedFlightTimes(expectedFlightTimes) {}

    virtual void send(const Message& message) override {
        arrivalTimes.push_back(std::chrono::steady_clock::now());

        // Stop replay after receiving all expected messages.
        if (arrivalTimes.size() == expectedFlightTimes.size()) {
            stopSource.request_stop();
        }
    }
};
TEST(NetworkTest, TestMessageTimingOffline) {
    // Make sure market data quotes are emitted at the right time
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    constexpr int numEntriesToRead = 5;

    // Read the first `numEntriesToRead` entries - compute how long
    // it should take to receive each message first, extract their timestamps.
    std::string symbol = "SYNTH2";
    CsvReader csvReader{symbol};
    std::vector<std::chrono::nanoseconds> expectedFlightTimes{numEntriesToRead};
    for (auto& timestamp : expectedFlightTimes) {
        const auto record = csvReader.readNextRecord();
        ASSERT_TRUE(record.has_value());

        timestamp = std::visit(
            [](const auto& message) { return std::chrono::nanoseconds{message.ts_ns}; }, *record);
    }

    // Calculate the expected elapsed time relative to the first message.
    std::ranges::transform(
        expectedFlightTimes, expectedFlightTimes.begin(),
        [first = expectedFlightTimes.front()](const auto& timestamp) { return timestamp - first; });

    // Perform the actual timing experiment
    std::vector<Clock::time_point> arrivalTimes;
    std::stop_source stopSource;

    TimingTestTransportStrategy marketDataTransportStrategy{stopSource, arrivalTimes,
                                                            expectedFlightTimes};
    TimingTestTransportStrategy orderEntryTransportStrategy{stopSource, arrivalTimes,
                                                            expectedFlightTimes};
    MessageClients clients{symbol, marketDataTransportStrategy, orderEntryTransportStrategy};
    clients.run(stopSource.get_token());

    ASSERT_EQ(arrivalTimes.size(), expectedFlightTimes.size());

    for (size_t i = 0; i < arrivalTimes.size(); ++i) {
        const auto elapsed = arrivalTimes[i] - arrivalTimes.front();

        // Provided times in .csv are only accurate up to 1ms - which we use as our tolerance
        EXPECT_LE(std::chrono::abs(elapsed - expectedFlightTimes[i]), 1ms)
            << "Incorrect timing for message " << i;
    }
}
