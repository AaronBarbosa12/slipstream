#include "networking.h"

#include <arpa/inet.h> // For networking operations
#include <cerrno>
#include <iostream>
#include <limits>
#include <numeric>
#include <print>
#include <string>
#include <sys/socket.h>
#include <system_error>
#include <unistd.h>
#include <utility>

[[noreturn]] void throwSocketError(std::string_view message) {
    throw std::system_error(errno, std::generic_category(), std::string{message});
}

Socket::Socket(const int fd) : socket_fd(fd) {}

Socket::Socket(Socket&& other) noexcept {
    socket_fd = std::exchange(other.socket_fd, -1);
}

Socket& Socket::operator=(Socket&& other) noexcept {
    if (this != &other) {
        if (this->socket_fd != -1) {
            close(this->socket_fd);
        }
        this->socket_fd = std::exchange(other.socket_fd, -1);
    }
    return *this;
}

Socket::~Socket() {
    if (socket_fd != -1) {
        close(socket_fd);
    }
}

int Socket::get() const {
    return socket_fd;
}

TCPByteStream::TCPByteStream(const Socket& socket) : socket(socket) {}

std::optional<uint16_t> TCPByteStream::GetData(std::byte* bytePtr, const uint16_t maxLength) {
    if (maxLength == 0)
        return 0;

    const ssize_t bytesReceived = recv(socket.get(), // Connected socket's file descriptor
                                       bytePtr,      // Where to write the incoming bytes
                                       maxLength,    // Maximum number of bytes to receive
                                       MSG_DONTWAIT  // Non-blocking
    );
    if (bytesReceived == 0) {
        /*
         * the remote peer has performed an orderly shutdown
         * (closed its side of the connection) and no more data will be sent
         */
        return std::nullopt;
    }

    if (bytesReceived == -1) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            // nothing available right now
            return 0;
        } else if (errno == EINTR) {
            // Interrupted system call
            return 0;
        } else {
            // socket error
            throwSocketError("Failed to receive data");
        }
    }
    return static_cast<uint16_t>(bytesReceived); // we're sure it's not signed at this point
}

size_t ByteStreamSimulator::getSize() const {
    return byteStreamSize_;
}

size_t getMessageSize(const Message& message) {
    return std::visit([](const auto& msg) { return sizeof(msg); }, message);
}

ByteStreamSimulator::ByteStreamSimulator(const std::vector<Message>& messages,
                                         const std::vector<size_t> packetSizes,
                                         const bool shouldValidatePacketSizes)
    : packetSizes_(packetSizes) {
    // Calculate the total number of bytes required to store
    // all messages, including their frame headers.
    size_t byteStreamSize = 0;
    for (const auto& message : messages) {
        byteStreamSize += sizeof(FrameHeader) + getMessageSize(message);
    }
    byteStreamSize_ = byteStreamSize;

    buffer_ = std::make_unique<std::byte[]>(byteStreamSize);

    std::byte* bufferWriteHead = buffer_.get();
    for (const Message& message : messages) {
        const auto bytesWritten = std::visit(
            [bufferWriteHead](const auto& record) {
                return messageToByteArray(record, bufferWriteHead);
            },
            message);
        bufferWriteHead += bytesWritten;
    }

    // Encode all of the messages and write them into a fixed size buffer
    if (packetSizes.empty()) {
        generatePacketSizes();
    }
    if (shouldValidatePacketSizes) {
        validatePacketSizes();
    } else {
        std::println("[Warning] ByteStreamSimulator: Packet size validation is disabled.]");
    }
    packetSizesIter_ = packetSizes_.begin();
}

std::optional<uint16_t> ByteStreamSimulator::GetData(std::byte* bytePtr, const uint16_t maxLength) {
    if (currentPosition_ >= byteStreamSize_ || packetSizesIter_ == packetSizes_.end()) {
        return std::nullopt;
    }

    if (maxLength == 0) {
        return 0;
    }

    size_t& currentPacketSize = *packetSizesIter_; // number of bytes we've "recieved" up until now
    const size_t remainingBytes =
        byteStreamSize_ -
        currentPosition_; // number of bytes left to be read out (across all messages)

    const uint16_t numBytesToCopy = static_cast<uint16_t>(
        std::min<size_t>({remainingBytes,
                          maxLength, // maximum number of bytes the user is willing to read out
                          currentPacketSize}));

    // We may request fewer bytes than the current
    // packet contains. Preserve the remainder for the next read.
    currentPacketSize -= static_cast<size_t>(numBytesToCopy);

    // Advance only after consuming the ENTIRE current packet.
    if (currentPacketSize == 0) {
        ++packetSizesIter_;
    }

    std::memcpy(bytePtr, buffer_.get() + currentPosition_, numBytesToCopy);

    currentPosition_ += numBytesToCopy;
    // Safe because numBytesToCopy cannot exceed maxLength.
    return numBytesToCopy;
}

void ByteStreamSimulator::validatePacketSizes() const {
    // Every packet must contain at least one byte.
    if (std::ranges::contains(packetSizes_, size_t{0})) {
        throw std::invalid_argument("Packet sizes must be positive");
    }

    const size_t totalPacketSize =
        std::accumulate(packetSizes_.begin(), packetSizes_.end(), size_t{0});

    if (totalPacketSize != byteStreamSize_) {
        throw std::invalid_argument("Packet sizes must equal the total byte stream length");
    }
}

void ByteStreamSimulator::generatePacketSizes() {
    std::mt19937 engine{RANDOM_SEED};

    size_t remainingBytes = byteStreamSize_;

    while (remainingBytes > 0) {
        // Generate a random packet size between 1 and remainingBytes,
        // inclusive of both endpoints.
        std::uniform_int_distribution<size_t> distribution(1, remainingBytes);

        const size_t packetSize = distribution(engine);

        packetSizes_.push_back(packetSize);
        remainingBytes -= packetSize;
    }
}

Message ByteStreamHandler::decodeMessage(std::byte* bytesPtr, uint8_t messageType) {
    Message decodedMessage;
    switch (static_cast<FrameType>(messageType)) {
    case FrameType::Quote:
        return byteArrayToMessage<Quote>(bytesPtr);
    case FrameType::Trade:
        return byteArrayToMessage<Trade>(bytesPtr);
    case FrameType::Heartbeat:
        return byteArrayToMessage<Heartbeat>(bytesPtr);
    case FrameType::NewOrder:
        return byteArrayToMessage<NewOrder>(bytesPtr);
    case FrameType::SessionControl:
        return byteArrayToMessage<SessionControl>(bytesPtr);
    default:
        throw std::invalid_argument("Unsupported frame type");
    }
}

ByteStreamHandler::ByteStreamHandler(IByteStream* byteStreamProvider,
                                     const std::function<void(const Message&)> onMessage)
    : _byteStreamProvider(byteStreamProvider), onMessage(onMessage) {}

StreamStatus ByteStreamHandler::processAvailableBytes(std::size_t maxBytesToProcess) {
    /*
     * Read a fixed amount of bytes from the socket into the buffer
     * Process any complete messages we receive
     *
     * This is to prevent a single client from monopolizing the CPU
     */

    std::size_t byteBudget{maxBytesToProcess};

    // keep running while we can still receive bytes OR there are unprocessed messages in the buffer
    while (byteBudget > 0 ||
           (bufferState.messageSize > 0 &&
            bufferState.totalBufferedBytes >= bufferState.messageSize + HEADER_SIZE)) {
        uint16_t numBytesToRead{};
        if (bufferState.totalBufferedBytes < HEADER_SIZE) {
            // ^ if true, we don't know the true messageSize yet (haven't received the full
            // header yet), so instead just grab as many bytes as we can.
            numBytesToRead = bufferState.bufferAllocationSize - bufferState.totalBufferedBytes;
        } else if (bufferState.messageSize < (bufferState.totalBufferedBytes - HEADER_SIZE)) {
            // no need to read more until we're done parsing the current message(s)
            numBytesToRead = 0;
        } else {
            numBytesToRead = bufferState.messageSize -
                             (bufferState.totalBufferedBytes -
                              HEADER_SIZE); // read out just enough to get the next message
        }

        numBytesToRead = static_cast<uint16_t>(std::min<std::size_t>(byteBudget, numBytesToRead));

        if (numBytesToRead > 0) {
            std::optional<uint16_t> numBytesReceived = _byteStreamProvider->GetData(
                bufferState.bytes.get() + bufferState.totalBufferedBytes, numBytesToRead);

            if (!numBytesReceived.has_value()) {
                if (bufferState.totalBufferedBytes != 0) {
                    throw std::runtime_error("Stream ended with an incomplete frame");
                }
                return StreamStatus::Completed;
            }
            if (numBytesReceived.value() == 0) {
                // nothing left to process for now
                return StreamStatus::Active;
            }

            bufferState.totalBufferedBytes += numBytesReceived.value();
            byteBudget -= numBytesReceived.value();
        }
        /*
         * Step 1: Decode the message header
         * - totalBufferedBytes >= sizeof(FrameHeader): We've received enough bytes to decode
         * the Header
         * - messageSize == 0: We haven't decoded the header already
         */
        if (bufferState.totalBufferedBytes >= HEADER_SIZE && bufferState.messageSize == 0) {
            std::memcpy(&bufferState.header, bufferState.bytes.get(), HEADER_SIZE);

            // validate messageSize is equal to the expected value
            if (getMessageSize(bufferState.header.msg_type) != bufferState.header.body_len) {
                throw std::runtime_error("Invalid frame body length");
            }

            bufferState.messageSize = bufferState.header.body_len;
        }

        /*
         * Step 2: Check whether the whole message has arrived.
         */
        if (bufferState.messageSize != 0 &&
            (bufferState.totalBufferedBytes - HEADER_SIZE) >= bufferState.messageSize) {
            Message reconstructedMessage =
                decodeMessage(bufferState.bytes.get(), bufferState.header.msg_type);
            onMessage(reconstructedMessage);

            // Get ready to receive the next message

            // Move the next message to the start of the buffer
            std::memmove(
                bufferState.bytes.get(),                                           // Destination
                bufferState.bytes.get() + (HEADER_SIZE + bufferState.messageSize), // Source
                bufferState.totalBufferedBytes -
                    (bufferState.messageSize + HEADER_SIZE) // Amount to move
            );
            bufferState.totalBufferedBytes -= (bufferState.messageSize + HEADER_SIZE);
            if (bufferState.totalBufferedBytes >= HEADER_SIZE) {
                std::memcpy(&bufferState.header, bufferState.bytes.get(), HEADER_SIZE);

                // validate messageSize is equal to the expected value
                if (getMessageSize(bufferState.header.msg_type) != bufferState.header.body_len) {
                    throw std::runtime_error("Invalid frame body length");
                }

                bufferState.messageSize = bufferState.header.body_len;
            } else {
                bufferState.messageSize = 0;
                bufferState.header = FrameHeader();
            }
        }
    }
    return StreamStatus::Active;
}
