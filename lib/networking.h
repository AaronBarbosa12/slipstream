#ifndef SLIPSTREAM_NETWORKING_H
#define SLIPSTREAM_NETWORKING_H

#include <functional>

#include "libslipstream_codec.h"

#include <random>
#include <variant>
#include <gtest/gtest-message.h>

constexpr int RANDOM_SEED = std::mt19937::default_seed;

class IByteStream {
public:
    virtual ~IByteStream() = default;
    virtual int GetData(std::byte* bytePtr, int maxLength) = 0;
};

class ByteStreamSimulator : public IByteStream {
public:
    ByteStreamSimulator(const std::variant<Quote, Trade>& message) {
        //invokes a callable object on the currently active
        //value inside one or more std::variant objects.
        buffer = std::move(std::visit([](const auto& msg) {return messageToByteArray(msg);}, message));
        posByteStream = buffer.get();
        endOfByteStream = buffer.get() + sizeof(FrameHeader) + std::visit([](const auto& msg) {return sizeof(msg);}, message);
    }

    ByteStreamSimulator(const ByteStreamSimulator&) = delete;
    ByteStreamSimulator& operator=(const ByteStreamSimulator&) = delete;
    ByteStreamSimulator(ByteStreamSimulator&&) = delete;
    ByteStreamSimulator& operator=(ByteStreamSimulator&&) = delete;
    ~ByteStreamSimulator() override = default;

    virtual int GetData(std::byte* bytePtr, int maxLength) override {
        // Copy some random number of bytes into the byte stream
        if (posByteStream >= endOfByteStream) {
            return -1;
        }

        auto remainingBytes = endOfByteStream - posByteStream;
        // std::uniform_int_distribution<> distrib(1, std::min(static_cast<long>(maxLength), remainingBytes));
        const int numBytesToCopy = remainingBytes;// distrib(engine);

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
        std::variant<Quote, Trade> decodedMessage;
        switch (static_cast<FrameType>(messageType)) {
            case FrameType::Quote:
                return byteArrayToMessage<Quote>(bytesPtr);
            case FrameType::Trade:
                return byteArrayToMessage<Trade>(bytesPtr);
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

        int totalReceivedBytes = 0; // How many bytes have been read into the buffer so far
        uint16_t messageSize{}; // Expected length of current message (not including header)
        FrameHeader header;

        while (true) {
            constexpr size_t frameSize = sizeof(header);

            auto numBytesReceived = _byteStreamProvider->GetData(
                bytes.get() + totalReceivedBytes,
                bufferAllocationSize//totalReceivedBytes < frameSize ? bufferAllocationSize : (messageSize - (totalReceivedBytes - frameSize))
                // ^ if true, we don't know the true messageSize yet (haven't received the full header yet),
                // so instead just grab as many bytes as we can. If false, read out just enough to get the next message
            );

            if (numBytesReceived == -1) {
                break; //no more data to read out, we're done
            }

            totalReceivedBytes += numBytesReceived;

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
                auto reconstructedMessage = decodeMessage(bytes.get(), header.msg_type);
                onMessage(reconstructedMessage);

                // Get ready to receive the next message
                // std::memmove(
                //     bytes.get(), //Destination
                //     bytes.get() + (frameSize + messageSize), // Source
                //     totalReceivedBytes - (messageSize + frameSize)// Amount to move
                // );
                // totalReceivedBytes -= (messageSize + frameSize);
                // messageSize = 0;
                // header = FrameHeader();
            }
        }

    }
};

#endif //SLIPSTREAM_NETWORKING_H
