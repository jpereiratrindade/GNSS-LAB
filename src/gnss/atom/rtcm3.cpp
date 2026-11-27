#include "gnss/atom/rtcm3.hpp"
#include "gnss/atom/bit_reader.hpp"

namespace gnss::atom {

std::uint32_t crc24q(std::string_view data) noexcept {
    std::uint32_t crc = 0;
    for (unsigned char b : data) {
        crc ^= static_cast<std::uint32_t>(b) << 16;
        for (int k = 0; k < 8; ++k) {
            crc <<= 1;
            if ((crc & 0x1000000U) != 0) {
                crc ^= 0x1864CFBU;
            }
            crc &= 0xFFFFFFU;
        }
    }
    return crc;
}

Rtcm3ScanResult scan_rtcm3(std::string_view data) {
    Rtcm3ScanResult result;
    std::size_t pos = 0;
    while (pos < data.size()) {
        if (pos + 6 > data.size() ||
            static_cast<unsigned char>(data[pos]) != 0xD3U ||
            (static_cast<unsigned char>(data[pos + 1]) & 0xFCU) != 0U) {
            ++result.unparsed_bytes;
            ++pos;
            continue;
        }
        const std::size_t len =
            ((static_cast<std::size_t>(static_cast<unsigned char>(data[pos + 1])) & 0x03U) << 8) |
            static_cast<std::size_t>(static_cast<unsigned char>(data[pos + 2]));
        const std::size_t end = pos + len + 6;
        if (end > data.size()) {
            ++result.crc_or_length_failures;
            ++result.unparsed_bytes;
            ++pos;
            continue;
        }

        const auto expected_crc =
            (static_cast<std::uint32_t>(static_cast<unsigned char>(data[end - 3])) << 16) |
            (static_cast<std::uint32_t>(static_cast<unsigned char>(data[end - 2])) << 8) |
            static_cast<std::uint32_t>(static_cast<unsigned char>(data[end - 1]));

        if (crc24q(data.substr(pos, len + 3)) != expected_crc) {
            ++result.crc_or_length_failures;
            ++result.unparsed_bytes;
            ++pos;
            continue;
        }

        Rtcm3Frame frame;
        frame.index = result.frames_valid;
        frame.byte_offset = pos;
        frame.payload_length = len;
        frame.payload = data.substr(pos + 3, len);
        if (len >= 2) {
            BitReader reader(frame.payload);
            if (auto msg = reader.read_u64(0, 12)) {
                frame.message_number = static_cast<std::uint16_t>(*msg);
            }
        }
        result.frames.push_back(frame);
        ++result.frames_valid;
        pos = end;
    }
    return result;
}

}  // namespace gnss::atom
