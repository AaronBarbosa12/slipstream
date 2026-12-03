#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "../lib/csv_reader.h"
#include "../lib/libslipstream_codec.h"

namespace QuoteExamples{
    constexpr std::string_view sampleQuoteRow = "09:30:00.003,Q,SYNTH3,87.37,55,87.49,50,,,";

    void expectSampleQuote(const Quote& quote) {
        EXPECT_EQ(quote.ts_ns, 34'200'003'000'000ULL);
        EXPECT_EQ(std::string_view(quote.symbol, sizeof(quote.symbol)),
                  std::string_view("SYNTH3\0\0\0\0\0\0", 12));
        EXPECT_EQ(quote.bid_px, 873'700);
        EXPECT_EQ(quote.bid_qty, 55u);
        EXPECT_EQ(quote.ask_px, 874'900);
        EXPECT_EQ(quote.ask_qty, 50u);
    }
}

TEST(CsvReaderTest, ParseQuoteString) {
    QuoteExamples::expectSampleQuote(parseQuoteString(QuoteExamples::sampleQuoteRow));
}

namespace TradeExamples {
    constexpr std::string_view sampleTradeRow = "09:30:00.190,T,SYNTH2,,,,,248.53,65,B";

    void expectSampleTrade(const Trade& trade) {
        EXPECT_EQ(trade.ts_ns, 34'200'190'000'000ULL);
        EXPECT_EQ(std::string_view(trade.symbol, sizeof(trade.symbol)),
                  std::string_view("SYNTH2\0\0\0\0\0\0", 12));
        EXPECT_EQ(trade.px, 2'485'300);
        EXPECT_EQ(trade.qty, 65u);
        EXPECT_EQ(trade.aggressor, 'B');
    }
}

TEST(CsvReaderTest, ParseTradeString) {
    const Trade first = parseTradeString(TradeExamples::sampleTradeRow);
    const Trade second = parseTradeString(TradeExamples::sampleTradeRow);
    TradeExamples::expectSampleTrade(first);
    TradeExamples::expectSampleTrade(second);
    EXPECT_EQ(second.getTradeID(), first.getTradeID() + 1);
}

TEST(CsvReaderTest, TestparseTimeStampString) {
    EXPECT_EQ(parseTimeStampString("09:30:00.003"), 34'200'003'000'000ULL);

    // Corrupted timestamp strings
    EXPECT_THROW(parseTimeStampString("09:apple30:00.003"), std::invalid_argument);
    EXPECT_THROW(parseTimeStampString("09:30:00.003apple"), std::invalid_argument);
    EXPECT_THROW(parseTimeStampString("09:3sadasd0:00.00dsadsa3apple"), std::invalid_argument);
    EXPECT_THROW(parseTimeStampString("asdasdasa"), std::invalid_argument);
}

TEST(CsvReaderTest, TestparsePriceString) {
    EXPECT_EQ(parsePriceString("87.23"), 87.23*10'000);

    // Corrupted Price strings
    EXPECT_THROW(parsePriceString("87.23sadasdas"), std::invalid_argument);
    EXPECT_THROW(parsePriceString("crab  "), std::invalid_argument);
    EXPECT_THROW(parsePriceString("3_"), std::invalid_argument);


    // Check for overflow
    // Previous approach - WRONG
    // constexpr long double overflowingPrice = std::numeric_limits<double>::max() + 1;
    // EXPECT_THROW(parsePriceString(std::to_string(overflowingPrice)), std::invalid_argument);
    // Adding epsilon() to the largest double rounded back to that same value:
    // epsilon() is the spacing near 1.0, and the spacing near max() is much larger.

    // Check if the input string is too large of a floating point value
    const auto overflowingExponent = std::numeric_limits<double>::max_exponent10 + 1;
    EXPECT_THROW(parsePriceString("1e" + std::to_string(overflowingExponent)), std::invalid_argument);

    // What if the input string fits into double, but price x 10'000 doesn't fit into int64_t?
    constexpr double maxPrice = std::numeric_limits<std::int64_t>::max();
    constexpr double firstOverflowingWholePrice = maxPrice / 10'000 + 1;

    EXPECT_THROW(parsePriceString(std::to_string(firstOverflowingWholePrice)), std::invalid_argument);
}

TEST(CsvReaderTest, TestQuantityString) {
    EXPECT_EQ(parseQuantityString("55"), 55u);

    // Corrupted Price strings
    EXPECT_THROW(parseQuantityString("55sadasdas"), std::invalid_argument);
    EXPECT_THROW(parseQuantityString("432432.12"), std::invalid_argument);
    EXPECT_THROW(parseQuantityString("apple"), std::invalid_argument);

    constexpr std::uint64_t maxQuantity = std::numeric_limits<std::uint32_t>::max();
    EXPECT_THROW(parseQuantityString(std::to_string(maxQuantity + 1)), std::invalid_argument);
}

TEST(CsvReaderTest, TestQuoteEncodingDecoding) {
    const Quote quote = parseQuoteString(QuoteExamples::sampleQuoteRow);
    const auto byteArray = messageToByteArray<Quote>(quote);
    QuoteExamples::expectSampleQuote(byteArrayToMessage<Quote>(byteArray));
}

TEST(CsvReaderTest, TestTradeEncodingDecoding) {
    const Trade trade = parseTradeString(TradeExamples::sampleTradeRow);
    const auto byteArray = messageToByteArray<Trade>(trade);
    const Trade decoded = byteArrayToMessage<Trade>(byteArray);
    TradeExamples::expectSampleTrade(decoded);
}