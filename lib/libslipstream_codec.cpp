#include "libslipstream_codec.h"

#include <bit>
#include <cstring>
#include <stdexcept>
#include <utility>

Quote::Quote(std::string_view symbolText, uint64_t ts_ns, uint32_t bid_qty,
             int64_t bid_px, uint32_t ask_qty, int64_t ask_px)
    : symbol{}, ts_ns(ts_ns), bid_qty(bid_qty), bid_px(bid_px),
      ask_qty(ask_qty), ask_px(ask_px) {
    std::memcpy(symbol, symbolText.data(), symbolText.size());
}

Trade::Trade(std::string_view symbolText, uint64_t ts_ns, uint32_t qty,
             int64_t px, char aggressor)
    : symbol{}, ts_ns(ts_ns), qty(qty), px(px), aggressor(aggressor) {
    if (aggressor != 'B' && aggressor != 'S' && aggressor != '?') {
        throw std::invalid_argument("Trade aggressor must be 'B', 'S', or '?'");
    }
    std::memcpy(symbol, symbolText.data(), symbolText.size());
    id = currentTradeId++;
}

const int64_t Trade::getTradeID () const{
    return id;
}

template <SendableMessage T>
std::vector<std::byte> messageToByteArray(const T& message){
    //TODO: Should we add support for big endian devices?
    if constexpr (std::endian::native != std::endian::little) {
        // throw std::logic_error("Not implemented: Encoding only supported on little-endian devices");
    }
    FrameHeader frameHeader{sizeof(T),  std::to_underlying(message.frameType), 1};

    std::vector<std::byte> bytes(sizeof(frameHeader) + sizeof(T));
    std::memcpy(bytes.data(), &frameHeader, sizeof(frameHeader));
    std::memcpy(bytes.data() + sizeof(frameHeader), &message, sizeof(message));
    return bytes;
}

template <SendableMessage T>
T byteArrayToMessage(const std::vector<std::byte>& bytes) {
    if constexpr(std::endian::native != std::endian::little) {
        throw std::logic_error("Not implemented: Decoding only supported on little-endian devices");
    }

    T message{};
    std::memcpy(&message, bytes.data() + sizeof(FrameHeader), sizeof(T));
    return message;
}

template std::vector<std::byte> messageToByteArray<Quote>(const Quote&);
template std::vector<std::byte> messageToByteArray<Trade>(const Trade&);
template Quote byteArrayToMessage<Quote>(const std::vector<std::byte>&);
template Trade byteArrayToMessage<Trade>(const std::vector<std::byte>&);
