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
#include <ranges>
#include <stdexcept>

constexpr int NUM_LINES_CSV_HEADER = 21; // Lines to be skipped
constexpr auto CSV_PATH = SLIPSTREAM_CSV_PATH;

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
    // TODO: convert to time since unix epoch, otherwise there might be wrap around issues
    std::ispanstream ss{timeStampString};
    std::chrono::nanoseconds ts;
    ss >> std::chrono::parse("%H:%M:%S", ts);
    validateParsedField(ss, timeStampString, "Invalid time stamp");
    return static_cast<uint64_t>(ts.count());
}

int64_t parsePriceString(std::string_view priceString) {
    /*
     * Prices are **fixed-point signed 64-bit integers scaled by 10,000 (so `101.2500` is transmitted as `1012500`).
     * This is to avoid floating point conversion errors (.3 for example cannot be represented
     *  perfectly with floating point numbers - this will cause us to drop units
     *
     * We implement this by splitting the priceString string at the '.'
     * Example:
     *  1) 83.37 becomes int64_t wholeValue = 87 and int64_t decimalValue 37
     *  2) To convert 83.37, we perform  wholeValue * 10000 + decimalValue * 100
     *
     */
    auto parseInt = [](std::string_view inputString) -> int64_t {
        int64_t value{};
        // from_chars parses existing characters without allocating memory
        auto [ptr, ec] = std::from_chars(
            inputString.data(), inputString.data() + inputString.size(), value
        );

        // make sure the string conversion didn't fail AND we converted the whole string
        if (ec != std::errc() || (ptr != inputString.data() + inputString.size())) {
            throw std::invalid_argument("Invalid price string");
        }
        return value;
    };
    size_t decimalPos = priceString.find('.');
    if (decimalPos == std::string_view::npos) {
        throw std::invalid_argument("Invalid price string, no decimal point");
    }

    constexpr int64_t WHOLE_PART_SCALE = 10'000;
    constexpr int64_t DECIMAL_PART_SCALE = 100;

    int64_t wholeValue = parseInt(priceString.substr(0, decimalPos));
    int64_t decimalValue = parseInt(priceString.substr(decimalPos + 1));
    int64_t finalPrice = wholeValue * WHOLE_PART_SCALE + decimalValue * DECIMAL_PART_SCALE;
    return finalPrice;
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

Message parseCSVRow(std::string_view line) {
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

std::optional<Message> CsvReader::readNextRecord() {
    std::string line;
    if (std::getline(fileStream_, line)) {
        return parseCSVRow(line);
    }
    if (fileStream_.eof() && !fileStream_.bad()) {
        return std::nullopt;
    }
    throw std::runtime_error("Failed to read CSV row");
}
