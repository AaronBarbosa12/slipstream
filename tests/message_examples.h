#pragma once

#include <string_view>
#include <gtest/gtest.h>

#include "../lib/libslipstream_codec.h"

namespace QuoteExamples {
    inline constexpr std::string_view sampleQuoteRow = "09:30:00.003,Q,SYNTH3,87.37,55,87.49,50,,,";

    inline void expectSampleQuote(const Quote& quote) {
        EXPECT_EQ(quote.ts_ns, 34'200'003'000'000ULL);
        EXPECT_EQ(std::string_view(quote.symbol, sizeof(quote.symbol)),
                  std::string_view("SYNTH3\0\0\0\0\0\0", 12));
        EXPECT_EQ(quote.bid_px, 873'700);
        EXPECT_EQ(quote.bid_qty, 55u);
        EXPECT_EQ(quote.ask_px, 874'900);
        EXPECT_EQ(quote.ask_qty, 50u);
    }
}

namespace TradeExamples {
    inline constexpr std::string_view sampleTradeRow = "09:30:00.190,T,SYNTH2,,,,,248.53,65,B";

    inline void expectSampleTrade(const Trade& trade) {
        EXPECT_EQ(trade.ts_ns, 34'200'190'000'000ULL);
        EXPECT_EQ(std::string_view(trade.symbol, sizeof(trade.symbol)),
                  std::string_view("SYNTH2\0\0\0\0\0\0", 12));
        EXPECT_EQ(trade.px, 2'485'300);
        EXPECT_EQ(trade.qty, 65u);
        EXPECT_EQ(trade.aggressor, 'B');
    }
}

namespace HeartbeatExamples {
    inline constexpr Heartbeat sampleHeartbeat{.ts_ns = 34'201'000'000'000ULL};

    inline void expectSampleHeartbeat(const Heartbeat& heartbeat) {
        EXPECT_EQ(heartbeat, sampleHeartbeat);
    }
}

namespace SessionControlExamples {
    inline constexpr SessionControl sampleSessionControl{
        .ts_ns = 34'202'000'000'000ULL,
        .state = 1 // HALT
    };

    inline void expectSampleSessionControl(const SessionControl& control) {
        EXPECT_EQ(control, sampleSessionControl);
    }
}

namespace NewOrderExamples {
    inline constexpr NewOrder sampleNewOrder{
        .client_order_id = 42,
        .symbol = "SYNTH2",
        .status = 'A',
        .ts_ns = 34'200'191'000'000ULL,
        .trade_id = 7,
        .side = 'B',
        .qty = 65,
        .limit_px = 2'485'300 // 248.53 scaled by 10,000
    };

    inline void expectSampleNewOrder(const NewOrder& order) {
        EXPECT_EQ(order, sampleNewOrder);
    }
}

