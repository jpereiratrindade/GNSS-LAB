#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace gnss::atom {

/// Safe bounds-checked big-endian bit reader for RTCM-3 / ATOM payloads.
class BitReader {
public:
    explicit BitReader(std::string_view data) noexcept : data_(data) {}

    [[nodiscard]] std::size_t bit_size() const noexcept {
        return data_.size() * 8;
    }

    [[nodiscard]] bool has_bits(std::size_t bit_offset, std::size_t width) const noexcept {
        return bit_offset <= bit_size() && width <= (bit_size() - bit_offset);
    }

    [[nodiscard]] std::optional<std::uint64_t> read_u64(std::size_t bit_offset,
                                                        std::size_t width) const noexcept {
        if (width > 64 || !has_bits(bit_offset, width)) {
            return std::nullopt;
        }
        std::uint64_t val = 0;
        for (std::size_t i = 0; i < width; ++i) {
            const std::size_t pos = bit_offset + i;
            const auto byte = static_cast<unsigned char>(data_[pos / 8]);
            const auto bit = (byte >> (7 - (pos % 8))) & 1U;
            val = (val << 1) | bit;
        }
        return val;
    }

    [[nodiscard]] std::optional<std::int64_t> read_i64(std::size_t bit_offset,
                                                       std::size_t width) const noexcept {
        if (width == 0 || width > 64) {
            return std::nullopt;
        }
        const auto u = read_u64(bit_offset, width);
        if (!u) {
            return std::nullopt;
        }
        const std::uint64_t sign_bit = 1ULL << (width - 1);
        if ((*u & sign_bit) != 0) {
            const std::uint64_t mask = (~0ULL) << width;
            return static_cast<std::int64_t>(*u | mask);
        }
        return static_cast<std::int64_t>(*u);
    }

    /// Reads RTCM-3 sign-magnitude signed integer (1 sign bit + (width - 1) magnitude bits).
    [[nodiscard]] std::optional<std::int64_t> read_sign_mag(std::size_t bit_offset,
                                                            std::size_t width) const noexcept {
        if (width < 2 || width > 64) {
            return std::nullopt;
        }
        const auto u = read_u64(bit_offset, width);
        if (!u) {
            return std::nullopt;
        }
        const bool neg = ((*u >> (width - 1)) & 1ULL) != 0;
        const std::uint64_t mag = *u & ((1ULL << (width - 1)) - 1ULL);
        return neg ? -static_cast<std::int64_t>(mag) : static_cast<std::int64_t>(mag);
    }

private:
    std::string_view data_;
};

inline std::string to_hex(std::string_view bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) {
        out.push_back(kHex[(c >> 4) & 0x0F]);
        out.push_back(kHex[c & 0x0F]);
    }
    return out;
}

inline std::string sanitize_ascii(std::string_view bytes) {
    std::string out;
    out.reserve(bytes.size());
    for (unsigned char c : bytes) {
        if (c >= 32 && c < 127) {
            out.push_back(static_cast<char>(c));
        } else if (c != 0) {
            out.push_back('?');
        }
    }
    return out;
}

}  // namespace gnss::atom
