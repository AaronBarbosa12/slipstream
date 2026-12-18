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
    explicit MarketDataClient(std::function<void(std::span<const std::byte>)> callback)
        : callback(std::move(callback)) {}

    void sendQuote(const Quote& quote) {
        messageToByteArray(quote, quoteBuffer.data());
        callback(quoteBuffer);
    }
};

class OrderEntryClient {
  private:
    static constexpr size_t frameSize = sizeof(FrameHeader) + sizeof(Trade);

    // Fixed-size buffer for encoding outgoing trade frames.
    std::array<std::byte, frameSize> tradeBuffer{};
    std::function<void(std::span<const std::byte>)> callback;

  public:
    explicit OrderEntryClient(std::function<void(std::span<const std::byte>)> callback)
        : callback(std::move(callback)) {}

    void sendTrade(const Trade& trade) {
        messageToByteArray(trade, tradeBuffer.data());
        callback(tradeBuffer);
    }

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
                               OrderEntryClient* orderEntryClient)
        : csvReader(reader), marketDataClient(marketDataClient),
          orderEntryClient(orderEntryClient) {}

    void run(std::stop_token stopToken) {
        using namespace std::chrono_literals;
        const std::chrono::time_point<std::chrono::steady_clock> startTime =
            std::chrono::steady_clock::now();
        std::optional<std::chrono::nanoseconds> timeStampFirstMessage{std::nullopt};

        while (!stopToken.stop_requested()) {
            std::optional<Message> csvLine = this->csvReader->readNextRecord();
            if (!csvLine) {
                break;
            }

            Message messageValue = csvLine.value();
            std::chrono::nanoseconds messageTime = std::chrono::nanoseconds{
                std::visit([](const auto& msg) -> uint64_t { return msg.ts_ns; }, messageValue)};
            if (!timeStampFirstMessage) {
                timeStampFirstMessage = std::optional<std::chrono::nanoseconds>(messageTime);
            }

            const auto expectedMessageDelay =
                std::chrono::nanoseconds(messageTime - timeStampFirstMessage.value());
            const auto targetTime = startTime + expectedMessageDelay;
            std::this_thread::sleep_until(targetTime);

            // Cancellation may have been requested while sleeping.
            if (stopToken.stop_requested()) {
                // Don't send the next message
                break;
            }

            // validate wait time
            const auto actualMessageDelay = std::chrono::steady_clock::now() - startTime;
            const auto timingError = actualMessageDelay - expectedMessageDelay;

            if (std::chrono::abs(timingError) > 1ms) {
                throw std::runtime_error("Message timing error exceeds 1ms");
            }

            if (std::holds_alternative<Quote>(messageValue)) {
                marketDataClient->sendQuote(std::get<Quote>(messageValue));
            } else if (std::holds_alternative<Trade>(messageValue)) {
                orderEntryClient->sendTrade(std::get<Trade>(messageValue));
            } else {
                throw std::logic_error("Unknown message type");
            }
        }
    }
};
#endif // SLIPSTREAM_CLIENTS_H
