#include <gtest/gtest.h>
#include <limits>

#include "../server/server.h"
#include "../lib/csv_reader.h"

TEST(VWAPTest, IsOutsideInt64Range) {
    // Widen before adding or subtracting 1 so the test itself cannot overflow.
    constexpr __int128_t minPrice = std::numeric_limits<int64_t>::min();
    constexpr __int128_t maxPrice = std::numeric_limits<int64_t>::max();

    EXPECT_FALSE(isOutsideInt64Range(minPrice));
    EXPECT_FALSE(isOutsideInt64Range(maxPrice));
    EXPECT_TRUE(isOutsideInt64Range(minPrice - 1));
    EXPECT_TRUE(isOutsideInt64Range(maxPrice + 1));
}

TEST(VWAPTest, TestProjectBriefExample) {
    // Example taken straight from the project docs - make sure we get the right answer
    VWAPWindow window{6'000}; // 6 seconds

    EXPECT_EQ(window.computeRollingVwap(), std::nullopt);

    // Bid 200 @ $20, ask 300 @ $21
    const Quote quote1{"SYNTH1", 0, 200, 200'000, 300, 210'000};
    // Five seconds later, bid 250 @ $22, ask 400 @ $25.
    const Quote quote2{"SYNTH1", 5'000'000'000, 250, 220'000, 400, 250'000};

    window.push(quote1);
    window.push(quote2);

    EXPECT_EQ(window.computeRollingVwap(), 222'230);
    EXPECT_EQ(window.getSize(), 2);

    // At 6 seconds, the first quote is exactly on the window boundary.
    const Quote quote3{"SYNTH1", 6'000'000'000, 100, 220'000, 100, 240'000};
    window.push(quote3);
    EXPECT_EQ(window.getSize(), 3);
    EXPECT_EQ(window.computeRollingVwap(), 224'820);

    // At 20 seconds, a single push must evict all three earlier quotes.
    Quote quote4{"SYNTH1", 20'000'000'000, 250, 220'000, 400, 250'000};
    window.push(quote4);
    EXPECT_EQ(window.computeRollingVwap(), 238'461);
    EXPECT_EQ(window.getSize(), 1);

    // An old timestamp should fail.
    quote4.ts_ns -= 100;
    EXPECT_THROW(window.push(quote4), std::logic_error);

    // far in the future - window should be empty
    window.update(30'000'000'000);
    EXPECT_EQ(window.getSize(), 0);

    // testing for overflow
    // In this case, price times quantity exceeds int64_t,
    // but the VWAP should still fit in an int64_t
    constexpr int64_t maxPrice = std::numeric_limits<int64_t>::max();
    constexpr uint32_t maxQty = std::numeric_limits<uint32_t>::max();
    const Quote quote5{"SYNTH1", 31'000'000'000, maxQty, maxPrice, maxQty, maxPrice};
    window.push(quote5);
    EXPECT_EQ(window.getSize(), 1);
    EXPECT_EQ(window.computeRollingVwap(), maxPrice);

    /*
     * Something else to check would be if the accumulator overflows at some point.
     *
     * The accumulator is a 128 bit value which is the accumulation of N 64 bit
     * vwap values
     *
     * Assuming each vwap value takes it's maximum possible value (2^63 -1),
     * the number of quotes it would take for the accumulator to overflow would
     * be:
     *
     * (2^127 -1)/(2^63 -1) ~ 2^64 + 2
     *
     * Our queue size is bounded by std::size_t, which can represent at most 2^64 - 1
     * entries. Therefore, neither overflow nor underflow is possible
     * for any representable window size.
     *
     * As such, we do not test this case
     */
}
