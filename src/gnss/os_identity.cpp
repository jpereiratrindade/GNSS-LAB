#include "gnss/os_identity.hpp"

#include <boost/json.hpp>
#include <openssl/crypto.h>
#include <openssl/rand.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <pwd.h>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace gnss::identity {
namespace {

std::string sanitize_token_field(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (unsigned char ch : value) {
        if (ch < 0x20 || ch == 0x7f) {
            out.push_back(' ');
        } else {
            out.push_back(static_cast<char>(ch));
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string iso_utc_now() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_utc{};
    gmtime_r(&t, &tm_utc);
    char buf[32];
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm_utc) == 0) {
        return {};
    }
    return std::string(buf);
}

void ensure_private_dir(const std::filesystem::path& dir, uid_t expected_uid) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        throw std::runtime_error("Falha ao criar diretorio de sessao: " + ec.message());
    }
    struct stat st{};
    if (::lstat(dir.c_str(), &st) != 0) {
        throw std::runtime_error("Falha ao inspecionar diretorio de sessao");
    }
    if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode)) {
        throw std::runtime_error("Diretorio de sessao invalido (nao pode ser symlink)");
    }
    if (st.st_uid != expected_uid) {
        throw std::runtime_error("Diretorio de sessao pertence a outro UID");
    }
    if ((st.st_mode & 0777) != 0700) {
        if (::chmod(dir.c_str(), 0700) != 0) {
            throw std::runtime_error("Falha ao aplicar permissao 0700 no diretorio de sessao");
        }
    }
}

void write_private_file_0600(const std::filesystem::path& path,
                             std::string_view content,
                             uid_t expected_uid) {
    ensure_private_dir(path.parent_path(), expected_uid);
    const std::filesystem::path tmp = path.string() + ".tmp." + std::to_string(::getpid());
    ::unlink(tmp.c_str());
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        throw std::runtime_error("Falha ao criar arquivo de sessao 0600: " +
                                 std::string(std::strerror(errno)));
    }
    std::size_t off = 0;
    while (off < content.size()) {
        const ssize_t n = ::write(fd, content.data() + off, content.size() - off);
        if (n <= 0) {
            const int err = errno;
            ::close(fd);
            ::unlink(tmp.c_str());
            throw std::runtime_error("Falha ao gravar arquivo de sessao: " +
                                     std::string(std::strerror(err)));
        }
        off += static_cast<std::size_t>(n);
    }
    (void)::fchmod(fd, 0600);
    ::close(fd);
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        const int err = errno;
        ::unlink(tmp.c_str());
        throw std::runtime_error("Falha ao publicar arquivo de sessao: " +
                                 std::string(std::strerror(err)));
    }
}

}  // namespace

boost::json::object OsIdentity::to_json() const {
    return {
        {"username", username},
        {"display_name", display_name},
        {"uid", uid},
        {"gid", gid},
        {"hostname", hostname},
        {"account", account},
        {"identity_source", identity_source},
    };
}

OsIdentity detect_os_identity() {
    OsIdentity id;
    const uid_t euid = ::geteuid();
    id.uid = std::to_string(euid);
    id.gid = std::to_string(::getegid());

    long bufsize = ::sysconf(_SC_GETPW_R_SIZE_MAX);
    if (bufsize <= 0) bufsize = 4096;
    std::vector<char> buf(static_cast<std::size_t>(bufsize));
    struct passwd pwd{};
    struct passwd* result = nullptr;
    while (::getpwuid_r(euid, &pwd, buf.data(), buf.size(), &result) == ERANGE) {
        buf.resize(buf.size() * 2);
    }

    if (result != nullptr && result->pw_name != nullptr) {
        id.username = sanitize_token_field(result->pw_name);
        if (result->pw_gecos != nullptr && result->pw_gecos[0] != '\0') {
            std::string gecos(result->pw_gecos);
            const auto comma = gecos.find(',');
            if (comma != std::string::npos) gecos.resize(comma);
            id.display_name = sanitize_token_field(gecos);
        }
        id.gid = std::to_string(result->pw_gid);
        id.identity_source = "os_passwd_euid";
    } else {
        id.username = "uid-" + id.uid;
        id.identity_source = "os_uid_fallback";
    }
    if (id.display_name.empty()) {
        id.display_name = id.username;
    }

    char hostbuf[256]{};
    if (::gethostname(hostbuf, sizeof(hostbuf) - 1) == 0 && hostbuf[0] != '\0') {
        id.hostname = sanitize_token_field(hostbuf);
    } else {
        id.hostname = "localhost";
    }
    id.account = id.username + "@" + id.hostname;
    return id;
}

std::string generate_session_token(std::size_t bytes) {
    std::vector<unsigned char> raw(bytes);
    if (RAND_bytes(raw.data(), static_cast<int>(raw.size())) != 1) {
        throw std::runtime_error("Falha ao gerar entropia CSPRNG para token de sessao");
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(bytes * 2);
    for (unsigned char b : raw) {
        hex.push_back(kHex[(b >> 4) & 0x0f]);
        hex.push_back(kHex[b & 0x0f]);
    }
    return hex;
}

bool constant_time_equals(std::string_view a, std::string_view b) {
    if (a.size() != b.size() || a.empty()) return false;
    return CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

std::filesystem::path default_session_dir() {
    if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg != nullptr && xdg[0] != '\0') {
        std::filesystem::path candidate = std::filesystem::path(xdg) / "gnss-lab";
        struct stat st{};
        if (::lstat(xdg, &st) == 0 && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode) &&
            st.st_uid == ::geteuid()) {
            return candidate;
        }
    }
    return std::filesystem::path("/tmp") / ("gnss-lab-" + std::to_string(::geteuid()));
}

std::optional<std::string> extract_cookie(std::string_view cookie_header,
                                          std::string_view name) {
    std::size_t pos = 0;
    while (pos < cookie_header.size()) {
        const auto semi = cookie_header.find(';', pos);
        std::string_view pair = (semi == std::string_view::npos)
                                    ? cookie_header.substr(pos)
                                    : cookie_header.substr(pos, semi - pos);
        while (!pair.empty() && (pair.front() == ' ' || pair.front() == '\t')) {
            pair.remove_prefix(1);
        }
        const auto eq = pair.find('=');
        if (eq != std::string_view::npos) {
            std::string_view k = pair.substr(0, eq);
            while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.remove_suffix(1);
            if (k == name) {
                std::string_view v = pair.substr(eq + 1);
                while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.remove_suffix(1);
                return std::string(v);
            }
        }
        if (semi == std::string_view::npos) break;
        pos = semi + 1;
    }
    return std::nullopt;
}

SessionFileGuard::SessionFileGuard(std::filesystem::path path,
                                   std::uint16_t port,
                                   std::string token,
                                   const OsIdentity& identity,
                                   std::string host)
    : path_(std::move(path)) {
    const std::string base = "http://" + host + ":" + std::to_string(port);
    boost::json::object payload{
        {"service", "gnss-lab"},
        {"pid", static_cast<std::int64_t>(::getpid())},
        {"port", static_cast<std::int64_t>(port)},
        {"url", base + "/"},
        {"launch_url", base + "/?token=" + token},
        {"token", token},
        {"created_at", iso_utc_now()},
        {"os_identity", identity.to_json()},
    };
    write_private_file_0600(path_, boost::json::serialize(payload) + "\n", ::geteuid());
}

SessionFileGuard::~SessionFileGuard() { remove(); }

SessionFileGuard::SessionFileGuard(SessionFileGuard&& other) noexcept
    : path_(std::move(other.path_)) {
    other.path_.clear();
}

SessionFileGuard& SessionFileGuard::operator=(SessionFileGuard&& other) noexcept {
    if (this != &other) {
        remove();
        path_ = std::move(other.path_);
        other.path_.clear();
    }
    return *this;
}

void SessionFileGuard::remove() noexcept {
    if (!path_.empty()) {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
        path_.clear();
    }
}

void append_audit_event(const std::filesystem::path& audit_log_path,
                        std::string_view action,
                        const OsIdentity& actor,
                        std::string_view client_ip,
                        std::string_view identity_mode,
                        std::string_view target,
                        boost::json::object details) {
    if (audit_log_path.empty()) return;
    std::error_code ec;
    if (audit_log_path.has_parent_path()) {
        std::filesystem::create_directories(audit_log_path.parent_path(), ec);
    }
    boost::json::object ev{
        {"timestamp_utc", iso_utc_now()},
        {"action", std::string(action)},
        {"actor", actor.account},
        {"os_username", actor.username},
        {"os_uid", actor.uid},
        {"os_host", actor.hostname},
        {"identity_source", actor.identity_source},
        {"identity_mode", std::string(identity_mode)},
        {"client_ip", std::string(client_ip)},
    };
    if (!target.empty()) {
        ev["target"] = std::string(target);
    }
    if (!details.empty()) {
        ev["details"] = std::move(details);
    }
    std::ofstream out(audit_log_path, std::ios::app);
    if (out.is_open()) {
        out << boost::json::serialize(ev) << "\n";
    }
}

std::vector<boost::json::object> read_audit_events(const std::filesystem::path& audit_log_path,
                                                   std::size_t limit) {
    std::vector<boost::json::object> all;
    std::ifstream in(audit_log_path);
    if (!in.is_open()) return all;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::error_code ec;
        auto jv = boost::json::parse(line, ec);
        if (!ec && jv.is_object()) {
            all.push_back(jv.as_object());
        }
    }
    if (all.size() > limit) {
        all.erase(all.begin(), all.end() - static_cast<std::ptrdiff_t>(limit));
    }
    std::reverse(all.begin(), all.end());
    return all;
}

}  // namespace gnss::identity
