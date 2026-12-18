#ifndef SLIPSTREAM_NETWORKING_H
#define SLIPSTREAM_NETWORKING_H

#include <algorithm>
#include <deque>
#include <functional>

#include "libslipstream_codec.h"

#include <gtest/gtest-message.h>
#include <optional>
#include <random>
#include <variant>
#include <vector>

constexpr int RANDOM_SEED = std::mt19937::default_seed;

class IByteStream {
  public:
    virtual ~IByteStream() = default;
    virtual std::optional<uint16_t> GetData(std::byte* bytePtr, uint16_t maxLength) = 0;
};

size_t getMessageSize(const Message& message);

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
