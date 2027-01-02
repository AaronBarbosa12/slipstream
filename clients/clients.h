#ifndef SLIPSTREAM_CLIENTS_H
#define SLIPSTREAM_CLIENTS_H
#include "../lib/csv_reader.h"
#include "../lib/libslipstream_codec.h"
#include "../lib/networking.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <variant>

[[nodiscard]] Socket connectToServer(const std::string_view listenerHost,
                                      const uint16_t listenerPort);

void sendMessageBuffer(const Socket& socket, std::span<const std::byte> messageBuffer);

class IMessageTransportStrategy {
  public:
    virtual ~IMessageTransportStrategy() = default;
    // Delete copying (avoid double closing sockets and such)
    IMessageTransportStrategy(const IMessageTransportStrategy&) = delete;
    IMessageTransportStrategy& operator=(const IMessageTransportStrategy&) = delete;

    IMessageTransportStrategy(IMessageTransportStrategy&&) = default;
    IMessageTransportStrategy& operator=(IMessageTransportStrategy&&) = default;
    IMessageTransportStrategy() = default;

    virtual void send(const Message& message) = 0;
};

// TODO: Make this general for all message types
template <typename T> class TCPTransportStrategy final : public IMessageTransportStrategy {
  private:
    Socket socket;

    // Fixed-size buffer for encoding outgoing frames.
    static constexpr size_t frameSize = sizeof(FrameHeader) + sizeof(T);
    std::array<std::byte, frameSize> messageBuffer;

  public:
    TCPTransportStrategy(const std::string_view host, const uint16_t port)
        : socket(connectToServer(host, port)) {}

    virtual void send(const Message& message) override {
        const T& concreteMessage = std::get<T>(message);
        messageToByteArray(concreteMessage, messageBuffer.data());
        sendMessageBuffer(socket, messageBuffer);
    }
};

class MarketDataClient {
  private:
    static constexpr size_t frameSize = sizeof(FrameHeader) + sizeof(Quote);
    IMessageTransportStrategy& transportStrategy;

  public:
    explicit MarketDataClient() = default;
    explicit MarketDataClient(IMessageTransportStrategy& transportStrategy);
    void send(const Message& message) const;
};

class OrderEntryClient {
  private:
    static constexpr size_t frameSize = sizeof(FrameHeader) + sizeof(Trade);
    IMessageTransportStrategy& transportStrategy;

  public:
    explicit OrderEntryClient() = default;
    explicit OrderEntryClient(IMessageTransportStrategy& transportStrategy);
    void send(const Message& message) const;

    // TODO: Implement in M2/M3
    void onMessage(const Message& message);
    void onNewOrder(const NewOrder& order);
    void onHeartbeat(const Heartbeat& heartbeat);
    void onSessionControl(const SessionControl& control);
};

class MessageClients {
  private:
    std::string symbol;
    IMessageTransportStrategy& marketDataTransportStrategy;
    IMessageTransportStrategy& orderEntryTransportStrategy;

  public:
    explicit MessageClients(const std::string_view symbol,
                            IMessageTransportStrategy& marketDataTransportStrategy,
                            IMessageTransportStrategy& orderEntryTransportStrategy);
    void run(std::stop_token stopToken);
};
#endif // SLIPSTREAM_CLIENTS_H
