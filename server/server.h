#ifndef SLIPSTREAM_SERVER_H
#define SLIPSTREAM_SERVER_H

#include "../lib/networking.h"
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <latch>
#include <limits>
#include <optional>
#include <poll.h>
#include <stop_token>
#include <string_view>
#include <utility>

constexpr int MARKET_DATA_SOCKET_INT = 0;
constexpr int ORDER_ENTRY_SOCKET_INT = 1;
constexpr size_t MAX_BYTES_TO_PROCESS = 1024;

[[nodiscard]] constexpr bool isOutsideInt64Range(__int128_t value) noexcept;
[[nodiscard]] int64_t checkedVwapToInt64(__int128_t value);
int64_t computeVwap(const Quote& quote);

class VWAPWindow {
  private:
    std::deque<std::pair<int64_t, uint64_t>> window; // vwap, ts_ns (since unix epoch)
    uint64_t vwapWindowNs{};

    // Vwap calculation
    __int128 runningVwapSum{}; // accumulator

  public:
    explicit VWAPWindow(const uint64_t vwapWindowMs);
    [[nodiscard]] std::size_t getSize() const;
    void push(const Quote& quote);
    void update(const uint64_t currentTime);
    [[nodiscard]] std::optional<int64_t> computeRollingVwap() const;
};

template <>
struct std::formatter<VWAPWindow> {
    constexpr auto parse(std::format_parse_context& ctx) {
        return ctx.begin();
    }

    std::format_context::iterator format(const VWAPWindow& book, std::format_context& ctx) const;
};

class L1Book {
    // Each quote replaces both sides of the book. A zero quantity clears
    // that side, while a zero price is valid.
  private:
    uint32_t bid_qty{};
    int64_t bid_px{}; // Fixed point X 10,000

    uint32_t ask_qty{};
    int64_t ask_px{}; // Fixed point X 10,000

    uint64_t lastUpdateTimeNs{}; // time since Unix epoch

  public:
    [[nodiscard]] bool hasBid() const;
    [[nodiscard]] bool hasAsk() const;
    int64_t bidPrice() const noexcept;
    uint32_t bidQuantity() const noexcept;
    int64_t askPrice() const noexcept;
    uint32_t askQuantity() const noexcept;
    void update(const Quote& quote);
};

template <>
struct std::formatter<L1Book> {
    constexpr auto parse(std::format_parse_context& ctx) {
        return ctx.begin();
    }

    std::format_context::iterator format(const L1Book& book, std::format_context& ctx) const;
};

class SlipstreamServer {
  private:
    // Sockets responsible for exchanging actual data
    Socket marketDataSocket;
    Socket orderEntrySocket;
    pollfd listeningSockets[2]{};
    L1Book l1;
    VWAPWindow vwapWindow;
    [[nodiscard]] static Socket createListeningSocket(std::string_view host, uint16_t port);
    [[nodiscard]] static Socket createDataExchangeSocket(const Socket& listeningSocket);
    void establishServerClientConnections(const Socket& marketDataListenerSocket,
                                          const Socket& orderEntryListenerSocket);
    void processIncomingMessages(std::stop_token stopToken);

  public:
    explicit SlipstreamServer(const uint64_t vwapWindowMs);
    void run(std::stop_token stopToken, std::latch& serverClientLatch);
};
#endif // SLIPSTREAM_SERVER_H
