#include "message_examples.h"
#include <gtest/gtest.h>

#include "../lib/csv_reader.h"
#include "../lib/libslipstream_codec.h"
#include "../lib/networking.h"

TEST(NetworkTest, TestByteStreamSimulator) {
    const Trade trade = parseTradeString(TradeExamples::sampleTradeRow);

    ByteStreamSimulator byteStreamSimulator(trade);
    ByteStreamHandler byteStreamHandler(&byteStreamSimulator);

    Trade reconstrucedTrade{};
    byteStreamHandler.start([&reconstrucedTrade](const Message& msg)->void {
        reconstrucedTrade = get<Trade>(msg);
    });
    EXPECT_EQ(reconstrucedTrade, trade);
}
