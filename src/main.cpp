#include "gnss/audit.hpp"
#include "gnss/common.hpp"
#include "gnss/observations/decoder.hpp"
#include "gnss/os_identity.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/json/src.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <regex>
#include <semaphore>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace J = boost::json;
namespace H = boost::beast::http;
using tcp = boost::asio::ip::tcp;

namespace {

struct ServeOptions {
    fs::path root;
    fs::path web;
    unsigned short port{0};
    bool require_session_token{true};
    std::string session_token;
    std::optional<fs::path> session_file;
    std::string identity_mode{"os-enforced"};
};

std::string_view trim_sv(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) sv.remove_suffix(1);
    return sv;
}

std::optional<std::string> extract_query_param(std::string_view query, std::string_view key) {
    std::size_t pos = 0;
    while (pos < query.size()) {
        const auto amp = query.find('&', pos);
        std::string_view part = (amp == std::string_view::npos)
                                    ? query.substr(pos)
                                    : query.substr(pos, amp - pos);
        const auto eq = part.find('=');
        if (eq != std::string_view::npos && part.substr(0, eq) == key) {
            return std::string(part.substr(eq + 1));
        }
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }
    return std::nullopt;
}

std::optional<std::string> extract_bearer_token(const H::request<H::string_body>& req) {
    const auto auth_it = req.find(H::field::authorization);
    if (auth_it != req.end()) {
        std::string_view val = trim_sv(auth_it->value());
        constexpr std::string_view kPrefix = "Bearer ";
        if (val.size() > kPrefix.size() && val.substr(0, kPrefix.size()) == kPrefix) {
            return std::string(trim_sv(val.substr(kPrefix.size())));
        }
    }
    const auto hdr_it = req.find("X-GNSS-Session-Token");
    if (hdr_it != req.end()) {
        const auto tok = trim_sv(hdr_it->value());
        if (!tok.empty()) return std::string(tok);
    }
    const auto cookie_it = req.find(H::field::cookie);
    if (cookie_it != req.end()) {
        return gnss::identity::extract_cookie(cookie_it->value(), "gnss_lab_session");
    }
    return std::nullopt;
}

bool is_allowed_local_host(std::string_view host_hdr, const std::string& port_str) {
    return host_hdr == ("127.0.0.1:" + port_str) || host_hdr == ("localhost:" + port_str);
}

bool is_allowed_local_origin(std::string_view origin_hdr, const std::string& port_str) {
    return origin_hdr == ("http://127.0.0.1:" + port_str) ||
           origin_hdr == ("http://localhost:" + port_str);
}

J::object session_payload(bool authenticated,
                          bool require_session_token,
                          const std::string& identity_mode,
                          const gnss::identity::OsIdentity& id) {
    J::object out{
        {"ok", authenticated},
        {"authenticated", authenticated},
        {"session_auth_required", require_session_token},
        {"identity_mode", identity_mode},
        {"auth_method", require_session_token ? "os_login_token" : "os_local"},
    };
    if (authenticated) {
        out["actor"] = id.account;
        out["os_identity"] = id.to_json();
    }
    return out;
}

void serve(const ServeOptions& opts) {
    for (const char* name : {"index.html", "style.css", "app.js"}) {
        if (!fs::is_regular_file(opts.web / name)) {
            throw std::runtime_error(std::string("Interface ausente: ") +
                                     (opts.web / name).string());
        }
    }
    fs::create_directories(opts.root);
    const fs::path audit_log_path = opts.root / "audit.jsonl";
    const gnss::identity::OsIdentity os_id = gnss::identity::detect_os_identity();

    const std::string active_token =
        opts.require_session_token
            ? (opts.session_token.empty() ? gnss::identity::generate_session_token()
                                          : opts.session_token)
            : std::string{};

    std::unique_ptr<gnss::identity::SessionFileGuard> session_guard;
    const fs::path session_path =
        opts.session_file.value_or(gnss::identity::default_session_dir() /
                                   ("session-" + std::to_string(opts.port) + ".json"));
    if (opts.require_session_token) {
        session_guard = std::make_unique<gnss::identity::SessionFileGuard>(
            session_path, opts.port, active_token, os_id, "127.0.0.1");
    }

    boost::asio::io_context listener;
    tcp::acceptor ac(listener, {boost::asio::ip::make_address("127.0.0.1"), opts.port});
    const std::string port_str = std::to_string(opts.port);
    const std::string host = "127.0.0.1:" + port_str;
    std::counting_semaphore<8> slots(8);
    std::mutex import_mutex;
    std::mutex decode_mutex;
    std::mutex audit_mutex;
    boost::asio::thread_pool pool(8);

    std::atomic<bool> stop_requested{false};
    boost::asio::io_context sig_ioc;
    boost::asio::signal_set sigs(sig_ioc, SIGINT, SIGTERM);
    sigs.async_wait([&](const boost::system::error_code& ec, int) {
        if (ec) return;
        stop_requested.store(true);
        boost::system::error_code close_ec;
        ac.close(close_ec);
    });
    std::thread sig_thread([&] { sig_ioc.run(); });

    std::cout << "GNSS-LAB http://" << host << "/ (8 HTTP workers, OS=" << os_id.account
              << ", session_auth=" << (opts.require_session_token ? "on" : "off") << ")\n"
              << std::flush;

    while (!stop_requested.load()) {
        slots.acquire();
        if (stop_requested.load()) {
            slots.release();
            break;
        }
        try {
            auto ctx = std::make_shared<boost::asio::io_context>();
            tcp::socket sock(*ctx);
            boost::system::error_code accept_ec;
            ac.accept(sock, accept_ec);
            if (accept_ec) {
                slots.release();
                if (stop_requested.load()) break;
                std::cerr << "Accept: " << accept_ec.message() << '\n';
                continue;
            }
            boost::asio::post(pool, [ctx,
                                     sock = std::move(sock),
                                     &slots,
                                     &import_mutex,
                                     &decode_mutex,
                                     &audit_mutex,
                                     root = opts.root,
                                     web = opts.web,
                                     audit_log_path,
                                     os_id,
                                     active_token,
                                     require_session_token = opts.require_session_token,
                                     identity_mode = opts.identity_mode,
                                     port_str]() mutable {
                struct Release {
                    std::counting_semaphore<8>& s;
                    ~Release() { s.release(); }
                } release{slots};

                try {
                    std::string client_ip = "127.0.0.1";
                    {
                        boost::system::error_code ep_ec;
                        const auto ep = sock.remote_endpoint(ep_ec);
                        if (!ep_ec) client_ip = ep.address().to_string();
                    }

                    boost::beast::tcp_stream s(std::move(sock));
                    boost::beast::flat_buffer buf;
                    H::request_parser<H::string_body> parser;
                    parser.body_limit(gnss::kMaxFileBytes);
                    boost::system::error_code ec;

                    s.expires_after(std::chrono::seconds(5));
                    H::async_read_header(s, buf, parser, [&](boost::system::error_code e, std::size_t) { ec = e; });
                    ctx->run();
                    if (ec) return;

                    if (!parser.is_done()) {
                        ctx->restart();
                        s.expires_after(std::chrono::seconds(60));
                        H::async_read(s, buf, parser, [&](boost::system::error_code e, std::size_t) { ec = e; });
                        ctx->run();
                        if (ec) return;
                    }

                    auto req = parser.release();
                    H::response<H::string_body> res{H::status::ok, req.version()};
                    res.keep_alive(false);
                    res.set(H::field::content_type, "application/json; charset=utf-8");
                    res.set(H::field::cache_control, "no-store");
                    res.set("X-Content-Type-Options", "nosniff");
                    res.set("Content-Security-Policy",
                            "default-src 'self'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'");

                    const std::string full_target = std::string(req.target());
                    const auto qpos = full_target.find('?');
                    const std::string target =
                        (qpos == std::string::npos) ? full_target : full_target.substr(0, qpos);
                    const std::string query =
                        (qpos == std::string::npos) ? std::string{} : full_target.substr(qpos + 1);

                    const auto is_authenticated = [&]() -> bool {
                        if (!require_session_token) return true;
                        const auto tok = extract_bearer_token(req);
                        return tok.has_value() &&
                               gnss::identity::constant_time_equals(*tok, active_token);
                    };

                    try {
                        if (!is_allowed_local_host(req[H::field::host], port_str)) {
                            throw std::runtime_error("Host local obrigatorio");
                        }

                        if (req.method() == H::verb::get &&
                            (target == "/" || target == "/app.js" || target == "/style.css")) {
                            if (target == "/" && require_session_token) {
                                if (const auto qtok = extract_query_param(query, "token");
                                    qtok.has_value() &&
                                    gnss::identity::constant_time_equals(*qtok, active_token)) {
                                    res.result(H::status::found);
                                    res.set(H::field::location, "/");
                                    res.set(H::field::set_cookie,
                                            "gnss_lab_session=" + active_token +
                                                "; Path=/; HttpOnly; SameSite=Lax");
                                    res.body().clear();
                                    goto send_response;
                                }
                            }
                            const auto name = target == "/" ? "index.html" : target.substr(1);
                            res.set(H::field::content_type,
                                    target == "/"          ? "text/html; charset=utf-8"
                                    : target == "/app.js"  ? "application/javascript; charset=utf-8"
                                                           : "text/css; charset=utf-8");
                            res.body() = gnss::read_binary_file(web / name);
                        } else if (req.method() == H::verb::post) {
                            if (!is_allowed_local_origin(req[H::field::origin], port_str)) {
                                throw std::runtime_error("Origem local obrigatoria");
                            }

                            if (target == "/api/session") {
                                if (!require_session_token) {
                                    res.body() = J::serialize(
                                        session_payload(true, false, identity_mode, os_id));
                                } else {
                                    std::string candidate;
                                    if (const auto qtok = extract_query_param(query, "token");
                                        qtok.has_value()) {
                                        candidate = *qtok;
                                    } else if (const auto btok = extract_bearer_token(req);
                                               btok.has_value()) {
                                        candidate = *btok;
                                    } else if (!req.body().empty()) {
                                        boost::system::error_code jec;
                                        auto jv = J::parse(req.body(), jec);
                                        if (!jec && jv.is_object() &&
                                            jv.as_object().contains("token") &&
                                            jv.as_object().at("token").is_string()) {
                                            candidate = std::string(
                                                jv.as_object().at("token").as_string());
                                        }
                                    }
                                    if (!gnss::identity::constant_time_equals(candidate, active_token)) {
                                        res.result(H::status::unauthorized);
                                        res.body() = J::serialize(J::object{
                                            {"error", "Token de sessao local invalido."},
                                            {"code", "SESSION_AUTH_REQUIRED"},
                                        });
                                    } else {
                                        res.set(H::field::set_cookie,
                                                "gnss_lab_session=" + active_token +
                                                    "; Path=/; HttpOnly; SameSite=Lax");
                                        {
                                            std::lock_guard lock(audit_mutex);
                                            gnss::identity::append_audit_event(
                                                audit_log_path,
                                                "session.unlock",
                                                os_id,
                                                client_ip,
                                                identity_mode,
                                                "session");
                                        }
                                        res.body() = J::serialize(
                                            session_payload(true, true, identity_mode, os_id));
                                    }
                                }
                            } else if (target == "/api/session/logout") {
                                res.set(H::field::set_cookie,
                                        "gnss_lab_session=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
                                res.body() = "{\"ok\":true,\"authenticated\":false}";
                            } else if (!is_authenticated()) {
                                res.result(H::status::unauthorized);
                                res.body() = J::serialize(J::object{
                                    {"error", "Sessao local do OS nao autenticada. Abra via gnss-open ou informe o token de sessao."},
                                    {"code", "SESSION_AUTH_REQUIRED"},
                                    {"session_auth_required", true},
                                });
                            } else {
                                std::smatch m;
                                if (target == "/api/import") {
                                    if (req[H::field::content_type] != "application/zip") {
                                        throw std::runtime_error("Importacao local invalida");
                                    }
                                    std::lock_guard lock(import_mutex);
                                    const auto id = gnss::audit_zip(
                                        req.body(),
                                        root,
                                        std::string(req["X-Survey-Date"]),
                                        std::string(req["X-Survey-Role"]),
                                        &os_id);
                                    {
                                        std::lock_guard alock(audit_mutex);
                                        gnss::identity::append_audit_event(
                                            audit_log_path,
                                            "run.import",
                                            os_id,
                                            client_ip,
                                            identity_mode,
                                            id,
                                            J::object{
                                                {"role", std::string(req["X-Survey-Role"])},
                                                {"target_date", std::string(req["X-Survey-Date"])},
                                            });
                                    }
                                    res.body() = gnss::read_binary_file(root / id / "audit.json");
                                } else if (std::regex_match(target, m, std::regex("/api/runs/([0-9]+)/decode"))) {
                                    const std::string id = m[1].str();
                                    const auto run_dir = root / id;
                                    const auto audit_obj =
                                        J::parse(gnss::read_binary_file(run_dir / "audit.json"))
                                            .as_object();
                                    const auto raw_sha = std::string(req["X-Raw-Sha256"]);
                                    if (!std::regex_match(raw_sha, std::regex("[0-9a-f]{64}"))) {
                                        throw std::runtime_error("SHA-256 bruto invalido");
                                    }
                                    gnss::observations::DecodeOptions opts;
                                    opts.run_id = id;
                                    opts.source_sha256 = raw_sha;
                                    opts.source_name = std::string(req["X-Source-Name"]);
                                    if (audit_obj.contains("target_date") &&
                                        audit_obj.at("target_date").is_string()) {
                                        opts.target_date =
                                            std::string(audit_obj.at("target_date").as_string());
                                    }
                                    std::lock_guard lock(decode_mutex);
                                    const auto dec = gnss::observations::decode_raw_to_derived(
                                        run_dir, run_dir / "raw" / raw_sha, opts);
                                    {
                                        std::lock_guard alock(audit_mutex);
                                        gnss::identity::append_audit_event(
                                            audit_log_path,
                                            "run.decode",
                                            os_id,
                                            client_ip,
                                            identity_mode,
                                            id,
                                            J::object{
                                                {"exec_id", dec.exec_id},
                                                {"source_sha256", raw_sha},
                                                {"source_name", opts.source_name},
                                            });
                                    }
                                    res.body() = gnss::read_binary_file(dec.decode_json_path);
                                } else if (std::regex_match(target, m, std::regex("/api/runs/([0-9]+)/archive"))) {
                                    const std::string id = m[1].str();
                                    std::lock_guard lock(import_mutex);
                                    gnss::archive_run(
                                        root / id,
                                        "Arquivado pelo operador via interface local",
                                        &os_id);
                                    {
                                        std::lock_guard alock(audit_mutex);
                                        gnss::identity::append_audit_event(
                                            audit_log_path,
                                            "run.archive",
                                            os_id,
                                            client_ip,
                                            identity_mode,
                                            id);
                                    }
                                    res.body() = gnss::read_binary_file(root / id / "meta.json");
                                } else {
                                    res.result(H::status::not_found);
                                    res.body() = "{\"error\":\"Rota inexistente\"}";
                                }
                            }
                        } else if (req.method() == H::verb::get) {
                            if (!is_authenticated()) {
                                res.result(H::status::unauthorized);
                                res.body() = J::serialize(J::object{
                                    {"error", "Sessao local do OS nao autenticada. Abra via gnss-open ou informe o token de sessao."},
                                    {"code", "SESSION_AUTH_REQUIRED"},
                                    {"session_auth_required", true},
                                });
                            } else {
                                std::smatch m;
                                if (target == "/api/session") {
                                    res.body() = J::serialize(session_payload(
                                        true, require_session_token, identity_mode, os_id));
                                } else if (target == "/api/info") {
                                    auto info = session_payload(
                                        true, require_session_token, identity_mode, os_id);
                                    info["service"] = "gnss-lab";
                                    info["audit_log_path"] = audit_log_path.string();
                                    res.body() = J::serialize(info);
                                } else if (target == "/api/audit") {
                                    std::lock_guard alock(audit_mutex);
                                    const auto events =
                                        gnss::identity::read_audit_events(audit_log_path, 50);
                                    J::array arr;
                                    for (const auto& ev : events) arr.push_back(ev);
                                    res.body() = J::serialize(J::object{
                                        {"events", std::move(arr)},
                                        {"actor", os_id.account},
                                    });
                                } else if (target == "/api/runs") {
                                    J::array list;
                                    fs::create_directories(root);
                                    std::vector<std::string> ids;
                                    for (const auto& p : fs::directory_iterator(root)) {
                                        if (p.is_directory() &&
                                            std::regex_match(p.path().filename().string(),
                                                             std::regex("[0-9]+")) &&
                                            fs::is_regular_file(p.path() / "audit.json")) {
                                            ids.push_back(p.path().filename().string());
                                        }
                                    }
                                    std::sort(ids.rbegin(), ids.rend());
                                    for (const auto& id : ids) {
                                        const auto a =
                                            J::parse(gnss::read_binary_file(root / id / "audit.json"))
                                                .as_object();
                                        bool archived = false;
                                        if (fs::is_regular_file(root / id / "meta.json")) {
                                            const auto meta =
                                                J::parse(gnss::read_binary_file(root / id / "meta.json"))
                                                    .as_object();
                                            archived = meta.contains("archived") &&
                                                       meta.at("archived").is_bool() &&
                                                       meta.at("archived").as_bool();
                                        }
                                        J::object item{
                                            {"id", id},
                                            {"role", a.at("role")},
                                            {"target_date", a.at("target_date")},
                                            {"file_count", a.at("file_count")},
                                            {"archived", archived},
                                        };
                                        if (a.contains("inventory_status")) {
                                            item["inventory_status"] = a.at("inventory_status");
                                        }
                                        if (a.contains("imported_by")) {
                                            item["imported_by"] = a.at("imported_by");
                                        }
                                        list.push_back(std::move(item));
                                    }
                                    res.body() = J::serialize(list);
                                } else if (std::regex_match(
                                               target,
                                               m,
                                               std::regex("/api/runs/([0-9]+)/(audit.json|points.csv|points.geojson)"))) {
                                    const auto name = m[2].str();
                                    res.body() = gnss::read_binary_file(root / m[1].str() / name);
                                    if (name == "points.csv") {
                                        res.set(H::field::content_type, "text/csv; charset=utf-8");
                                    }
                                    if (name != "audit.json") {
                                        res.set(H::field::content_disposition,
                                                "attachment; filename=" + name);
                                    }
                                } else if (std::regex_match(target, m, std::regex("/api/runs/([0-9]+)/decodes"))) {
                                    const auto dec_root = root / m[1].str() / "decoded";
                                    J::array list;
                                    if (fs::is_directory(dec_root)) {
                                        std::vector<std::string> execs;
                                        for (const auto& p : fs::directory_iterator(dec_root)) {
                                            if (p.is_directory() &&
                                                std::regex_match(p.path().filename().string(),
                                                                 std::regex("dec-[0-9]+")) &&
                                                fs::is_regular_file(p.path() / "decode.json")) {
                                                execs.push_back(p.path().filename().string());
                                            }
                                        }
                                        std::sort(execs.rbegin(), execs.rend());
                                        for (const auto& ex : execs) {
                                            const auto d =
                                                J::parse(gnss::read_binary_file(dec_root / ex / "decode.json"))
                                                    .as_object();
                                            list.push_back(J::object{
                                                {"exec_id", ex},
                                                {"source_name", d.at("source_name")},
                                                {"source_sha256", d.at("source_sha256")},
                                                {"frames_valid", d.at("frames_valid")},
                                                {"obs_frames_mes", d.at("obs_frames_mes")},
                                                {"nav_frames", d.at("nav_frames")},
                                                {"attr_frames", d.at("attr_frames")},
                                                {"ready_for_ppk", d.at("ready_for_ppk")},
                                            });
                                        }
                                    }
                                    res.body() = J::serialize(list);
                                } else if (std::regex_match(
                                               target,
                                               m,
                                               std::regex("/api/runs/([0-9]+)/decoded/(dec-[0-9]+)/(decode.json|epochs.csv|observations.csv|events.json|navigation.jsonl|navigation.rnx)"))) {
                                    const auto name = m[3].str();
                                    res.body() = gnss::read_binary_file(
                                        root / m[1].str() / "decoded" / m[2].str() / name);
                                    if (name.ends_with(".csv")) {
                                        res.set(H::field::content_type, "text/csv; charset=utf-8");
                                    } else if (name == "navigation.jsonl") {
                                        res.set(H::field::content_type,
                                                "application/x-ndjson; charset=utf-8");
                                    } else if (name == "navigation.rnx") {
                                        res.set(H::field::content_type, "text/plain; charset=utf-8");
                                    }
                                    if (name != "decode.json" && name != "events.json") {
                                        res.set(H::field::content_disposition,
                                                "attachment; filename=" + name);
                                    }
                                } else {
                                    res.result(H::status::not_found);
                                    res.body() = "{\"error\":\"Rota inexistente\"}";
                                }
                            }
                        } else {
                            res.result(H::status::method_not_allowed);
                            res.body() = "{}";
                        }
                    } catch (const std::exception& e) {
                        res.result(H::status::bad_request);
                        res.set(H::field::content_type, "application/json; charset=utf-8");
                        res.body() = J::serialize(J::object{{"error", gnss::safe_json_str(e.what())}});
                    }

                send_response:
                    res.prepare_payload();
                    ctx->restart();
                    s.expires_after(std::chrono::seconds(30));
                    H::async_write(s, res, [&](boost::system::error_code e, std::size_t) { ec = e; });
                    ctx->run();
                    s.socket().shutdown(tcp::socket::shutdown_both, ec);
                } catch (const std::exception& e) {
                    std::cerr << "HTTP: " << e.what() << '\n';
                }
            });
        } catch (const std::exception& e) {
            slots.release();
            if (!stop_requested.load()) {
                std::cerr << "Accept: " << e.what() << '\n';
            }
        }
    }

    sig_ioc.stop();
    if (sig_thread.joinable()) sig_thread.join();
    pool.join();
    if (session_guard) session_guard->remove();
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 6 && std::string(argv[1]) == "audit") {
            const auto os_id = gnss::identity::detect_os_identity();
            const auto id = gnss::audit_zip(
                gnss::read_binary_file(argv[2]), argv[3], argv[4], argv[5], &os_id);
            std::cout << (fs::path(argv[3]) / id / "audit.json").string() << '\n';
            return 0;
        }
        if (argc >= 4 && argc <= 6 && std::string(argv[1]) == "decode") {
            const fs::path run_dir = argv[2];
            const std::string raw_sha = argv[3];
            gnss::observations::DecodeOptions opts;
            opts.run_id = run_dir.filename().string();
            opts.source_sha256 = raw_sha;
            if (argc >= 5) opts.source_name = argv[4];
            if (argc >= 6) opts.target_date = argv[5];
            const auto res = gnss::observations::decode_raw_to_derived(
                run_dir, run_dir / "raw" / raw_sha, opts);
            std::cout << res.decode_json_path.string() << '\n';
            return 0;
        }
        if (argc >= 5 && std::string(argv[1]) == "serve") {
            const int p = std::stoi(argv[4]);
            if (p < 1024 || p > 65535) {
                throw std::runtime_error("Porta invalida");
            }
            ServeOptions opts;
            opts.root = argv[2];
            opts.web = argv[3];
            opts.port = static_cast<unsigned short>(p);
            for (int i = 5; i < argc; ++i) {
                const std::string arg = argv[i];
                if (arg == "--no-session-token") {
                    opts.require_session_token = false;
                    opts.identity_mode = "os-local";
                } else if (arg == "--session-token" && i + 1 < argc) {
                    opts.session_token = argv[++i];
                    opts.require_session_token = true;
                } else if (arg == "--session-file" && i + 1 < argc) {
                    opts.session_file = fs::path(argv[++i]);
                } else if (arg == "--identity-mode" && i + 1 < argc) {
                    opts.identity_mode = argv[++i];
                } else {
                    throw std::runtime_error("Opcao invalida em serve: " + arg);
                }
            }
            serve(opts);
            return 0;
        }
        std::cerr << "Uso:\n"
                  << "  gnss-lab audit ARQUIVO.zip DIRETORIO AAAA-MM-DD base|rover\n"
                  << "  gnss-lab decode RUN_DIR RAW_SHA256 [SOURCE_NAME] [TARGET_DATE]\n"
                  << "  gnss-lab serve DIRETORIO WEB PORTA [--no-session-token] [--session-token TOK] [--session-file PATH]\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
