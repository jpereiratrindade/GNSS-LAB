#pragma once

#include <boost/json.hpp>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <openssl/evp.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace gnss {

inline constexpr std::size_t kMaxFileBytes = 128 * 1024 * 1024;

inline std::string read_binary_file(const std::filesystem::path& p) {
    if (!std::filesystem::is_regular_file(p) || std::filesystem::file_size(p) > kMaxFileBytes) {
        throw std::runtime_error("Arquivo inexistente ou grande demais");
    }
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        throw std::runtime_error("Falha de leitura");
    }
    return {std::istreambuf_iterator<char>(f), {}};
}

inline void write_binary_file(const std::filesystem::path& p, std::string_view s) {
    std::ofstream f(p, std::ios::binary);
    f.write(s.data(), static_cast<std::streamsize>(s.size()));
    f.close();
    if (!f) {
        throw std::runtime_error("Falha de escrita");
    }
}

inline std::string sha256_hex(std::string_view s) {
    unsigned char buf[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (!EVP_Digest(s.data(), s.size(), buf, &len, EVP_sha256(), nullptr)) {
        throw std::runtime_error("SHA256");
    }
    std::ostringstream o;
    for (unsigned int i = 0; i < len; ++i) {
        o << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(buf[i]);
    }
    return o.str();
}

inline std::string safe_json_str(std::string s) {
    boost::system::error_code ec;
    boost::json::parse(boost::json::serialize(boost::json::value(s)), ec);
    if (ec) {
        for (char& c : s) {
            if (static_cast<unsigned char>(c) >= 128) {
                c = '?';
            }
        }
    }
    return s;
}

inline std::string csv_quote(std::string_view s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') {
            out += '"';
        }
        out += c;
    }
    out += '"';
    return out;
}

}  // namespace gnss
