//
// Created by Aaron B on 12/18/2026.
//

#ifndef SLIPSTREAM_CONFIG_H
#define SLIPSTREAM_CONFIG_H

#include <cstdint>
#include <string>

struct Config {
    std::string symbol; // Filter out trades/quotes not of this symbol
    // uint32_t maxQuantity{}; // Ceiling on any trader
    // std::string participationCap; // Fraction in range [0,1] - Cumulative executed qty must stay
    // <= cap x cumulative market volume observed since start
    uint64_t vwapWindowMs{}; // length of trailing rolling window used for vwap benchmark
    // std::string bandBps; // required edge, in basis points before you will accept a trade

    // std::string transport; // tcp, grpc, or udp

    // std::string mdHost; // host of marketData client
    // uint16_t mdPort{}; // port of marketData client

    // std::string oeHost; // host of orderEntry client
    // uint16_t oePort{}; // port of orderEntry client
};

#endif // SLIPSTREAM_CONFIG_H
