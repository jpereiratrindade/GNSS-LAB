#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace gnss::atom {

struct Rtcm3Frame {
    std::size_t index = 0;
    std::size_t byte_offset = 0;
    std::size_t payload_length = 0;
    std::uint16_t message_number = 0;
    std::string_view payload;  // Points into original buffer (excludes 3B header and 3B CRC).
};

struct Rtcm3ScanResult {
    std::size_t frames_valid = 0;
    std::size_t crc_or_length_failures = 0;
    std::size_t unparsed_bytes = 0;
    std::vector<Rtcm3Frame> frames;
};

/// Computes RTCM-3 CRC-24Q over header + payload bytes.
std::uint32_t crc24q(std::string_view data) noexcept;

/// Scans a binary buffer for RTCM-3 frames (preamble 0xD3, 6 reserved zero bits, 10-bit length, CRC-24Q).
Rtcm3ScanResult scan_rtcm3(std::string_view data);

}  // namespace gnss::atom
