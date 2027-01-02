#pragma once

#include "libslipstream_codec.h"
#include <cstdint>
#include <fstream>
#include <optional>
#include <span>
#include <spanstream>
#include <string_view>
#include <variant>

// Reads one CSV row from left to right, treating each comma as a separator.
class CsvFieldCursor {
  public:
    CsvFieldCursor(std::string_view CSVString);

    // Returns a view of the next field and advances past it. Each field is a
    // comma-separated value, representing a different quantity:
    //
    // Timestamp,Type,Symbol,BidPrice,BidQty,AskPrice,AskQty,Price,Qty,Aggressor
    //
    // Note: Adjacent commas and a trailing comma produce empty field
    std::string_view next();

  private:
    std::string_view csvString; // Provided by the caller
    int firstCommaPosition;     // Comma before the next field, initially -1.
    int secondCommaPosition;    // Comma separating the current field from the next one
};

uint64_t parseTimeStampString(std::string_view timeStampString);
int64_t parsePriceString(std::string_view priceString);
uint32_t parseQuantityString(std::string_view quantityString);
Quote parseQuoteString(std::string_view quoteString);
Trade parseTradeString(std::string_view tradeString);
Message parseCSVRow(std::string_view line);

class CsvReader {
  public:
    std::optional<Message> readNextRecord();

    CsvReader(const std::string_view symbol);
    CsvReader(const CsvReader& other) = delete;
    CsvReader(CsvReader&& other) = delete;
    CsvReader& operator=(const CsvReader& other) = delete;
    CsvReader& operator=(CsvReader&& other) = delete;
    ~CsvReader();

  private:
    // Integer returned by open() that identifies an open file
    // within the process and is used by system calls such as mmap(),
    // fstat(), read(), and close().
    int fileDescriptor{-1};
    const char* dataPtr{nullptr}; // start of mapped memory
    std::size_t fileSize{};       // file size (in bytes)

    const std::string_view getView() const;
    // initialize stream with an empty span - then replace at the end of constructor body
    std::ispanstream stream{std::span<const char>{}};

    const std::string symbol; // instrument to filter on
};
