#include "gnss/audit.hpp"
#include "gnss/common.hpp"
#include "gnss/observations/decoder.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/json/src.hpp>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <regex>
#include <semaphore>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace J = boost::json;
namespace H = boost::beast::http;
using tcp = boost::asio::ip::tcp;

namespace {

void serve(const fs::path& root, const fs::path& web, unsigned short port) {
    for (const char* name : {"index.html", "style.css", "app.js"}) {
        if (!fs::is_regular_file(web / name)) {
            throw std::runtime_error(std::string("Interface ausente: ") + (web / name).string());
        }
    }
    fs::create_directories(root);
    boost::asio::io_context listener;
    tcp::acceptor ac(listener, {boost::asio::ip::make_address("127.0.0.1"), port});
    const std::string host = "127.0.0.1:" + std::to_string(port);
    std::counting_semaphore<8> slots(8);
    std::mutex import_mutex;
    std::mutex decode_mutex;
    boost::asio::thread_pool pool(8);
    std::cout << "GNSS-LAB http://" << host << "/ (8 HTTP workers)\n" << std::flush;

    for (;;) {
        slots.acquire();
        try {
            auto ctx = std::make_shared<boost::asio::io_context>();
            tcp::socket sock(*ctx);
            ac.accept(sock);
            boost::asio::post(pool, [ctx, sock = std::move(sock), &slots, &import_mutex, &decode_mutex, root, web, host]() mutable {
                struct Release {
                    std::counting_semaphore<8>& s;
                    ~Release() { s.release(); }
                } release{slots};

                try {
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
                    res.set("Content-Security-Policy", "default-src 'self'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'");
                    const auto target = std::string(req.target());

                    try {
                        if (req[H::field::host] != host) {
                            throw std::runtime_error("Host local obrigatorio");
                        }

                        if (req.method() == H::verb::post) {
                            if (req[H::field::origin] != "http://" + host) {
                                throw std::runtime_error("Origem local obrigatoria");
                            }
                            std::smatch m;
                            if (target == "/api/import") {
                                if (req[H::field::content_type] != "application/zip") {
                                    throw std::runtime_error("Importacao local invalida");
                                }
                                std::lock_guard lock(import_mutex);
                                const auto id = gnss::audit_zip(
                                    req.body(), root,
                                    std::string(req["X-Survey-Date"]),
                                    std::string(req["X-Survey-Role"]));
                                res.body() = gnss::read_binary_file(root / id / "audit.json");
                            } else if (std::regex_match(target, m, std::regex("/api/runs/([0-9]+)/decode"))) {
                                const std::string id = m[1].str();
                                const auto run_dir = root / id;
                                const auto audit_obj = J::parse(gnss::read_binary_file(run_dir / "audit.json")).as_object();
                                const auto raw_sha = std::string(req["X-Raw-Sha256"]);
                                if (!std::regex_match(raw_sha, std::regex("[0-9a-f]{64}"))) {
                                    throw std::runtime_error("SHA-256 bruto invalido");
                                }
                                gnss::observations::DecodeOptions opts;
                                opts.run_id = id;
                                opts.source_sha256 = raw_sha;
                                opts.source_name = std::string(req["X-Source-Name"]);
                                if (audit_obj.contains("target_date") && audit_obj.at("target_date").is_string()) {
                                    opts.target_date = std::string(audit_obj.at("target_date").as_string());
                                }
                                std::lock_guard lock(decode_mutex);
                                const auto dec = gnss::observations::decode_raw_to_derived(
                                    run_dir, run_dir / "raw" / raw_sha, opts);
                                res.body() = gnss::read_binary_file(dec.decode_json_path);
                            } else if (std::regex_match(target, m, std::regex("/api/runs/([0-9]+)/archive"))) {
                                const std::string id = m[1].str();
                                std::lock_guard lock(import_mutex);
                                gnss::archive_run(root / id, "Arquivado pelo operador via interface local");
                                res.body() = gnss::read_binary_file(root / id / "meta.json");
                            } else {
                                res.result(H::status::not_found);
                                res.body() = "{\"error\":\"Rota inexistente\"}";
                            }
                        } else if (req.method() == H::verb::get) {
                            std::smatch m;
                            if (target == "/" || target == "/app.js" || target == "/style.css") {
                                const auto name = target == "/" ? "index.html" : target.substr(1);
                                res.set(H::field::content_type,
                                        target == "/" ? "text/html; charset=utf-8"
                                        : target == "/app.js" ? "application/javascript; charset=utf-8"
                                                              : "text/css; charset=utf-8");
                                res.body() = gnss::read_binary_file(web / name);
                            } else if (target == "/api/runs") {
                                J::array list;
                                fs::create_directories(root);
                                std::vector<std::string> ids;
                                for (const auto& p : fs::directory_iterator(root)) {
                                    if (p.is_directory() &&
                                        std::regex_match(p.path().filename().string(), std::regex("[0-9]+")) &&
                                        fs::is_regular_file(p.path() / "audit.json")) {
                                        ids.push_back(p.path().filename().string());
                                    }
                                }
                                std::sort(ids.rbegin(), ids.rend());
                                for (const auto& id : ids) {
                                    const auto a = J::parse(gnss::read_binary_file(root / id / "audit.json")).as_object();
                                    bool archived = false;
                                    if (fs::is_regular_file(root / id / "meta.json")) {
                                        const auto meta = J::parse(gnss::read_binary_file(root / id / "meta.json")).as_object();
                                        archived = meta.contains("archived") && meta.at("archived").is_bool() &&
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
                                    list.push_back(std::move(item));
                                }
                                res.body() = J::serialize(list);
                            } else if (std::regex_match(target, m, std::regex("/api/runs/([0-9]+)/(audit.json|points.csv|points.geojson)"))) {
                                const auto name = m[2].str();
                                res.body() = gnss::read_binary_file(root / m[1].str() / name);
                                if (name == "points.csv") {
                                    res.set(H::field::content_type, "text/csv; charset=utf-8");
                                }
                                if (name != "audit.json") {
                                    res.set(H::field::content_disposition, "attachment; filename=" + name);
                                }
                            } else if (std::regex_match(target, m, std::regex("/api/runs/([0-9]+)/decodes"))) {
                                const auto dec_root = root / m[1].str() / "decoded";
                                J::array list;
                                if (fs::is_directory(dec_root)) {
                                    std::vector<std::string> execs;
                                    for (const auto& p : fs::directory_iterator(dec_root)) {
                                        if (p.is_directory() &&
                                            std::regex_match(p.path().filename().string(), std::regex("dec-[0-9]+")) &&
                                            fs::is_regular_file(p.path() / "decode.json")) {
                                            execs.push_back(p.path().filename().string());
                                        }
                                    }
                                    std::sort(execs.rbegin(), execs.rend());
                                    for (const auto& ex : execs) {
                                        const auto d = J::parse(gnss::read_binary_file(dec_root / ex / "decode.json")).as_object();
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
                            } else if (std::regex_match(target, m, std::regex("/api/runs/([0-9]+)/decoded/(dec-[0-9]+)/(decode.json|epochs.csv|observations.csv|events.json|navigation.jsonl|navigation.rnx)"))) {
                                const auto name = m[3].str();
                                res.body() = gnss::read_binary_file(root / m[1].str() / "decoded" / m[2].str() / name);
                                if (name.ends_with(".csv")) {
                                    res.set(H::field::content_type, "text/csv; charset=utf-8");
                                } else if (name == "navigation.jsonl") {
                                    res.set(H::field::content_type, "application/x-ndjson; charset=utf-8");
                                } else if (name == "navigation.rnx") {
                                    res.set(H::field::content_type, "text/plain; charset=utf-8");
                                }
                                if (name != "decode.json" && name != "events.json") {
                                    res.set(H::field::content_disposition, "attachment; filename=" + name);
                                }
                            } else {
                                res.result(H::status::not_found);
                                res.body() = "{\"error\":\"Rota inexistente\"}";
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
            std::cerr << "Accept: " << e.what() << '\n';
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 6 && std::string(argv[1]) == "audit") {
            const auto id = gnss::audit_zip(
                gnss::read_binary_file(argv[2]), argv[3], argv[4], argv[5]);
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
        if (argc == 5 && std::string(argv[1]) == "serve") {
            const int p = std::stoi(argv[4]);
            if (p < 1024 || p > 65535) {
                throw std::runtime_error("Porta invalida");
            }
            serve(argv[2], argv[3], static_cast<unsigned short>(p));
            return 0;
        }
        std::cerr << "Uso:\n"
                  << "  gnss-lab audit ARQUIVO.zip DIRETORIO AAAA-MM-DD base|rover\n"
                  << "  gnss-lab decode RUN_DIR RAW_SHA256 [SOURCE_NAME] [TARGET_DATE]\n"
                  << "  gnss-lab serve DIRETORIO WEB PORTA\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
