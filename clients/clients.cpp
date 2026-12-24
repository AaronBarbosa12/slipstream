//
// Created by Aaron B on 12/13/2026.
//

#include "clients.h"
#include <iostream>

MarketDataClient::MarketDataClient(std::function<void(std::span<const std::byte>)> callback)
    : callback(std::move(callback)) {}

void MarketDataClient::sendQuote(const Quote& quote) {
    messageToByteArray(quote, quoteBuffer.data());
    callback(quoteBuffer);
}

OrderEntryClient::OrderEntryClient(std::function<void(std::span<const std::byte>)> callback)
    : callback(std::move(callback)) {}

void OrderEntryClient::sendTrade(const Trade& trade) {
    messageToByteArray(trade, tradeBuffer.data());
    callback(tradeBuffer);
}

TradeQuoteEmitter::TradeQuoteEmitter(CsvReader* reader, MarketDataClient* marketDataClient,
                                     OrderEntryClient* orderEntryClient)
    : csvReader(reader), marketDataClient(marketDataClient), orderEntryClient(orderEntryClient) {}

void TradeQuoteEmitter::run(std::stop_token stopToken) {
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
