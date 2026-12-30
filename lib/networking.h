#ifndef SLIPSTREAM_NETWORKING_H
#define SLIPSTREAM_NETWORKING_H

#include <deque>
#include <functional>

#include "libslipstream_codec.h"

#include <algorithm>
#include <arpa/inet.h> // For networking operations
#include <cerrno>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <variant>
#include <vector>

constexpr static uint16_t HEADER_SIZE = sizeof(FrameHeader);

constexpr int RANDOM_SEED = std::mt19937::default_seed;

constexpr std::string_view marketDataListenerHost = "127.0.0.1";
constexpr uint16_t marketDataListenerPort = 14200;

constexpr std::string_view orderEntryListenerHost = "127.0.0.1";
constexpr uint16_t orderEntryListenerPort = 14300;

[[noreturn]] inline void throwSocketError(std::string_view message) {
    throw std::system_error(errno, std::generic_category(), std::string{message});
}

enum class StreamStatus { Active, Completed };

// RAII wrapper around socket class - for exception safety purposes
// socket is automatically closed if bind(), accept(), or other such functions throw
class Socket {
  private:
    int socket_fd{-1};

  public:
    Socket() = default;
    explicit Socket(const int fd) : socket_fd(fd) {}

    // No copying - double deletions would then be possible
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    // Move constructor
    Socket(Socket&& other) noexcept {
        socket_fd = std::exchange(other.socket_fd, -1);
    }
    // Move assignment
    Socket& operator=(Socket&& other) noexcept {
        if (this != &other) {
            if (this->socket_fd != -1) {
                close(this->socket_fd);
            }
            this->socket_fd = std::exchange(other.socket_fd, -1);
        }
        return *this;
    }

    ~Socket() {
        if (socket_fd != -1) {
            close(socket_fd);
        }
    }

    int get() const {
        return socket_fd;
    }
};

class IByteStream {
  public:
    virtual ~IByteStream() = default;
    virtual std::optional<uint16_t> GetData(std::byte* bytePtr, uint16_t maxLength) = 0;
};

size_t getMessageSize(const Message& message);

class TCPByteStream : public IByteStream {
  private:
    const Socket& socket;

  public:
    explicit TCPByteStream(const Socket& socket) : socket(socket) {}

    // Delete copy constructor and copy assignment
    TCPByteStream(const TCPByteStream&) = delete;
    TCPByteStream& operator=(const TCPByteStream&) = delete;

    // Delete move constructor and move assignment
    TCPByteStream(TCPByteStream&&) = delete;
    TCPByteStream& operator=(TCPByteStream&&) = delete;

    virtual std::optional<uint16_t> GetData(std::byte* bytePtr, const uint16_t maxLength) override {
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
};

class ByteStreamSimulator : public IByteStream {
  public:
    ByteStreamSimulator(const std::vector<Message>& messages,
                        const std::vector<size_t> packetSizes = {},
                        const bool shouldValidatePacketSizes =
                            true // for debugging purposes only (testing incomplete headers)
    );

    ByteStreamSimulator() = default;
    ByteStreamSimulator(const ByteStreamSimulator&) = delete;
    ByteStreamSimulator& operator=(const ByteStreamSimulator&) = delete;
    ByteStreamSimulator(ByteStreamSimulator&&) = delete;
    ByteStreamSimulator& operator=(ByteStreamSimulator&&) = delete;
    ~ByteStreamSimulator() override = default;

    size_t getSize() const {
        return byteStreamSize_;
    };

    virtual std::optional<uint16_t> GetData(std::byte* bytePtr, const uint16_t maxLength) override;

  private:
    std::unique_ptr<std::byte[]> buffer_;
    size_t byteStreamSize_{};
    size_t currentPosition_{};

    std::vector<size_t> packetSizes_;
    std::vector<size_t>::iterator packetSizesIter_;

    void validatePacketSizes() const;

    void generatePacketSizes();
};

// Processes incoming stream of data in real time and
// converts it to corresponding object
struct BufferState {
    // Allocate buffer to store incoming bytes
    // As per the FrameHeader definition - the body length can be
    // any number that fits in a uint16_t
    constexpr static uint16_t bufferAllocationSize = std::numeric_limits<uint16_t>::max();

    std::unique_ptr<std::byte[]> bytes = std::make_unique<std::byte[]>(bufferAllocationSize);

    uint16_t totalBufferedBytes = 0; // How many bytes have been read into the buffer so far
    uint16_t messageSize{};          // Expected length of current message (not including header)
    FrameHeader header;
};

class ByteStreamHandler {
  private:
    IByteStream* _byteStreamProvider;
    std::function<void(const Message&)> onMessage;
    BufferState bufferState;

    static Message decodeMessage(std::byte* bytesPtr, uint8_t messageType);

  public:
    ByteStreamHandler(IByteStream* byteStreamProvider,
                      const std::function<void(const Message&)> onMessage);
    StreamStatus processAvailableBytes(const size_t maxBytesToProcess);
};

#endif // SLIPSTREAM_NETWORKING_H
