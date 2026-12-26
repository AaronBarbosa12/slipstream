#ifndef SLIPSTREAM_NETWORKING_H
#define SLIPSTREAM_NETWORKING_H

#include <deque>
#include <functional>

#include "libslipstream_codec.h"

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <mutex>
#include <string>
#include <system_error>
#include <unistd.h>
#include <optional>
#include <random>
#include <variant>
#include <vector>
#include <arpa/inet.h>// For networking operations
#include <thread>

constexpr int RANDOM_SEED = std::mt19937::default_seed;

constexpr std::string_view marketDataListenerHost = "127.0.0.1";
constexpr uint16_t marketDataListenerPort = 14200;

constexpr std::string_view orderEntryListenerHost = "127.0.0.1";
constexpr uint16_t orderEntryListenerPort = 14300;

[[noreturn]] inline void throwSocketError(std::string_view message) {
  throw std::system_error(errno, std::generic_category(), std::string{message});
}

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

  Socket(Socket&& other) noexcept{
    socket_fd = std::exchange(other.socket_fd, -1);
  }

  Socket& operator=(Socket&& other) noexcept{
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

  [[nodiscard]] int get() const{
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
  std::mutex* pollMutex;
  std::condition_variable* cv;

public:
  explicit TCPByteStream(const Socket& socket, std::mutex* pollMutex, std::condition_variable* cv) : socket(socket), pollMutex(pollMutex), cv(cv) {}

  // Delete copy constructor and copy assignment
  TCPByteStream(const TCPByteStream&) = delete;
  TCPByteStream& operator=(const TCPByteStream&) = delete;

  // Delete move constructor and move assignment
  TCPByteStream(TCPByteStream&&) = delete;
  TCPByteStream& operator=(TCPByteStream&&) = delete;

  virtual std::optional<uint16_t> GetData(std::byte* bytePtr, const uint16_t maxLength) override {
    std::unique_lock<std::mutex> lock(*pollMutex);
    (*cv).wait(lock);

    size_t bytesReceived = recv(
        socket.get(), // Connected socket's file descriptor
        bytePtr,            // Where to write the incoming bytes
        maxLength,          // Maximum number of bytes to receive
        0                   // Default behaviour
    );
    if (bytesReceived == -1) { // An error occurred. Check errno to determine why.
      return std::nullopt;
    }
    return bytesReceived;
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
struct IFeedTransport {
    virtual ~IFeedTransport() = default;
    virtual void
    start(std::function<void(const Message&)>
              onMessage) = 0; // callback format std::function<ReturnType(ParameterTypes...)>
};

class ByteStreamHandler : public IFeedTransport {
  private:
    IByteStream* _byteStreamProvider;

    static Message decodeMessage(std::byte* bytesPtr, uint8_t messageType);

  public:
    ByteStreamHandler(IByteStream* byteStreamProvider);

    void start(std::function<void(const Message&)> onMessage) override;
};

#endif // SLIPSTREAM_NETWORKING_H
