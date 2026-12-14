#ifndef SLIPSTREAM_CLIENTS_H
#define SLIPSTREAM_CLIENTS_H
#include <deque>
#include <functional>
#include <iostream>
#include <queue>
#include <thread>

#include "../lib/csv_reader.h"


class MarketDataClient{
private:
    std::function<void(const Quote&)> callback;
public:
    MarketDataClient(std::function<void(const Quote&)> callback): callback(callback) {};
    void sendQuote(const Quote& quote) const {
        callback(quote);
    };
};

class OrderEntryClient{
private:
    std::function<void(const Trade&)> callback;
public:
    OrderEntryClient(std::function<void(const Trade&)> callback): callback(callback) {};
    void sendTrade(const Trade& trade) const {
        callback(trade);
    };
};

class TradeQuoteEmitter {
private:
    CsvReader* csvReader;
    MarketDataClient* marketDataClient;
    OrderEntryClient* orderEntryClient;

public:
    std::chrono::time_point<std::chrono::steady_clock> startTime = std::chrono::steady_clock::now();
    std::optional<std::chrono::nanoseconds> firstMessageTime{std::nullopt};

    TradeQuoteEmitter(CsvReader* reader,
        MarketDataClient* marketDataClient,
        OrderEntryClient* orderEntryClient): csvReader(reader), marketDataClient(marketDataClient),orderEntryClient(orderEntryClient) {}

    void run(std::stop_token stopToken) {
        while (!stopToken.stop_requested()) {
            std::optional<Message> csvLine = this->csvReader->readNextRecord();
            if (!csvLine){break;}

            Message messageValue = csvLine.value();
            std::chrono::nanoseconds messageTime = std::chrono::nanoseconds{
                std::visit([](const auto& msg) -> uint64_t {
                    return msg.ts_ns;
                }, messageValue)
            };
            if (!firstMessageTime) {
                firstMessageTime = std::optional<std::chrono::nanoseconds>(messageTime);
            }

            const auto targetTime = startTime + std::chrono::nanoseconds(messageTime - firstMessageTime.value());
            std::this_thread::sleep_until(targetTime);

            if (std::holds_alternative<Quote>(messageValue)) {
                marketDataClient->sendQuote(std::get<Quote>(messageValue));
            }
            else if (std::holds_alternative<Trade>(messageValue)) {
                orderEntryClient->sendTrade(std::get<Trade>(messageValue));
            }
            else {
                throw std::logic_error("Unknown message type");
            }
        }
    }
};
#endif //SLIPSTREAM_CLIENTS_H
