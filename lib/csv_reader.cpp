#include "csv_reader.h"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fcntl.h> // open(), O_RDONLY
#include <iostream>
#include <limits>
#include <spanstream>
#include <stdexcept>
#include <sys/mman.h> // mmap(), munmap(), madvise()
#include <sys/stat.h> // fstat(), struct stat
#include <unistd.h>   // close()

constexpr int NUM_LINES_CSV_HEADER = 21; // Lines to be skipped
constexpr auto CSV_PATH = SLIPSTREAM_CSV_PATH;
// CSV only provides a time of day.
// Assume all events occurred starting on Jan 1st 2026
// TODO: INCORRECT IMPLEMENTATION - convert to unix time!!
const std::chrono::sys_days TRADE_STARTING_DATE = {std::chrono::year{2026} / std::chrono::January /
                                                   1};
void validateStreamExtraction(std::istream& stream, std::string_view field,
                              const char* errorMessage) {
    // We fail if the stringstreams fail bit is set OR
    // there are unread characters remaining
    if (stream.fail() || stream.peek() != std::char_traits<char>::eof()) {
        throw std::invalid_argument(std::string(errorMessage) + ": '" + std::string(field) + "'");
    }
}

uint64_t parseTimeStampString(std::string_view timeStampString) {
    std::ispanstream ss{timeStampString};
    std::chrono::nanoseconds timeOfDay;
    ss >> std::chrono::parse("%H:%M:%S", timeOfDay);
    validateStreamExtraction(ss, timeStampString, "Invalid time stamp");

    const auto timestamp = TRADE_STARTING_DATE + timeOfDay;
    // Return the number of nanoseconds since the Unix epoch.
    return static_cast<uint64_t>(timestamp.time_since_epoch().count());
}

int64_t parsePriceString(std::string_view priceString) {
    /*
     * Prices are **fixed-point signed 64-bit integers scaled by 10,000 (so `101.2500` is
     * transmitted as `1012500`). This is to avoid floating point conversion errors (.3 for example
     * cannot be represented perfectly with floating point numbers - this will cause us to drop
     * units)
     *
     * We implement this by splitting the priceString string at the '.' character and combining the
     * two halves
     *
     * NOTE: Assume the prices have format $$---.xx --> Meaning only TWO decimal places
     */
    const size_t decimalPos = priceString.find('.');

    if (decimalPos == std::string_view::npos ||     // No decimal place at all
        priceString.size() - decimalPos - 1 != 2) { // Assume exactly two decimal places in string
        throw std::invalid_argument("Expected exactly two decimal places, received '" +
                                    std::string(priceString) + "'");
    }

    auto parseIntString = [](std::string_view priceString) -> int64_t {
        std::ispanstream ss{priceString};
        int64_t value;
        ss >> value;
        validateStreamExtraction(ss, priceString, "Invalid price value");

        if (value < 0) {
            throw std::invalid_argument("Negative Prices not allowed" + std::string(priceString) +
                                        "'");
        }
        return value;
    };

    auto wholeValue = parseIntString(priceString.substr(0, decimalPos));
    auto decimalValue = parseIntString(priceString.substr(decimalPos + 1));

    constexpr int64_t WHOLE_PART_SCALE = 10'000;
    constexpr int64_t DECIMAL_PART_SCALE = 100;
    constexpr int64_t MAX_PRICE = std::numeric_limits<int64_t>::max();

    // Safe to multiply because decimalValue is restricted to two digits (0–99).
    const int64_t scaledDecimal = decimalValue * DECIMAL_PART_SCALE;

    // Check for overflow before performing the multiplication.
    // Rearranging the following inequality avoids overflowing during the check:
    //
    // We want to check if:
    // wholeValue * 10'000 + scaledDecimal <= MAX_PRICE
    //
    // We can rearrange this as:
    // wholeValue <= (MAX_PRICE - scaledDecimal) / 10'000
    const int64_t maxWholeValue = (MAX_PRICE - scaledDecimal) / WHOLE_PART_SCALE;

    if (wholeValue > maxWholeValue) {
        throw std::invalid_argument("Price exceeds int64_t range: " + std::string(priceString));
    }

    return wholeValue * WHOLE_PART_SCALE + scaledDecimal;
}

uint32_t parseQuantityString(std::string_view quantityString) {
    std::ispanstream ss{quantityString};
    uint32_t quantity;
    ss >> quantity;

    validateStreamExtraction(ss, quantityString, "Invalid bid/trade quantity");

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
    } else if (tradeTypeString == "T") {
        return parseTradeString(line);
    } else {
        throw std::runtime_error("Invalid trade type");
    }
}

CsvReader::CsvReader(std::string_view symbol) : symbol(symbol) {
    // Open the file in read only mode
    fileDescriptor = open(CSV_PATH, O_RDONLY);

    if (fileDescriptor == -1) {
        throw std::runtime_error("Cannot open CSV file");
    }

    // Extract file metadata (need to know how many bytes to readout)
    struct stat fileMetadata; // stat is a predefined structure in POSIX that stores file metadata

    // mmap() cannot map an empty file.
    if (fstat(fileDescriptor, &fileMetadata) == -1) {
        close(fileDescriptor);
        throw std::runtime_error("Failed to get file size");
    }

    fileSize = static_cast<std::size_t>(fileMetadata.st_size);
    if (fileSize > 0) {
        // Map the file into the user's virtual address space
        // returns a void pointer to the beginning of the view's memory
        // we cast it into a const char* because the undelying data is text
        dataPtr = static_cast<const char*>(
            mmap(nullptr,     // allow os to choose the starting virtual address
                 fileSize,    // number of bytes in the map
                 PROT_READ,   // Read-only flag
                 MAP_PRIVATE, // any permitted modifications to the mapped data will not modify the
                              // underlying file
                 fileDescriptor,
                 0 // offset val, 0 bc we want to start reading from the beginning of the file
                 ));

        if (dataPtr == MAP_FAILED) {
            close(fileDescriptor);
            throw std::runtime_error("File mapping failed");
        }

        // system call that allows us to tell OS how we intend to access
        // this region of memory (for prefetching)

        // madvise expects a void*, so we remove the const
        // C++ allows any non-const object pointer to be implicitly
        // converted into a void*. We have to manually remove the const though other wise
        // we'll get a compilation error
        madvise(const_cast<char*>(dataPtr), fileSize,
                MADV_SEQUENTIAL // we intend to access this memory sequentially
        );
        stream.span(getView());
    }

    // Discard the header
    for (int i = 0; i < NUM_LINES_CSV_HEADER; i++) {
        // Ignore characters on the current line until we reach a \n (which is also discarded)
        stream.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    }
}

std::string_view CsvFieldCursor::next() {
    // return characters between the two commas (as a string_view)
    std::string_view next =
        csvString.substr(firstCommaPosition + 1, secondCommaPosition - firstCommaPosition - 1);
    firstCommaPosition = secondCommaPosition;
    secondCommaPosition = static_cast<int>(csvString.find(',', firstCommaPosition + 1));
    return next;
}

CsvFieldCursor::CsvFieldCursor(std::string_view CSVString) : csvString(CSVString) {
    firstCommaPosition = -1;
    secondCommaPosition = static_cast<int>(csvString.find(','));
}

CsvReader::~CsvReader() {
    // removes the association established by mmap().
    if (dataPtr && dataPtr != MAP_FAILED) {
        munmap(const_cast<char*>(dataPtr), fileSize);
    }

    // open() and mmap() acquire different resources with independent lifetimes
    // (fileDescriptor and dataPtr)
    if (fileDescriptor != -1) {
        close(fileDescriptor);
    }
}

const std::string_view CsvReader::getView() const {
    return {dataPtr, fileSize};
}

std::optional<Message> CsvReader::readNextRecord() {
    std::string line;
    // Filter lines by symbol
    do {
        std::getline(stream, line);

        if (stream.eof() && !stream.bad()) {
            return std::nullopt;
        }
        // extract symbol
        CsvFieldCursor csvFieldCursor{line};
        csvFieldCursor.next(); // skip the timestamp
        csvFieldCursor.next(); // skip the trade type
        if (csvFieldCursor.next() == symbol) {
            return parseCSVRow(line);
        }
    } while (true);
}