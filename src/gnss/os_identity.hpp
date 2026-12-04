#pragma once

#include <boost/json/object.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gnss::identity {

struct OsIdentity {
    std::string username;
    std::string display_name;
    std::string uid;
    std::string gid;
    std::string hostname;
    std::string account;
    std::string identity_source{"os_passwd_euid"};

    [[nodiscard]] boost::json::object to_json() const;
};

[[nodiscard]] OsIdentity detect_os_identity();
[[nodiscard]] std::string generate_session_token(std::size_t bytes = 32);
[[nodiscard]] bool constant_time_equals(std::string_view a, std::string_view b);
[[nodiscard]] std::filesystem::path default_session_dir();
[[nodiscard]] std::optional<std::string> extract_cookie(std::string_view cookie_header,
                                                        std::string_view name);

class SessionFileGuard {
public:
    SessionFileGuard() = default;
    SessionFileGuard(std::filesystem::path path,
                     std::uint16_t port,
                     std::string token,
                     const OsIdentity& identity,
                     std::string host = "127.0.0.1");
    ~SessionFileGuard();

    SessionFileGuard(const SessionFileGuard&) = delete;
    SessionFileGuard& operator=(const SessionFileGuard&) = delete;
    SessionFileGuard(SessionFileGuard&& other) noexcept;
    SessionFileGuard& operator=(SessionFileGuard&& other) noexcept;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
    void remove() noexcept;

private:
    std::filesystem::path path_;
};

void append_audit_event(const std::filesystem::path& audit_log_path,
                        std::string_view action,
                        const OsIdentity& actor,
                        std::string_view client_ip,
                        std::string_view identity_mode,
                        std::string_view target = {},
                        boost::json::object details = {});

[[nodiscard]] std::vector<boost::json::object> read_audit_events(
    const std::filesystem::path& audit_log_path,
    std::size_t limit = 50);

}  // namespace gnss::identity
