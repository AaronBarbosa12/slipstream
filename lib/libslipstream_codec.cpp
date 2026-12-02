#include "libslipstream_codec.h"

#include <cstring>

/*
Quote ByteArrayToQuote(const std::vector<std::byte>& bytes) {
    if constexpr(std::endian::native != std::endian::little) {
        throw std::logic_error("Not implemented: Decoding only supported on little-endian devices");
    }

    Quote quote{};
    std::memcpy(&quote, bytes.data() + sizeof(FrameHeader), sizeof(Quote));
    return quote;
}
*/
// std::vector<std::byte> messageToByteArray(const Message& message){
//     //TODO: Should we add support for big endian devices?
//     if constexpr (std::endian::native != std::endian::little) {
//         throw std::logic_error("Not implemented: Encoding only supported on little-endian devices");
//     }
//     FrameHeader frameHeader{sizeof(Message), message.frameType};
//
//     std::vector<std::byte> bytes(sizeof(frameHeader) + sizeof(frameHeader));
//     std::memcpy(bytes.data(), &frameHeader, sizeof(frameHeader));
//     std::memcpy(bytes.data() + sizeof(frameHeader), &message, sizeof(message));
//     return bytes;
// }