#ifndef SLIPSTREAM_CLIENTS_H
#define SLIPSTREAM_CLIENTS_H
#include "../lib/csv_reader.h"
#include "../lib/libslipstream_codec.h"
#include "../lib/networking.h"
#include <functional>
#include <print>
#include <span>
#include <thread>

[[nodiscard]] inline Socket connectToServer(const std::string_view listenerHost,
                                            const uint16_t listenerPort) {
    Socket clientSocket{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};

    if (clientSocket.get() == -1) {
        throwSocketError("Failed to create client socket");
    }

    // Specify the remote server's IPv4 address and port.
    // Bind socket to IP + port
    sockaddr_in listeningSocketAddress{};
    listeningSocketAddress.sin_family = AF_INET;
    listeningSocketAddress.sin_addr.s_addr = inet_addr(listenerHost.data());
    listeningSocketAddress.sin_port = htons(listenerPort);

    if (inet_pton(
            AF_INET,                         // we're converting an ipv4 address
            listenerHost.data(),             // input ip address
            &listeningSocketAddress.sin_addr // where to store the output (a binary ip address)
            ) != 1) {
        throw std::invalid_argument("Invalid server IP address");
    }

    // Request a TCP connection to the server.
    // blocks until a connection is established or we get a failure
    if (connect(
            clientSocket.get(), // file descriptor for the local socket
            reinterpret_cast<const sockaddr*>(&listeningSocketAddress), // remote server's ip + port
            sizeof(listeningSocketAddress) // Number of bytes in the address structure (remember, we
                                           // passed in a pointer)
            ) == -1) {
        throwSocketError("Failed to connect to server");
    }

    return clientSocket;
}

inline void sendMessageBuffer(const Socket& socket, std::span<const std::byte> messageBuffer) {
    /*
     * Send until the entire MessageBuffer has been processed
     */
    while (!messageBuffer.empty()) {
        const ssize_t bytesSent =
            send(socket.get(),         // Connected socket's file descriptor
                 messageBuffer.data(), // Pointer to the bytes we want to send
                 messageBuffer.size(), // Number of bytes to send (for a byte span)
                 MSG_NOSIGNAL
                 //  ^ Prevents the OS from raising a SIGPIPE signal (which crashes the
                 //  program by default) if the remote peer has closed the connection. Instead,
                 //  send() safely returns -1 and sets errno to EPIPE
            );

        if (bytesSent == -1) {
            if (errno == EINTR) {
                continue; // interrupted system call, retry
            }
            throwSocketError("Failed to send message buffer");
        }

        /*
         * Not a big deal if we receive nothing on the server side,
         * since clients are probably just preparing messages
         *
         * Something has gone wrong though if we make it this far, yet nothing is sent
         */
        if (bytesSent == 0) {
            throwSocketError("No bytes sent from MessageBuffer");
        }

        messageBuffer = messageBuffer.subspan(static_cast<size_t>(bytesSent));
    }
}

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
    explicit MarketDataClient(IMessageTransportStrategy& transportStrategy)
        : transportStrategy(transportStrategy) {};
    void send(const Message& message) const;
};

class OrderEntryClient {
  private:
    static constexpr size_t frameSize = sizeof(FrameHeader) + sizeof(Trade);
    IMessageTransportStrategy& transportStrategy;

  public:
    explicit OrderEntryClient() = default;
    explicit OrderEntryClient(IMessageTransportStrategy& transportStrategy)
        : transportStrategy(transportStrategy) {};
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
                            IMessageTransportStrategy& orderEntryTransportStrategy)
        : symbol(symbol), marketDataTransportStrategy(marketDataTransportStrategy),
          orderEntryTransportStrategy(orderEntryTransportStrategy) {};
    void run(std::stop_token stopToken);
};
#endif // SLIPSTREAM_CLIENTS_H
