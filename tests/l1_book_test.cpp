#include "../server/server.h"
#include "message_examples.h"
#include <gtest/gtest.h>

TEST(L1Test, TestL1Book) {
    L1Book book;

    Quote sampleQuote = QuoteExamples::sampleQuote;
    ASSERT_FALSE(book.hasBid());
    ASSERT_FALSE(book.hasAsk());

    book.update(sampleQuote);
    ASSERT_TRUE(book.hasBid());
    ASSERT_TRUE(book.hasAsk());

    // pushing an old quote
    sampleQuote.ts_ns = sampleQuote.ts_ns - 10;
    ASSERT_THROW(book.update(sampleQuote), std::logic_error);

    // cancel out bid/ask
    sampleQuote = QuoteExamples::sampleQuote;
    sampleQuote.ask_qty = 0;
    sampleQuote.ts_ns = sampleQuote.ts_ns + 10;
    book.update(sampleQuote);
    ASSERT_FALSE(book.hasAsk());
    ASSERT_TRUE(book.hasBid());

    sampleQuote = QuoteExamples::sampleQuote;
    sampleQuote.bid_qty = 0;
    sampleQuote.ts_ns = sampleQuote.ts_ns + 10;
    book.update(sampleQuote);
    ASSERT_TRUE(book.hasAsk());
    ASSERT_FALSE(book.hasBid());

    sampleQuote = QuoteExamples::sampleQuote;
    sampleQuote.bid_qty = 0;
    sampleQuote.ask_qty = 0;
    sampleQuote.ts_ns = sampleQuote.ts_ns + 10;
    book.update(sampleQuote);
    ASSERT_FALSE(book.hasAsk());
    ASSERT_FALSE(book.hasBid());
}

TEST(L1Test, UpdatesBidAndAsk) {
    L1Book book;
    book.update(QuoteExamples::sampleQuote);

    EXPECT_TRUE(book.hasBid());
    EXPECT_EQ(book.bidPrice(), 873'700);
    EXPECT_EQ(book.bidQuantity(), 55u);
    EXPECT_TRUE(book.hasAsk());
    EXPECT_EQ(book.askPrice(), 874'900);
    EXPECT_EQ(book.askQuantity(), 50u);
}

TEST(L1Test, ZeroPriceIsValid) {
    L1Book book;
    Quote quote = QuoteExamples::sampleQuote;
    quote.bid_px = 0;
    quote.ask_px = 0;
    book.update(quote);

    EXPECT_TRUE(book.hasBid());
    EXPECT_EQ(book.bidPrice(), 0);
    EXPECT_TRUE(book.hasAsk());
    EXPECT_EQ(book.askPrice(), 0);
}
