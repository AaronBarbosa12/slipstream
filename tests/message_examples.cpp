#include "message_examples.h"

#include <gtest/gtest.h>

void TradeExamples::expectSampleTrade(const Trade& trade) {
    EXPECT_EQ(trade.ts_ns, 1'767'259'800'190'000'000ULL);
    EXPECT_EQ(std::string_view(trade.symbol, sizeof(trade.symbol)),
              std::string_view("SYNTH2\0\0\0\0\0\0", 12));
    EXPECT_EQ(trade.px, 2'485'300);
    EXPECT_EQ(trade.qty, 65u);
    EXPECT_EQ(trade.aggressor, 'B');
}

void HeartbeatExamples::expectSampleHeartbeat(const Heartbeat& heartbeat) {
    EXPECT_EQ(heartbeat, sampleHeartbeat);
}

void SessionControlExamples::expectSampleSessionControl(const SessionControl& control) {
    EXPECT_EQ(control, sampleSessionControl);
}

void NewOrderExamples::expectSampleNewOrder(const NewOrder& order) {
    EXPECT_EQ(order, sampleNewOrder);
}
