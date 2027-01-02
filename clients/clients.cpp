//
// Created by Aaron B on 12/13/2026.
//

#include "clients.h"

#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <print>
#include <stdexcept>
#include <sys/socket.h>
#include <thread>

Socket connectToServer(const std::string_view listenerHost, const uint16_t listenerPort) {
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

void sendMessageBuffer(const Socket& socket, std::span<const std::byte> messageBuffer) {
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

MarketDataClient::MarketDataClient(IMessageTransportStrategy& transportStrategy)
    : transportStrategy(transportStrategy) {}

void MarketDataClient::send(const Message& message) const {
    transportStrategy.send(message);
}

OrderEntryClient::OrderEntryClient(IMessageTransportStrategy& transportStrategy)
    : transportStrategy(transportStrategy) {}

void OrderEntryClient::send(const Message& message) const {
    transportStrategy.send(message);
}

MessageClients::MessageClients(const std::string_view symbol,
                               IMessageTransportStrategy& marketDataTransportStrategy,
                               IMessageTransportStrategy& orderEntryTransportStrategy)
    : symbol(symbol), marketDataTransportStrategy(marketDataTransportStrategy),
      orderEntryTransportStrategy(orderEntryTransportStrategy) {}

void MessageClients::run(std::stop_token stopToken) {
    CsvReader csvReader{symbol};
    MarketDataClient marketDataClient{marketDataTransportStrategy};
    OrderEntryClient orderEntryClient{orderEntryTransportStrategy};

    using namespace std::chrono_literals;
    const std::chrono::time_point<std::chrono::steady_clock> startTime =
        std::chrono::steady_clock::now();
    std::optional<std::chrono::nanoseconds> timeStampFirstMessage{std::nullopt};

    while (!stopToken.stop_requested()) {
        std::optional<Message> csvLine = csvReader.readNextRecord();
        if (!csvLine) {
            std::println("MESSAGE_CLIENT: Reached end of file, stopping client thread...");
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
            marketDataClient.send(messageValue);
        } else if (std::holds_alternative<Trade>(messageValue)) {
            orderEntryClient.send(messageValue);
        } else {
            throw std::logic_error("Unknown message type");
        }
    }
}
