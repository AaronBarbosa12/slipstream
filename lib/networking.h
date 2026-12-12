#ifndef SLIPSTREAM_NETWORKING_H
#define SLIPSTREAM_NETWORKING_H

#include <deque>
#include <functional>

#include "libslipstream_codec.h"

#include <random>
#include <variant>
#include <gtest/gtest-message.h>

constexpr int RANDOM_SEED = std::mt19937::default_seed;

class IByteStream {
public:
    virtual ~IByteStream() = default;
    virtual std::optional<uint16_t> GetData(std::byte* bytePtr, uint16_t maxLength) = 0;
};

inline size_t getMessageSize(const Message& message) {
    return std::visit([](const auto& msg) {return sizeof(msg);}, message);
}
class ByteStreamSimulator : public IByteStream {
public:
    ByteStreamSimulator(const std::vector<Message>& messages) {
        // Encode all of the messages and write them into a fixed size buffer
        size_t byteStreamSize = 0;
        for (const auto& message : messages) {
            byteStreamSize += sizeof(FrameHeader) + getMessageSize(message);
        }
        buffer = std::make_unique<std::byte[]>(byteStreamSize);

        std::byte* bufferWriteHead = buffer.get();
        for (const Message& message : messages) {
            const auto bytesWritten = std::visit([bufferWriteHead](const auto& record) {
                return messageToByteArray(record, bufferWriteHead);
            }, message);
            bufferWriteHead += bytesWritten;
        }
        posByteStream = buffer.get();
        endOfByteStream = buffer.get() + byteStreamSize;
    }

    ByteStreamSimulator() = default;
    ByteStreamSimulator(const ByteStreamSimulator&) = delete;
    ByteStreamSimulator& operator=(const ByteStreamSimulator&) = delete;
    ByteStreamSimulator(ByteStreamSimulator&&) = delete;
    ByteStreamSimulator& operator=(ByteStreamSimulator&&) = delete;
    ~ByteStreamSimulator() override = default;

    virtual std::optional<uint16_t> GetData(std::byte* bytePtr, const uint16_t maxLength) override {
        if (posByteStream >= endOfByteStream) {
            return std::nullopt;
        }
        // If there's bytes remaining, copy some random number
        // of bytes into the byte stream (to simulate a TCP stream)
        const uint16_t remainingBytes = endOfByteStream - posByteStream;
        std::uniform_int_distribution<uint16_t> distribution(1, std::min(maxLength, remainingBytes));
        const uint16_t numBytesToCopy = std::min(maxLength, remainingBytes);//distribution(engine);

        std::memcpy(bytePtr, posByteStream, numBytesToCopy);
        posByteStream += numBytesToCopy;
        return numBytesToCopy;
    }

private:
    std::unique_ptr<std::byte[]> buffer;
    std::byte* posByteStream;
    std::byte* endOfByteStream;

    std::mt19937 engine{RANDOM_SEED};
};

// Processes incoming stream of data in real time and
// converts it to corresponding object
struct IFeedTransport{
    virtual ~IFeedTransport() = default;
    virtual void start(std::function<void(const Message&)> onMessage) = 0; // callback format std::function<ReturnType(ParameterTypes...)>
    // virtual void stop() = 0;
};

class ByteStreamHandler: public IFeedTransport {
private:
    IByteStream* _byteStreamProvider;

    static Message decodeMessage(std::byte* bytesPtr, uint8_t messageType){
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
    ByteStreamHandler(IByteStream* byteStreamProvider): _byteStreamProvider(byteStreamProvider){}

    void start(std::function<void(const Message&)> onMessage) override{
        // Allocate buffer to store incoming bytes
        // As per the FrameHeader definition - the body length can be
        // any number that fits in a uint16_t
        constexpr uint16_t bufferAllocationSize = std::numeric_limits<uint16_t>::max();
        auto bytes = std::make_unique<std::byte[]>(bufferAllocationSize);

        uint16_t totalReceivedBytes = 0; // How many bytes have been read into the buffer so far
        uint16_t messageSize{}; // Expected length of current message (not including header)
        FrameHeader header;

        while (true) {
            constexpr uint16_t frameSize = sizeof(header);

            uint16_t numBytesToRead = messageSize - (totalReceivedBytes - frameSize);
            auto numBytesReceived = _byteStreamProvider->GetData(
                bytes.get() + totalReceivedBytes,
                bufferAllocationSize//totalReceivedBytes < frameSize ? bufferAllocationSize : numBytesToRead
                // ^ if true, we don't know the true messageSize yet (haven't received the full header yet),
                // so instead just grab as many bytes as we can. If false, read out just enough to get the next message
            );

            if (!numBytesReceived.has_value() && messageSize == 0){
                break; //no more data to read out, we're done
            }
            if (numBytesReceived) {
                totalReceivedBytes += numBytesReceived.value();
            }
            /*
             * Step 1: Decode the message header
             * - totalReceivedBytes >= sizeof(FrameHeader): We've received enough bytes to decode the Header
             * - messageSize == 0: We haven't decoded the header already
             */
            if (totalReceivedBytes >= frameSize && messageSize == 0) {
                std::memcpy(&header, bytes.get(), frameSize);
                messageSize = header.body_len;
            }

            /*
             * Step 2: Check whether the whole message has arrived.
             */
            if (messageSize != 0 && (totalReceivedBytes - frameSize) >= messageSize) {
                Message reconstructedMessage = decodeMessage(bytes.get(), header.msg_type);
                onMessage(reconstructedMessage);

                // Get ready to receive the next message

                // Move the next message to the start of the buffer
                std::memmove(
                    bytes.get(), //Destination
                    bytes.get() + (frameSize + messageSize), // Source
                    totalReceivedBytes - (messageSize + frameSize)// Amount to move
                );
                totalReceivedBytes -= (messageSize + frameSize);
                if (totalReceivedBytes >= frameSize){
                    std::memcpy(&header, bytes.get(), frameSize);
                    messageSize = header.body_len;
                }
                else {
                    messageSize = 0;
                    header = FrameHeader();
                }
            }
        }

    }
};

#endif //SLIPSTREAM_NETWORKING_H
