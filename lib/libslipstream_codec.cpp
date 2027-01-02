#include "libslipstream_codec.h"

#include <string>

Quote::Quote(std::string_view symbolText, uint64_t ts_ns, uint32_t bid_qty, int64_t bid_px,
             uint32_t ask_qty, int64_t ask_px)
    : symbol{}, ts_ns(ts_ns), bid_qty(bid_qty), bid_px(bid_px), ask_qty(ask_qty), ask_px(ask_px) {

    if (symbolText.size() > sizeof(symbol)) {
        throw std::invalid_argument("Symbol exceeds maximum length: " + std::string(symbolText));
    }

    std::memcpy(symbol, symbolText.data(), symbolText.size());
}

Trade::Trade(std::string_view symbolText, uint64_t ts_ns, uint32_t qty, int64_t px, char aggressor)
    : symbol{}, ts_ns(ts_ns), qty(qty), px(px), aggressor(aggressor) {
    if (aggressor != 'B' && aggressor != 'S' && aggressor != '?') {
        throw std::invalid_argument("Trade aggressor must be 'B', 'S', or '?'");
    }
    if (symbolText.size() > sizeof(symbol)) {
        throw std::invalid_argument("Symbol exceeds maximum length: " + std::string(symbolText));
    }
    std::memcpy(symbol, symbolText.data(), symbolText.size());
    id = currentTradeId++;
}

const int64_t Trade::getTradeID() const {
    return id;
}
