#include "csv_reader.h"

#include <cstring>

#include <cmath>
#include <limits>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <chrono>
#include <spanstream>
#include <optional>
#include <stdexcept>

constexpr int NUM_LINES_CSV_HEADER = 21; // Lines to be skipped
constexpr uint64_t PRICE_MULTIPLIER = 10000;
constexpr auto CSV_PATH = SLIPSTREAM_CSV_PATH;
constexpr double INT64_UPPER_BOUND = 0x1p63;  // Exactly 2^63, the exclusive upper bound.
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
}

CsvFieldCursor::CsvFieldCursor(std::string_view CSVString): csvString(CSVString) {
    firstCommaPosition = -1;
    secondCommaPosition = static_cast<int>(csvString.find(','));
}

std::string_view CsvFieldCursor::next() {
    // return characters between the two commas (as a string_view)
    std::string_view next = csvString.substr(firstCommaPosition + 1, secondCommaPosition - firstCommaPosition -1);
    firstCommaPosition = secondCommaPosition;
    secondCommaPosition = static_cast<int>(csvString.find(',', firstCommaPosition + 1));
    return next;
}

void validateParsedField(std::istream& stream, std::string_view field, const char* errorMessage) {
    // We fail if the stringstreams fail bit is set OR
    // there are unread characters remaining
    if (stream.fail() || stream.peek() != std::char_traits<char>::eof()) {
        throw std::invalid_argument(std::string(errorMessage) + ": '" + std::string(field) + "'");
    }
}

uint64_t parseTimeStampString(std::string_view timeStampString) {
    std::ispanstream ss{timeStampString};
    std::chrono::nanoseconds ts;
    ss >> std::chrono::parse("%H:%M:%S", ts);
    validateParsedField(ss, timeStampString, "Invalid time stamp");
    return static_cast<uint64_t>(ts.count());
}

int64_t parsePriceString(std::string_view priceString) {
    std::ispanstream ss{priceString};
    double price;
    ss >> price;
    validateParsedField(ss, priceString, "Invalid price input");

    // Perform a separate validation to make sure the scaled value will fit in an int64_t
    const double scaledValue = PRICE_MULTIPLIER * price;
    if (!std::isfinite(scaledValue) || scaledValue < -INT64_UPPER_BOUND || scaledValue >= INT64_UPPER_BOUND) {
        throw std::invalid_argument("Price exceeds int64_t range: " + std::string(priceString));
    }

    return static_cast<int64_t>(scaledValue);
}

uint32_t parseQuantityString(std::string_view quantityString) {
    std::ispanstream ss{quantityString};
    uint32_t quantity;
    ss >> quantity;

    validateParsedField(ss, quantityString, "Invalid bid/trade quantity");

    return quantity;
}

Quote parseQuoteString(std::string_view quoteString) {
    CsvFieldCursor csvStringIterator{quoteString};

    // Extract timestamp
    std::string_view timeStampString = csvStringIterator.next();
    uint64_t ts_ns = parseTimeStampString(timeStampString);

    // Extract symbol
    csvStringIterator.next(); // Skip type
    const auto symbol = csvStringIterator.next();

    // Extract BidPrice
    std::string_view priceString = csvStringIterator.next();
    int64_t bid_px = parsePriceString(priceString);

    // Extract BidQty
    std::string_view quantityString = csvStringIterator.next();
    uint32_t bid_qty = parseQuantityString(quantityString);

    // Extract AskPrice
    priceString = csvStringIterator.next();
    int64_t ask_px = parsePriceString(priceString);

    // Extract AskQty
    quantityString = csvStringIterator.next();
    uint32_t ask_qty = parseQuantityString(quantityString);

    return Quote{symbol, ts_ns, bid_qty, bid_px, ask_qty, ask_px};
}

Trade parseTradeString(std::string_view tradeString) {
    CsvFieldCursor csvFieldCursor{tradeString};

    // Extract timestamp
    std::string_view timeStampString = csvFieldCursor.next();
    uint64_t ts_ns = parseTimeStampString(timeStampString);

    csvFieldCursor.next(); // Skip type

    // Extract symbol
    const auto symbol = csvFieldCursor.next();

    csvFieldCursor.next(); // Skip bid price
    csvFieldCursor.next(); // Skip bid qty
    csvFieldCursor.next(); // Skip ask price
    csvFieldCursor.next(); // Skip ask qty

    // Extract price
    std::string_view priceString = csvFieldCursor.next();
    int64_t px = parsePriceString(priceString);

    // Extract qty
    std::string_view quantityString = csvFieldCursor.next();
    uint32_t qty = parseQuantityString(quantityString);

    // Extract aggressor
    std::string_view aggressorStringView = csvFieldCursor.next();

    if (aggressorStringView.size() != 1) {
        throw std::invalid_argument("Trade aggressor must be one character");
    }
    return Trade{symbol, ts_ns, qty, px, aggressorStringView.front()};
}

std::variant<Quote, Trade> parseCSVRow(std::string_view line) {
    // Is the current line a quote or a trade?
    CsvFieldCursor csvFieldCursor{line};
    csvFieldCursor.next(); // skip the timestamp

    std::string_view tradeTypeString = csvFieldCursor.next();
    if (tradeTypeString == "Q") {
        return parseQuoteString(line);
    }
    else if (tradeTypeString == "T") {
        return parseTradeString(line);
    }
    else {
        throw std::runtime_error("Invalid trade type");
    }
}

CsvReader::CsvReader() {
    // Open the quotes and trades .csv
    fileStream_ = std::ifstream(CSV_PATH);
    if (!fileStream_.is_open()) {
        throw std::runtime_error("Cannot open data CSV file");
    }

    // Discard the header
    for (int i = 0; i < NUM_LINES_CSV_HEADER; i++) {
        // Ignore characters on the current line until we reach a \n (which is also discarded)
        fileStream_.ignore(
            std::numeric_limits<std::streamsize>::max(), '\n'
        );
    }
}

std::optional<std::variant<Quote, Trade>> CsvReader::readNextRecord() {
    std::string line;
    if (std::getline(fileStream_, line)) {
        return parseCSVRow(line);
    }
    if (fileStream_.eof() && !fileStream_.bad()) {
        return std::nullopt;
    }
    throw std::runtime_error("Failed to read CSV row");
}
