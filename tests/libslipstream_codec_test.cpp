#include <gtest/gtest.h>

#include "../lib/csv_reader.h"
#include "../lib/libslipstream_codec.h"
#include "message_examples.h"

TEST(SlipstreamCodecTest, TestQuoteEncodingDecoding) {
    const Quote quote = parseQuoteString(QuoteExamples::sampleQuoteRow);
    const auto byteArray = messageToByteArray<Quote>(quote);
    const Quote decodedQuote = byteArrayToMessage<Quote>(byteArray.get());
    EXPECT_EQ(decodedQuote, QuoteExamples::sampleQuote);
}

TEST(SlipstreamCodecTest, TestTradeEncodingDecoding) {
    const Trade trade = parseTradeString(TradeExamples::sampleTradeRow);
    const auto byteArray = messageToByteArray<Trade>(trade);
    const Trade decodedTrade = byteArrayToMessage<Trade>(byteArray.get());
    TradeExamples::expectSampleTrade(decodedTrade);
}