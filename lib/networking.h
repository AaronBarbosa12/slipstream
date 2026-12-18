#ifndef SLIPSTREAM_NETWORKING_H
#define SLIPSTREAM_NETWORKING_H

#include <algorithm>
#include <deque>
#include <functional>

#include "libslipstream_codec.h"

#include <gtest/gtest-message.h>
#include <random>
#include <variant>

constexpr int RANDOM_SEED = std::mt19937::default_seed;

class IByteStream {
  public:
    virtual ~IByteStream() = default;
    virtual std::optional<uint16_t> GetData(std::byte* bytePtr, uint16_t maxLength) = 0;
};

inline size_t getMessageSize(const Message& message) {
    return std::visit([](const auto& msg) { return sizeof(msg); }, message);
}
class ByteStreamSimulator : public IByteStream {
  public:
    ByteStreamSimulator(const std::vector<Message>& messages,
                        const std::vector<size_t> packetSizes = {},
                        const bool shouldValidatePacketSizes =
                            true // for debugging purposes only (testing incomplete headers)
                        )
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
            std::clog << "[WARNING] ByteStreamSimulator: Packet size validation is disabled.\n";
        }
        packetSizesIter_ = packetSizes_.begin();
    }

    ByteStreamSimulator() = default;
    ByteStreamSimulator(const ByteStreamSimulator&) = delete;
    ByteStreamSimulator& operator=(const ByteStreamSimulator&) = delete;
    ByteStreamSimulator(ByteStreamSimulator&&) = delete;
    ByteStreamSimulator& operator=(ByteStreamSimulator&&) = delete;
    ~ByteStreamSimulator() override = default;

    virtual std::optional<uint16_t> GetData(std::byte* bytePtr, const uint16_t maxLength) override {
        if (currentPosition_ >= byteStreamSize_ || packetSizesIter_ == packetSizes_.end()) {
            return std::nullopt;
        }

        if (maxLength == 0) {
            return 0;
        }

        size_t& currentPacketSize =
            *packetSizesIter_; // number of bytes we've "recieved" up until now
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

  private:
    std::unique_ptr<std::byte[]> buffer_;
    size_t byteStreamSize_{};
    size_t currentPosition_{};

    std::vector<size_t> packetSizes_;
    std::vector<size_t>::iterator packetSizesIter_;

    void validatePacketSizes() const {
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

    void generatePacketSizes() {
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
};

// Processes incoming stream of data in real time and
// converts it to corresponding object
struct IFeedTransport {
    virtual ~IFeedTransport() = default;
    virtual void
    start(std::function<void(const Message&)>
              onMessage) = 0; // callback format std::function<ReturnType(ParameterTypes...)>
    // virtual void stop() = 0;
};

class ByteStreamHandler : public IFeedTransport {
  private:
    IByteStream* _byteStreamProvider;

    static Message decodeMessage(std::byte* bytesPtr, uint8_t messageType) {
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

  public:
    ByteStreamHandler(IByteStream* byteStreamProvider) : _byteStreamProvider(byteStreamProvider) {}

    void start(std::function<void(const Message&)> onMessage) override {
        // Allocate buffer to store incoming bytes
        // As per the FrameHeader definition - the body length can be
        // any number that fits in a uint16_t
        constexpr uint16_t bufferAllocationSize = std::numeric_limits<uint16_t>::max();
        auto bytes = std::make_unique<std::byte[]>(bufferAllocationSize);

        uint16_t totalReceivedBytes = 0; // How many bytes have been read into the buffer so far
        uint16_t messageSize{}; // Expected length of current message (not including header)
        FrameHeader header;

        while (true) {
            constexpr uint16_t headerSize = sizeof(header);

            uint16_t numBytesToRead{};
            if (totalReceivedBytes < headerSize) {
                // ^ if true, we don't know the true messageSize yet (haven't received the full
                // header yet), so instead just grab as many bytes as we can.
                numBytesToRead = bufferAllocationSize - totalReceivedBytes;
            } else if (messageSize < (totalReceivedBytes - headerSize)) {
                // no need to read more until we're done parsing the current message(s)
                numBytesToRead = 0;
            } else {
                numBytesToRead =
                    messageSize - (totalReceivedBytes -
                                   headerSize); // read out just enough to get the next message
            }

            if (numBytesToRead > 0) {
                std::optional<uint16_t> numBytesReceived =
                    _byteStreamProvider->GetData(bytes.get() + totalReceivedBytes, numBytesToRead);

                if (!numBytesReceived.has_value()) {
                    if (totalReceivedBytes != 0) {
                        throw std::runtime_error("Stream ended with an incomplete frame");
                    }
                    break; // no more data to read out, we're done
                }

                totalReceivedBytes += numBytesReceived.value();
            }
            /*
             * Step 1: Decode the message header
             * - totalReceivedBytes >= sizeof(FrameHeader): We've received enough bytes to decode
             * the Header
             * - messageSize == 0: We haven't decoded the header already
             */
            if (totalReceivedBytes >= headerSize && messageSize == 0) {
                std::memcpy(&header, bytes.get(), headerSize);
                messageSize = header.body_len;
            }

            /*
             * Step 2: Check whether the whole message has arrived.
             */
            if (messageSize != 0 && (totalReceivedBytes - headerSize) >= messageSize) {
                Message reconstructedMessage = decodeMessage(bytes.get(), header.msg_type);
                onMessage(reconstructedMessage);

                // Get ready to receive the next message

                // Move the next message to the start of the buffer
                std::memmove(bytes.get(),                                    // Destination
                             bytes.get() + (headerSize + messageSize),       // Source
                             totalReceivedBytes - (messageSize + headerSize) // Amount to move
                );
                totalReceivedBytes -= (messageSize + headerSize);
                if (totalReceivedBytes >= headerSize) {
                    std::memcpy(&header, bytes.get(), headerSize);
                    messageSize = header.body_len;
                } else {
                    messageSize = 0;
                    header = FrameHeader();
                }
            }
        }
    }
};

#endif // SLIPSTREAM_NETWORKING_H
