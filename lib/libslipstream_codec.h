#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include "libslipstream_codec.h"
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <utility>


enum class FrameType : std::uint8_t {
    Quote = 1,
    Trade = 2,
    Heartbeat = 3,
    SessionControl = 4,
};

#pragma pack(push, 1) // Save current alignment and set to 1-byte
struct FrameHeader {
    uint16_t body_len;
    uint8_t msg_type; //`1`=Quote, `2`=Trade, `3`=Heartbeat, `4`=SessionControl |
    uint8_t version{1};
};

struct Quote {
    static constexpr FrameType frameType = FrameType::Quote;

    char symbol[12];
    uint64_t ts_ns; // Nanoseconds since Unix epoch
    uint32_t bid_qty;
    int64_t bid_px; // Fixed point X 10,000
    uint32_t ask_qty;
    int64_t ask_px; // Fixed point X 10,000

    Quote() = default;
    Quote(std::string_view symbolText, uint64_t ts_ns, uint32_t bid_qty,
          int64_t bid_px, uint32_t ask_qty, int64_t ask_px);
};

struct Trade {
    static constexpr FrameType frameType = FrameType::Trade;

    char symbol[12];
    uint64_t ts_ns; // Nanoseconds since Unix epoch
    uint32_t qty;
    int64_t px; // Fixed point X 10,000
    char aggressor; // 'B', 'S', or '?' if unknown
    //int64_t id; TODO: ImplementTrade identifier

    Trade(std::string_view symbolText, uint64_t ts_ns, uint32_t qty,
          int64_t px, char aggressor);
};
#pragma pack(pop)     // Restore previous alignment