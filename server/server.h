#ifndef SLIPSTREAM_SERVER_H
#define SLIPSTREAM_SERVER_H

#include "../lib/networking.h"
#include <arpa/inet.h> // For networking operations
#include <condition_variable>
#include <iostream>
#include <latch>
#include <limits>
#include <poll.h>
#include <print>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <utility>

constexpr int MARKET_DATA_SOCKET_INT = 0;
constexpr int ORDER_ENTRY_SOCKET_INT = 1;
constexpr size_t MAX_BYTES_TO_PROCESS = 1024;

[[nodiscard]] constexpr bool isOutsideInt64Range(__int128_t value) noexcept {
    constexpr __int128_t minInt64 = std::numeric_limits<int64_t>::min();
    constexpr __int128_t maxInt64 = std::numeric_limits<int64_t>::max();

    return value < minInt64 || value > maxInt64;
}

[[nodiscard]] inline int64_t checkedVwapToInt64(__int128_t value) {
    if (isOutsideInt64Range(value)) {
        throw std::invalid_argument("Cannot calculate VWAP with overflow");
    }
    return static_cast<int64_t>(value);
}

inline int64_t computeVwap(const Quote& quote) {
    const __int128_t weightedBid = static_cast<__int128_t>(quote.bid_px) * quote.bid_qty;

    const __int128_t weightedAsk = static_cast<__int128_t>(quote.ask_px) * quote.ask_qty;

    const uint64_t totalVolume = static_cast<uint64_t>(quote.bid_qty) + quote.ask_qty;

    if (totalVolume == 0) {
        throw std::invalid_argument("Cannot calculate VWAP with zero volume");
    }

    const __int128_t result = (weightedBid + weightedAsk) / totalVolume;
    return checkedVwapToInt64(result);
}
class VWAPWindow {
  private:
    std::deque<std::pair<int64_t, uint64_t>> window; // vwap, ts_ns (since unix epoch)
    uint64_t vwapWindowNs{};

    // Vwap calculation
    __int128 runningVwapSum{}; // accumulator

  public:
    explicit VWAPWindow(const uint64_t vwapWindowMs) : vwapWindowNs(1'000'000 * vwapWindowMs) {}

    [[nodiscard]] std::size_t getSize() const {
        return window.size();
    }

    void push(const Quote& quote) {
        if (!window.empty() && quote.ts_ns < window.back().second) {
            throw std::logic_error("Invalid quote - old timestamp");
        }
        const int64_t vwap = computeVwap(quote);
        window.push_back({vwap, quote.ts_ns});
        runningVwapSum += vwap;
        update(quote.ts_ns);
    }

    void update(const uint64_t currentTime) {
        if (!window.empty() && currentTime < window.back().second) {
            // Note that we use < instead of <= here
            // since we're not adding anything to the queue at this
            // point, we need not worry about duplicates
            throw std::logic_error("Stale timestamp provided to update()");
        }

        while (!window.empty() && (currentTime > window.front().second) &&
               (currentTime - window.front().second > vwapWindowNs)) {
            const auto [currentVwap, currentTimeStamp] = window.front();
            runningVwapSum -= currentVwap;
            window.pop_front();
        }
    }

    [[nodiscard]] std::optional<int64_t> computeRollingVwap() const {
        if (window.empty()) {
            return std::nullopt;
        }
        const __int128_t result = runningVwapSum / window.size();
        return checkedVwapToInt64(result);
    }
};
template <>
struct std::formatter<VWAPWindow> {
    constexpr auto parse(std::format_parse_context& ctx) {
        return ctx.begin();
    }

    auto format(const VWAPWindow& book, std::format_context& ctx) const {
        if (auto vwap = book.computeRollingVwap(); vwap) {
            return std::format_to(
                ctx.out(),
                "VWAP: ${:.2f}",
                toDisplayPrice(vwap.value())
            );
        }
        return std::format_to(
            ctx.out(),
            "VWAP: -"
        );
    }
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
    [[nodiscard]] bool hasBid() const {
        return bid_qty > 0;
    }

    [[nodiscard]] bool hasAsk() const {
        return ask_qty > 0;
    }

    int64_t bidPrice() const noexcept {
        return bid_px;
    }
    uint32_t bidQuantity() const noexcept {
        return bid_qty;
    }
    int64_t askPrice() const noexcept {
        return ask_px;
    }
    uint32_t askQuantity() const noexcept {
        return ask_qty;
    }

    void update(const Quote& quote) {
        if (quote.ts_ns < lastUpdateTimeNs) {
            throw std::logic_error("Invalid quote - old timestamp");
        }
        bid_qty = quote.bid_qty;
        bid_px = quote.bid_px;

        ask_qty = quote.ask_qty;
        ask_px = quote.ask_px;
        lastUpdateTimeNs = quote.ts_ns;
    }
};

template <>
struct std::formatter<L1Book> {
    constexpr auto parse(std::format_parse_context& ctx) {
        return ctx.begin();
    }

    auto format(const L1Book& book, std::format_context& ctx) const {
        auto formatSide = [](const bool available, const int64_t price, const uint32_t qty) {
            if (!available) {
                return std::string{"-"};
            }
            return std::format("{} @ ${:.2f}", qty, toDisplayPrice(price));
        };

        return std::format_to(
            ctx.out(),
            "L1 Book | Bid: {} | Ask: {}",
            formatSide(book.hasBid(), book.bidPrice(), book.bidQuantity()),
            formatSide(book.hasAsk(), book.askPrice(), book.askQuantity())
        );
    }
};
class SlipstreamServer {
  private:
    // Sockets responsible for exchanging actual data
    Socket marketDataSocket;
    Socket orderEntrySocket;
    pollfd listeningSockets[2]{};
    L1Book l1;
    VWAPWindow vwapWindow;

    [[nodiscard]] static Socket createListeningSocket(std::string_view host, uint16_t port) {
        /*
         * Create a listening port which accepts incoming connections.
         * Does not exchange application data with clients.
         *
         * socket() returns a file descriptor - unique int that identifies the socket.
         * this will be passed into subsequent functions to tell the OS which socket
         * we're referring to
         *
         * A socket is just an abstraction used for representing a connection *endpoint*
         * You can assign a socket to a given IP address and port
         * Note: A socket can exist without an established connection. A connection (which
         * we will establish later) - allows us to exchange actual data
         */
        Socket listeningSocket(socket(
            AF_INET,     // address family - we'll uniquely identify endpoints using (ipv4 + port #)
            SOCK_STREAM, // reliable, ordered bytestream
            IPPROTO_TCP  // use TCP TODO: implement UDP, GRPC
            ));

        if (listeningSocket.get() == -1) {
            throwSocketError("Failed to create socket");
        }

        /*
         * Before binding, allow address reuse
         * a previous connection might still be in the TIME_WAIT state.
         */
        const int enable = 1;
        if (setsockopt(listeningSocket.get(), // Socket to configure
                       SOL_SOCKET,            // Socket-level option
                       SO_REUSEADDR,          // Enable address reuse
                       &enable,               // Pointer to the option value
                       sizeof(enable)         // Size of the option value
                       ) == -1) {
            throwSocketError("Failed to enable SO_REUSEADDR");
        }

        // Bind socket to IP + port
        sockaddr_in socketAddr{}; // Struct holding an IPv4 address and port.
        // Only stores addressing information; cannot send or receive data.
        // The socket itself is the OS-managed communication endpoint.
        socketAddr.sin_family = AF_INET; // specify ipv4
        // bind to the loopback address - only clients on this machine may connect
        socketAddr.sin_addr.s_addr = inet_addr(host.data()); // input expects a c style string
        // Convert the 16-bit port number from host byte order
        // to network byte order (big-endian).
        socketAddr.sin_port = htons(port);

        if (bind(listeningSocket.get(), reinterpret_cast<sockaddr*>(&socketAddr),
                 sizeof(socketAddr)) == -1) {
            // Note: we cast our IPv4-specific address pointer to the generic
            // socket address pointer type expected by bind().
            // The underlying sockaddr_in structure remains unchanged.
            // Not possible to static cast - as the both types are unrelated and have no defined
            // conversion
            throwSocketError("Could not bind server socket");
        }

        // listen for incoming connections
        // The OS maintains a queue of pending connections
        if (listen(listeningSocket.get(), 1) <
            0) { // 1 because each client has it's own port/host - as per the guidelines
            throwSocketError("Could not listen on server socket");
        }
        return listeningSocket;
    }

    [[nodiscard]] static Socket createDataExchangeSocket(const Socket& listeningSocket) {
        /*
         * Waits for an incoming TCP connection and returns a new socket
         * dedicated to exchanging data with the connected client.
         *
         * The original listening socket remains open and can accept additional
         * connections on the same local IP address and port.
         *
         * The connected socket maintains its own send and receive buffers,
         * sequence numbers, and TCP connection state.
         */

        // Accept an incoming client connection.
        // accept takes a connection from the queue and returns a new socket dedicated to
        // communicating with that client. We pass nullptr for the last two arguments because we
        // don't need to retrieve the client's remote IP address or port.
        const int clientSocket =
            accept(                    // used to send and receive data with this particular client
                listeningSocket.get(), // Which listening socket to accept from
                nullptr,               // Where the OS should write the remote IP and port
                nullptr // How much memory is available in clientAddr. OS updates this with the
                        // actual address size.
            );

        if (clientSocket == -1) {
            throwSocketError("Failed to accept client connection");
        }
        return Socket(clientSocket);
    }

    void establishServerClientConnections(const Socket& marketDataListenerSocket,
                                          const Socket& orderEntryListenerSocket) {
        listeningSockets[MARKET_DATA_SOCKET_INT].fd = marketDataListenerSocket.get();
        listeningSockets[MARKET_DATA_SOCKET_INT].events = POLLIN;

        listeningSockets[ORDER_ENTRY_SOCKET_INT].fd = orderEntryListenerSocket.get();
        listeningSockets[ORDER_ENTRY_SOCKET_INT].events = POLLIN;

        std::println("Attempting to connect to clients...");
        while (marketDataSocket.get() == -1 || orderEntrySocket.get() == -1) {
            const int result = poll(listeningSockets, // Array of sockets we're monitoring
                                    2,                // Number of sockets
                                    500);             // Wait up to 500 milliseconds

            if (result == 0) {
                // Timeout expired
                // Return to beginning of the loop and see if a
                // stop was requested
                continue;
            }
            if (result == -1) {
                if (errno == EINTR) { // poll() sys call failed, retry
                    continue;
                }
                throwSocketError("Failed to poll listening sockets");
            }
            if (marketDataSocket.get() == -1 &&
                (listeningSockets[MARKET_DATA_SOCKET_INT].revents & POLLIN)) {
                // Accept Market Data messages
                marketDataSocket = createDataExchangeSocket(marketDataListenerSocket);
                std::println("[SERVER]: Successfully connected to MarketData Client");
            }

            if (orderEntrySocket.get() == -1 &&
                (listeningSockets[ORDER_ENTRY_SOCKET_INT].revents & POLLIN)) {
                // Accept order entry messages
                orderEntrySocket = createDataExchangeSocket(orderEntryListenerSocket);
                std::println("[SERVER]: Successfully connected to OrderEntry Client");
            }
        }
        // start listening to the newly establish sockets
        listeningSockets[MARKET_DATA_SOCKET_INT].fd = marketDataSocket.get();
        listeningSockets[MARKET_DATA_SOCKET_INT].events = POLLIN;

        listeningSockets[ORDER_ENTRY_SOCKET_INT].fd = orderEntrySocket.get();
        listeningSockets[ORDER_ENTRY_SOCKET_INT].events = POLLIN;
    }

    void processIncomingMessages(std::stop_token stopToken) {
        TCPByteStream marketDataByteStream{marketDataSocket};
        ByteStreamHandler marketDataByteStreamHandler(
            &marketDataByteStream, [this](const Message& message) -> void {
                // Update server state
                l1.update(std::get<Quote>(message));
                vwapWindow.push(std::get<Quote>(message));

                std::println("[SERVER]: {}, {}", vwapWindow, l1);
            });

        TCPByteStream orderEntryByteStream{orderEntrySocket};
        ByteStreamHandler orderEntryByteStreamHandler(
            &orderEntryByteStream, [this](const Message& message) -> void {
                // Update the vwap window - we needn't wait for more quotes to come in!
                vwapWindow.update(std::get<Trade>(message).ts_ns);
                std::println("[SERVER]: {}, {}", vwapWindow, l1);
            });

        std::array<StreamStatus, 2> streamStates = {StreamStatus::Active, StreamStatus::Active};
        while (!stopToken.stop_requested()) {
            const int result = poll(listeningSockets, // Array of sockets we're monitoring
                                    2,                // Number of sockets
                                    500);             // Wait up to 500 milliseconds

            if (result == 0) {
                // Timeout expired
                // Return to beginning of the loop and see if a
                // stop was requested
                continue;
            }

            if (result == -1) {
                if (errno == EINTR) {
                    continue; // poll() system call failed, retry
                }
                throwSocketError("Failed to poll listening sockets");
            }

            const auto marketDataStatus = listeningSockets[MARKET_DATA_SOCKET_INT].revents;
            const auto orderEntryStatus = listeningSockets[ORDER_ENTRY_SOCKET_INT].revents;
            if (marketDataStatus &
                (POLLIN | // Socket ready for reading
                 POLLHUP  // Peer closed its connection, read out the remaining bytes
                 )) {
                streamStates[MARKET_DATA_SOCKET_INT] =
                    marketDataByteStreamHandler.processAvailableBytes(MAX_BYTES_TO_PROCESS);
            } else if (marketDataStatus &
                       (POLLNVAL |
                        POLLERR) // You're polling a descriptor that's already been closed
            ) {
                throw std::runtime_error("Socket failure on server-side");
            }

            if (orderEntryStatus &
                (POLLIN | // Socket ready for reading
                 POLLHUP  // Peer closed its connection, read out the remaining bytes
                 )) {
                streamStates[ORDER_ENTRY_SOCKET_INT] =
                    orderEntryByteStreamHandler.processAvailableBytes(MAX_BYTES_TO_PROCESS);
            } else if (orderEntryStatus &
                       (POLLNVAL |
                        POLLERR) // You're polling a descriptor that's already been closed
            ) {
                throw std::runtime_error("Socket failure on server-side");
            }

            if (std::find(streamStates.begin(), streamStates.end(), StreamStatus::Completed) !=
                streamStates.end()) {
                // if either stream ends, close both sockets and exit
                marketDataSocket = std::move(Socket{});
                orderEntrySocket = std::move(Socket{});
                break;
            }
        }
    }

  public:
    explicit SlipstreamServer(const uint64_t vwapWindowMs) : vwapWindow(VWAPWindow(vwapWindowMs)) {}

    void run(std::stop_token stopToken, std::latch& serverClientLatch) {
        // Sockets responsible for establishing connections
        Socket marketDataListenerSocket =
            createListeningSocket(marketDataListenerHost, marketDataListenerPort);
        serverClientLatch.count_down();
        Socket orderEntryListenerSocket =
            createListeningSocket(orderEntryListenerHost, orderEntryListenerPort);
        serverClientLatch.count_down();

        establishServerClientConnections(marketDataListenerSocket, orderEntryListenerSocket);
        processIncomingMessages(std::move(stopToken));
    }
};
#endif // SLIPSTREAM_SERVER_H
