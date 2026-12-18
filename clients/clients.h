#ifndef SLIPSTREAM_CLIENTS_H
#define SLIPSTREAM_CLIENTS_H
#include <functional>
#include <queue>
#include <span>
#include <thread>

#include "../lib/csv_reader.h"

class MarketDataClient {
  private:
    static constexpr size_t frameSize = sizeof(FrameHeader) + sizeof(Quote);

    // fixed size buffer to write Quote objects into before they get sent over the connection
    std::array<std::byte, frameSize> quoteBuffer{};
    std::function<void(std::span<const std::byte>)> callback;

  public:
    explicit MarketDataClient(std::function<void(std::span<const std::byte>)> callback);

    void sendQuote(const Quote& quote);
};

class OrderEntryClient {
  private:
    static constexpr size_t frameSize = sizeof(FrameHeader) + sizeof(Trade);

    // Fixed-size buffer for encoding outgoing trade frames.
    std::array<std::byte, frameSize> tradeBuffer{};
    std::function<void(std::span<const std::byte>)> callback;

  public:
    explicit OrderEntryClient(std::function<void(std::span<const std::byte>)> callback);

    void sendTrade(const Trade& trade);

    // TODO: Implement in M2/M3
    void onMessage(const Message& message);
    void onNewOrder(const NewOrder& order);
    void onHeartbeat(const Heartbeat& heartbeat);
    void onSessionControl(const SessionControl& control);
};

class TradeQuoteEmitter {
  private:
    CsvReader* csvReader;
    MarketDataClient* marketDataClient;
    OrderEntryClient* orderEntryClient;

  public:
    explicit TradeQuoteEmitter(CsvReader* reader, MarketDataClient* marketDataClient,
                               OrderEntryClient* orderEntryClient);

    void run(std::stop_token stopToken);
};
#endif // SLIPSTREAM_CLIENTS_H
