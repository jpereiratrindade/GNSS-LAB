#include "gnss/audit.hpp"
#include "gnss/atom/atom.hpp"
#include "gnss/common.hpp"
#include "gnss/time/gps_time.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <boost/json.hpp>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace gnss {
namespace fs = std::filesystem;
namespace J = boost::json;

namespace {

std::vector<std::string> parse_csv_line(std::string_view line) {
    std::vector<std::string> result;
    std::string token;
    bool in_quotes = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (c == '"') {
            if (in_quotes && i + 1 < line.size() && line[i + 1] == '"') {
                token += '"';
                ++i;
            } else {
                in_quotes = !in_quotes;
            }
        } else if (c == ',' && !in_quotes) {
            result.push_back(token);
            token.clear();
        } else {
            token += c;
        }
    }
    if (in_quotes) {
        throw std::runtime_error("CSV com aspas incompletas");
    }
    result.push_back(token);
    return result;
}

std::optional<double> parse_finite_double(const std::string& s) {
    try {
        std::size_t n = 0;
        double d = std::stod(s, &n);
        if (n == s.size() && std::isfinite(d)) {
            return d;
        }
    } catch (...) {
    }
    return std::nullopt;
}

void parse_points_csv(std::string_view body,
                      const std::string& src,
                      const std::string& hash,
                      J::array& pts,
                      J::array& issues) {
    if (body.starts_with("\xEF\xBB\xBF")) {
        body.remove_prefix(3);
    }
    std::istringstream in{std::string(body)};
    std::string line, wkt;
    std::vector<std::string> header;
    int line_no = 0;
    while (std::getline(in, line)) {
        ++line_no;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.starts_with("Id,Description,X,Y,Z,")) {
            header = parse_csv_line(line);
            break;
        }
        wkt += line + '\n';
    }
    if (header.empty()) {
        issues.push_back(J::value("Cabecalho CSV ausente"));
        return;
    }

    const bool is_wgs84 = wkt.find("COMPD_CS[\"WGS 84\",GEOGCS[") != std::string::npos &&
                          wkt.find("AXIS[\"Long\",East]") != std::string::npos &&
                          wkt.find("AXIS[\"Lat\",North]") != std::string::npos &&
                          wkt.find("VERT_DATUM[\"Ellipsoid\"") != std::string::npos;
    const bool is_sirgas2000 = wkt.find("COMPD_CS[\"BRAZIL/SIRGAS 2000\",GEOGCS[") != std::string::npos &&
                               wkt.find("DATUM[\"SIRGAS 2000") != std::string::npos &&
                               wkt.find("UNIT[\"Degrees\"") != std::string::npos &&
                               wkt.find("AXIS[\"X\",East]") != std::string::npos &&
                               wkt.find("AXIS[\"Y\",North]") != std::string::npos &&
                               wkt.find("VERT_DATUM[\"Ellipsoid\"") != std::string::npos;
    const bool geo = is_wgs84 || is_sirgas2000;
    const std::optional<std::string> native_crs =
        is_wgs84 ? std::optional<std::string>("EPSG:4326")
                 : (is_sirgas2000 ? std::optional<std::string>("EPSG:4674") : std::nullopt);
    const std::string crs_name = is_wgs84 ? "WGS 84" : (is_sirgas2000 ? "SIRGAS 2000" : "nao_confirmado");

    while (std::getline(in, line)) {
        ++line_no;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        try {
            auto row = parse_csv_line(line);
            std::map<std::string, std::string> d;
            J::object original;
            for (std::size_t i = 0; i < std::min(header.size(), row.size()); ++i) {
                d[header[i]] = row[i];
                original[safe_json_str(header[i])] = safe_json_str(row[i]);
            }
            J::object p{
                {"source", src},
                {"sha256", hash},
                {"line", line_no},
                {"id", safe_json_str(d["Id"])},
                {"description", safe_json_str(d["Description"])},
                {"record_status", row.size() == header.size() ? "completo" : "incompleto"},
                {"status_original", safe_json_str(d["Status"])},
                {"quality", "nao_pos_processado"},
                {"native_crs", native_crs ? J::value(*native_crs) : J::value(nullptr)},
                {"wkt", safe_json_str(wkt)},
                {"original_fields", original},
            };
            auto lon = parse_finite_double(d["X"]);
            auto lat = parse_finite_double(d["Y"]);
            auto alt = parse_finite_double(d["Z"]);
            if (geo && lon && lat && alt && std::abs(*lon) <= 180.0 && std::abs(*lat) <= 90.0) {
                p["crs_detected"] = crs_name;
                p["longitude"] = *lon;
                p["latitude"] = *lat;
                p["altitude_elipsoidal_m"] = *alt;
                p["coordinate_source"] = is_wgs84
                                             ? "X/Y/Z nativos (WGS 84 Long/Lat/Ellipsoid)"
                                             : "X/Y/Z nativos (SIRGAS 2000 East/North/Ellipsoid)";
            } else {
                issues.push_back(J::value("Linha " + std::to_string(line_no) + ": CRS/coordenadas nao confirmados"));
            }
            pts.push_back(std::move(p));
        } catch (const std::exception& e) {
            issues.push_back(J::value("Linha " + std::to_string(line_no) + ": " + e.what()));
        }
    }
}

struct ArchiveGuard {
    archive* a = archive_read_new();
    ~ArchiveGuard() {
        archive_read_free(a);
    }
};

}  // namespace

std::string audit_zip(std::string_view data,
                      const fs::path& root,
                      const std::string& date,
                      const std::string& role) {
    if (role != "base" && role != "rover") {
        throw std::runtime_error("Papel invalido");
    }
    const auto target = time::parse_date(date);
    const int expected_week = time::absolute_gps_week(target) % 1024;
    fs::create_directories(root);

    const auto id = std::to_string(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
    const auto out = root / (".pending-" + id);
    if (!fs::create_directory(out)) {
        throw std::runtime_error("Colisao de auditoria");
    }

    try {
        fs::create_directory(out / "raw");
        write_binary_file(out / "source.zip", data);

        ArchiveGuard g;
        archive_read_support_format_zip(g.a);
        if (archive_read_open_memory(g.a, data.data(), data.size()) != ARCHIVE_OK) {
            throw std::runtime_error("ZIP invalido");
        }

        J::array files, pts, candidates;
        std::map<std::string, std::string> seen;
        std::size_t total = 0, count = 0;
        std::size_t gfile_count = 0, total_obs_frames = 0;
        archive_entry* e = nullptr;
        int rc = 0;

        while ((rc = archive_read_next_header(g.a, &e)) == ARCHIVE_OK) {
            if (++count > 5000) {
                throw std::runtime_error("Limite de entradas ZIP");
            }
            if (archive_entry_filetype(e) == AE_IFDIR) {
                archive_read_data_skip(g.a);
                continue;
            }
            if (archive_entry_filetype(e) != AE_IFREG) {
                throw std::runtime_error("Entrada nao regular no ZIP");
            }
            const std::string path = safe_json_str(archive_entry_pathname(e));
            const std::string name = fs::path(path).filename().string();
            std::string buf_str;
            char buf[65536];
            la_ssize_t n = 0;
            while ((n = archive_read_data(g.a, buf, sizeof buf)) > 0) {
                total += static_cast<std::size_t>(n);
                if (total > 512 * 1024 * 1024 || buf_str.size() + static_cast<std::size_t>(n) > kMaxFileBytes) {
                    throw std::runtime_error("Limite descompactado excedido");
                }
                buf_str.append(buf, static_cast<std::size_t>(n));
            }
            if (n < 0) {
                throw std::runtime_error("Falha de leitura/CRC ZIP");
            }

            const std::string h = sha256_hex(buf_str);
            J::object f{{"source", path}, {"bytes", buf_str.size()}, {"sha256", h}};
            if (seen.contains(h)) {
                f["duplicate_of"] = seen[h];
                files.push_back(std::move(f));
                continue;
            }
            seen[h] = path;
            const std::string stored = "raw/" + h;
            write_binary_file(out / stored, buf_str);
            f["stored_as"] = stored;

            static const std::regex kGFileRe("G[0-9A-Z]{5}[0-9]{2}\\.[0-9]{3}", std::regex::icase);
            if (std::regex_match(name, kGFileRe)) {
                ++gfile_count;
                const auto a = atom::decode_atom_stream(buf_str);
                total_obs_frames += a.obs_frames;

                J::object ws;
                for (const auto& [w, nw] : a.gps_week_mod1024) {
                    ws[std::to_string(w)] = nw;
                }
                f["atom"] = J::object{
                    {"frames_valid", a.frames_valid},
                    {"crc_or_length_failures", a.crc_or_length_failures},
                    {"unparsed_bytes", a.unparsed_bytes},
                    {"observations", a.obs_frames},
                    {"navigation", a.nav_frames},
                    {"attributes", a.attr_frames},
                    {"gps_week_mod1024", ws},
                };

                std::string nd, corrected, mt, mtcorrected;
                if (auto fn = time::parse_ashtech_filename_date(name)) {
                    nd = fn->nominal_date;
                    corrected = fn->plus_1024_weeks_date;
                }
                if (archive_entry_mtime_is_set(e)) {
                    auto t = archive_entry_mtime(e);
                    std::tm tm{};
                    if (localtime_r(&t, &tm)) {
                        const auto md = std::chrono::sys_days{
                            std::chrono::year{tm.tm_year + 1900} /
                            std::chrono::month{static_cast<unsigned>(tm.tm_mon + 1)} /
                            std::chrono::day{static_cast<unsigned>(tm.tm_mday)}};
                        mt = time::format_date(md);
                        mtcorrected = time::format_date(md + std::chrono::weeks{1024});
                    }
                }
                const bool dateok = date == nd || date == corrected || date == mt || date == mtcorrected;
                const bool weekok = a.gps_week_mod1024.size() == 1 && a.gps_week_mod1024.contains(expected_week);
                const bool candidate = dateok && weekok && a.obs_frames > 0 &&
                                       a.crc_or_length_failures == 0 && a.unparsed_bytes == 0;

                f["date_evidence"] = J::object{
                    {"filename_date", nd},
                    {"filename_plus_1024_weeks", corrected},
                    {"archive_date_local", mt},
                    {"archive_plus_1024_weeks", mtcorrected},
                    {"expected_gps_week_mod1024", expected_week},
                    {"status", candidate ? "candidato_convergente"
                                         : (weekok ? "semana_compativel" : "nao_confirmado")},
                };
                if (candidate) {
                    candidates.push_back(J::object{
                        {"source", path},
                        {"stored_as", stored},
                        {"sha256", h},
                    });
                }
            } else {
                std::string ext = fs::path(name).extension().string();
                for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const bool looks_like_job_csv =
                    buf_str.find("Id,Description,X,Y,Z,") != std::string::npos &&
                    buf_str.find("COMPD_CS[") != std::string::npos;
                if (ext == ".csv" || looks_like_job_csv) {
                    J::array issues;
                    const auto before = pts.size();
                    parse_points_csv(buf_str, path, h, pts, issues);
                    f["point_count"] = pts.size() - before;
                    f["csv_issues"] = issues;
                }
            }
            files.push_back(std::move(f));
        }
        if (rc != ARCHIVE_EOF) {
            throw std::runtime_error("ZIP incompleto ou invalido");
        }

        J::array features;
        std::size_t geo_point_count = 0;
        std::size_t geojson_omitted_non_wgs84 = 0;
        std::ostringstream co;
        co << "id,description,native_crs,longitude,latitude,altitude_elipsoidal_m,record_status,quality,source,sha256,line\n"
           << std::setprecision(15);
        for (const auto& pv : pts) {
            const auto& p = pv.as_object();
            if (!p.contains("longitude")) {
                continue;
            }
            ++geo_point_count;
            const std::string ncrs =
                (p.contains("native_crs") && p.at("native_crs").is_string())
                    ? std::string(p.at("native_crs").as_string())
                    : "";
            if (ncrs == "EPSG:4326") {
                J::array coords{p.at("longitude"), p.at("latitude"), p.at("altitude_elipsoidal_m")};
                auto props = p;
                props.erase("longitude");
                props.erase("latitude");
                features.push_back(J::object{
                    {"type", "Feature"},
                    {"geometry", J::object{{"type", "Point"}, {"coordinates", coords}}},
                    {"properties", props},
                });
            } else {
                ++geojson_omitted_non_wgs84;
            }
            auto q = [&](const char* k) { return csv_quote(p.at(k).as_string()); };
            co << q("id") << ',' << q("description") << ',' << csv_quote(ncrs) << ','
               << p.at("longitude").as_double() << ','
               << p.at("latitude").as_double() << ','
               << p.at("altitude_elipsoidal_m").as_double() << ','
               << q("record_status") << ',' << q("quality") << ','
               << q("source") << ',' << q("sha256") << ','
               << p.at("line").as_int64() << '\n';
        }
        write_binary_file(out / "points.csv", co.str());
        J::object geojson_obj{{"type", "FeatureCollection"}, {"features", features}};
        if (geojson_omitted_non_wgs84 > 0) {
            geojson_obj["crs_note"] = "Pontos EPSG:4674 (SIRGAS 2000) omitidos do GeoJSON RFC 7946 por ausencia de transformacao documentada para WGS 84; utilize points.csv ou audit.json.";
        }
        write_binary_file(out / "points.geojson", J::serialize(geojson_obj));

        const std::string inventory_status =
            total_obs_frames > 0
                ? "levantamento_utilizavel"
                : (geo_point_count > 0 && gfile_count > 0
                       ? "pontos_sem_observacoes_mes"
                       : (geo_point_count > 0
                              ? "somente_pontos_campo"
                              : (gfile_count > 0 ? "inventario_sem_observacoes" : "sem_dados_gnss")));

        J::array warnings;
        if (geo_point_count > 0 && total_obs_frames == 0) {
            warnings.push_back(J::value(std::to_string(geo_point_count) +
                               " pontos recuperados; observacoes brutas com MES nao localizadas neste ZIP. Correcao diferencial bloqueada."));
        } else if (gfile_count == 0) {
            warnings.push_back("Nenhum arquivo bruto GNSS (padrao G*.DDD) reconhecido no ZIP.");
        } else if (total_obs_frames == 0) {
            warnings.push_back("Arquivos GNSS presentes sem quadros de observacao (grupo 2/v1).");
        }
        if (geojson_omitted_non_wgs84 > 0) {
            warnings.push_back(J::value(std::to_string(geojson_omitted_non_wgs84) +
                               " pontos em EPSG:4674 (SIRGAS 2000) preservados em CSV/JSON nativos e omitidos do GeoJSON WGS 84."));
        }

        J::object report{
            {"version", "0.2.1"},
            {"id", id},
            {"role", role},
            {"target_date", date},
            {"source_sha256", sha256_hex(data)},
            {"inventory_status", inventory_status},
            {"total_obs_frames_mes", total_obs_frames},
            {"warnings", warnings},
            {"file_count", files.size()},
            {"unique_count", seen.size()},
            {"point_count", pts.size()},
            {"geographic_point_count", geo_point_count},
            {"files", files},
            {"points", pts},
            {"candidate_raw_files", candidates},
            {"ready_for_ppk", false},
            {"limitations", J::array{
                "Semana GPS modulo 1024 e datas nominais nao comprovam dia ou epocas.",
                "ATOM: quadros contados e NAV 5/v1/sub1 (RTCM 1019) decodificado; MES 2/v1 aguarda especificacao ATOM v1.x.",
                "CSV: coordenadas originais, nao corrigidas; vinculacao temporal nao confirmada.",
                "Datas ZIP locais/sem fuso garantido; rollover tratado como hipotese.",
                "PPK bloqueado: RINEX validado, sobreposicao, coordenadas/antena da base e modo de processamento.",
            }},
        };

        write_binary_file(out / "audit.json", J::serialize(report));
        fs::rename(out, root / id);
        return id;
    } catch (...) {
        fs::remove_all(out);
        throw;
    }
}

void archive_run(const fs::path& run_dir, const std::string& reason) {
    if (!fs::is_regular_file(run_dir / "audit.json")) {
        throw std::runtime_error("Auditoria inexistente");
    }
    const auto now_s = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
    J::object meta{
        {"archived", true},
        {"archived_at_unix", now_s},
        {"reason", safe_json_str(reason)},
    };
    write_binary_file(run_dir / "meta.json", J::serialize(meta));
}

}  // namespace gnss
