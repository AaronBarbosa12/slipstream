#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

enum class FrameType : std::uint8_t {
    Quote = 1,
    Trade = 2,
    Heartbeat = 3,
    SessionControl = 4,
    NewOrder = 10
};

#pragma pack(push, 1) // Save current alignment and set to 1-byte
// TODO: Make it impossible to initialize these objects in an invalid state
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
    Quote(std::string_view symbolText, uint64_t ts_ns, uint32_t bid_qty, int64_t bid_px,
          uint32_t ask_qty, int64_t ask_px)
        : symbol{}, ts_ns(ts_ns), bid_qty(bid_qty), bid_px(bid_px), ask_qty(ask_qty),
          ask_px(ask_px) {

        if (symbolText.size() > sizeof(symbol)) {
            throw std::invalid_argument("Symbol exceeds maximum length: " +
                                        std::string(symbolText));
        }

        std::memcpy(symbol, symbolText.data(), symbolText.size());
    }
    bool operator==(const Quote&) const = default;
};

struct Trade {
    static constexpr FrameType frameType = FrameType::Trade;

    char symbol[12];
    uint64_t ts_ns; // Nanoseconds since Unix epoch
    uint32_t qty;
    int64_t px;     // Fixed point X 10,000
    char aggressor; // 'B', 'S', or '?' if unknown

    Trade() = default;
    Trade(std::string_view symbolText, uint64_t ts_ns, uint32_t qty, int64_t px, char aggressor)
        : symbol{}, ts_ns(ts_ns), qty(qty), px(px), aggressor(aggressor) {
        if (aggressor != 'B' && aggressor != 'S' && aggressor != '?') {
            throw std::invalid_argument("Trade aggressor must be 'B', 'S', or '?'");
        }
        if (symbolText.size() > sizeof(symbol)) {
            throw std::invalid_argument("Symbol exceeds maximum length: " +
                                        std::string(symbolText));
        }
        std::memcpy(symbol, symbolText.data(), symbolText.size());
        id = currentTradeId++;
    }
    bool operator==(const Trade&) const = default;

    const int64_t getTradeID() const {
        return id;
    }

  private:
    inline static constinit int currentTradeId = 0;
    int64_t id;
};

struct Heartbeat {
    static constexpr FrameType frameType = FrameType::Heartbeat;
    uint64_t ts_ns; // Nanoseconds since Unix epoch
    bool operator==(const Heartbeat&) const = default;
};

struct SessionControl {
    static constexpr FrameType frameType = FrameType::SessionControl;

    uint64_t ts_ns; // Nanoseconds since Unix epoch
    uint8_t state;  // 0= OPEN, 1 = HALT, 2 = CLOSE
    bool operator==(const SessionControl&) const = default;
};

struct NewOrder {
    static constexpr FrameType frameType = FrameType::NewOrder;

    uint64_t client_order_id; // Strictly increasing, unique per process run
    char symbol[12];
    char status;      // A = Accepted, R = Rejected
    uint64_t ts_ns;   // Your send time, either relative to the trade (harder) or absolute (easier).
    int64_t trade_id; // The ID associated with the trade that generated this NewOrder.
    char side;        //'B' or 'S'
    uint32_t qty;
    int64_t limit_px; // Fixed Point x 1000
    bool operator==(const NewOrder&) const = default;
};
#pragma pack(pop) // Restore previous alignment

template <typename T>
concept SendableMessage = requires { typename std::integral_constant<FrameType, T::frameType>; };

template <SendableMessage T> std::unique_ptr<std::byte[]> messageToByteArray(const T& message) {
    // TODO: Should we add support for big endian devices?
    if constexpr (std::endian::native != std::endian::little) {
        throw std::logic_error("Not implemented: Encoding only supported on little-endian devices");
    }
    FrameHeader frameHeader{sizeof(T), std::to_underlying(message.frameType), 1};

    std::unique_ptr<std::byte[]> bytes =
        std::make_unique<std::byte[]>(sizeof(FrameHeader) + sizeof(T));
    std::memcpy(bytes.get(), &frameHeader, sizeof(frameHeader));
    std::memcpy(bytes.get() + sizeof(frameHeader), &message, sizeof(message));
    return bytes;
}
template <SendableMessage T> size_t messageToByteArray(const T& message, std::byte* destination) {
    if constexpr (std::endian::native != std::endian::little) {
        throw std::logic_error("Encoding only supported on little-endian devices");
    }

    FrameHeader frameHeader{sizeof(T), std::to_underlying(message.frameType), 1};

    std::memcpy(destination, &frameHeader, sizeof(frameHeader));
    std::memcpy(destination + sizeof(frameHeader), &message, sizeof(T));
    return sizeof(FrameHeader) + sizeof(T);
}

template <SendableMessage T> T byteArrayToMessage(const std::byte* bytesPtr) {
    if constexpr (std::endian::native != std::endian::little) {
        throw std::logic_error("Not implemented: Decoding only supported on little-endian devices");
    }

    T message{};
    std::memcpy(&message, bytesPtr + sizeof(FrameHeader), sizeof(T));
    return message;
}

using Message = std::variant<Quote, Trade, Heartbeat, SessionControl, NewOrder>;

// See definitions in project docs
static_assert(sizeof(FrameHeader) == 4);
static_assert(sizeof(Quote) == 44);
static_assert(sizeof(Trade) == 41);
static_assert(sizeof(Heartbeat) == 8);
static_assert(sizeof(SessionControl) == 9);
static_assert(sizeof(NewOrder) == 50);