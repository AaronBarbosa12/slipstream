#include <vector>
#include <gtest/gtest.h>

#include "../lib/csv_reader.h"
#include "../lib/libslipstream_codec.h"
#include "../lib/networking.h"
#include "message_examples.h"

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
