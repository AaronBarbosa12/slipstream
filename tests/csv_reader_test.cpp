#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "../lib/csv_reader.h"
#include "../lib/libslipstream_codec.h"
#include "message_examples.h"

TEST(CsvReaderTest, ParseQuoteString) {
    EXPECT_EQ(parseQuoteString(QuoteExamples::sampleQuoteRow), QuoteExamples::sampleQuote);
}

TEST(CsvReaderTest, ParseTradeString) {
    const Trade first = parseTradeString(TradeExamples::sampleTradeRow);
    const Trade second = parseTradeString(TradeExamples::sampleTradeRow);

    TradeExamples::expectSampleTrade(first);
    TradeExamples::expectSampleTrade(second);

    // Trade id should increment each time a trade is generated
    EXPECT_EQ(second.getTradeID(), first.getTradeID() + 1);
}
TEST(CsvReaderTest, TestparseTimeStampString) {
    EXPECT_EQ(parseTimeStampString("09:30:00.003"), 1'767'259'800'003'000'000ULL);

    // Corrupted timestamp strings
    EXPECT_THROW(parseTimeStampString("09:apple30:00.003"), std::invalid_argument);
    EXPECT_THROW(parseTimeStampString("09:30:00.003apple"), std::invalid_argument);
    EXPECT_THROW(parseTimeStampString("09:3sadasd0:00.00dsadsa3apple"), std::invalid_argument);
    EXPECT_THROW(parseTimeStampString("asdasdasa"), std::invalid_argument);
}

TEST(CsvReaderTest, TestparsePriceString) {
    EXPECT_EQ(parsePriceString("87.00"), 870'000);
    EXPECT_EQ(parsePriceString("87.99"), 879'900);
    EXPECT_EQ(parsePriceString("87.01"), 870'100);

    // Corrupted Price strings
    EXPECT_THROW(parsePriceString("231.3"), std::invalid_argument);
    EXPECT_THROW(parsePriceString("231.321"), std::invalid_argument);
    EXPECT_THROW(parsePriceString("-231.34"), std::invalid_argument);
    EXPECT_THROW(parsePriceString("231.-34"), std::invalid_argument);
    EXPECT_THROW(parsePriceString("87.23sadasdas"), std::invalid_argument);
    EXPECT_THROW(parsePriceString("crab  "), std::invalid_argument);
    EXPECT_THROW(parsePriceString("3_"), std::invalid_argument);

    // Overflow test
    constexpr int64_t maxPrice = std::numeric_limits<int64_t>::max();
    EXPECT_THROW(parsePriceString(std::to_string(maxPrice) + "1" + ".00"), std::invalid_argument);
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

TEST(CsvReaderTest, TestInvalidSymbol) {
    // Read a few entries from the CSV and see if we can accurately read them out
    // with the ByteStreamHandler
    CsvReader reader("SYNTH123312");
    ASSERT_EQ(reader.readNextRecord(), std::nullopt);
}