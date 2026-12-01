#pragma once

#include <cstdint>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

struct FrameHeader {
    uint16_t body_len;
    uint8_t msg_type; //`1`=Quote, `2`=Trade, `3`=Heartbeat, `4`=SessionControl |
    uint8_t version{1};
};

#pragma pack(push, 1) // Save current alignment and set to 1-byte
struct Quote {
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
    char symbol[12];
    uint64_t ts_ns; // Nanoseconds since Unix epoch
    uint32_t qty;
    int64_t px; // Fixed point X 10,000
    char aggressor; // 'B', 'S', or '?' if unknown, TODO: make into enum?
    //int64_t id; TODO: ImplementTrade identifier

    Trade(std::string_view symbolText, uint64_t ts_ns, uint32_t qty,
          int64_t px, char aggressor);
};
#pragma pack(pop)     // Restore previous alignment

class CsvReader {
public:
    CsvReader();
    std::optional<std::variant<Quote, Trade>> readNextRecord();

private:
    std::ifstream fileStream_;
};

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
std::variant<Quote, Trade> parseCSVRow(std::string_view line);
