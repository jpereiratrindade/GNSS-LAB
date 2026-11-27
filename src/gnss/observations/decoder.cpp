#include "gnss/observations/decoder.hpp"
#include "gnss/atom/atom.hpp"
#include "gnss/common.hpp"
#include "gnss/rinex/rinex_nav.hpp"
#include "gnss/time/gps_time.hpp"

#include <boost/json.hpp>
#include <chrono>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>

namespace gnss::observations {
namespace J = boost::json;

namespace {

std::string make_exec_id() {
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    return "dec-" + std::to_string(us);
}

J::array build_field_matrix_json() {
    J::array arr;
    for (const auto& f : atom::atom_field_matrix()) {
        arr.push_back(J::object{
            {"group", f.group},
            {"version", f.version},
            {"subtype", f.subtype},
            {"field_name", f.field_name},
            {"bit_offset", f.bit_offset},
            {"bit_width", f.bit_width},
            {"signedness", f.signedness},
            {"scale", f.scale},
            {"unit", f.unit},
            {"reference_source", f.reference_source},
            {"status", f.status},
        });
    }
    return arr;
}

std::string build_events_json(const atom::AtomSummary& summary,
                              const DecodeOptions& opts) {
    J::array events_arr;
    std::set<std::string> labels;
    std::set<std::uint16_t> raw_offsets;

    for (const auto& ev : summary.atr_events) {
        J::object obj{
            {"frame_index", ev.frame_index},
            {"byte_offset", ev.byte_offset},
            {"payload_bytes", ev.payload_bytes},
            {"group", 4},
            {"version", ev.version},
            {"subtype", ev.subtype},
            {"kind", ev.kind},
            {"status", ev.status},
            {"raw_hex", ev.raw_hex},
        };
        if (ev.antenna_name) obj["antenna_name"] = safe_json_str(*ev.antenna_name);
        if (ev.radome) obj["radome"] = safe_json_str(*ev.radome);
        if (ev.receiver_model) obj["receiver_model"] = safe_json_str(*ev.receiver_model);
        if (ev.firmware) obj["firmware"] = safe_json_str(*ev.firmware);
        if (ev.serial) obj["serial"] = safe_json_str(*ev.serial);
        if (ev.label) {
            obj["label"] = safe_json_str(*ev.label);
            labels.insert(*ev.label);
        }
        if (ev.raw_tag_u32) {
            std::ostringstream hx;
            hx << "0x" << std::hex << std::setw(8) << std::setfill('0') << *ev.raw_tag_u32;
            obj["raw_tag_hex"] = hx.str();
            obj["tag_lsb"] = (*ev.raw_tag_u32 & 1U);
        }
        if (ev.raw_offset_u16) {
            obj["raw_offset_u16"] = *ev.raw_offset_u16;
            raw_offsets.insert(*ev.raw_offset_u16);
        }
        if (ev.preliminary_offset_m) {
            obj["preliminary_offset_m"] = *ev.preliminary_offset_m;
        }
        events_arr.push_back(std::move(obj));
    }

    J::array warnings;
    if (labels.size() > 1) {
        warnings.push_back("Multiplos identificadores de ocupacao detectados (ex.: requer segmentacao antes de PPK).");
    }
    if (raw_offsets.size() > 1) {
        warnings.push_back("Mudanca de valor preliminar de offset de antena detectada no fluxo.");
    }
    if (events_arr.empty()) {
        warnings.push_back("Nenhum quadro ATR (grupo 4) encontrado neste arquivo.");
    }

    J::object root{
        {"decoder_version", "0.2.0"},
        {"run_id", opts.run_id},
        {"source_name", safe_json_str(opts.source_name)},
        {"source_sha256", opts.source_sha256},
        {"event_count", events_arr.size()},
        {"distinct_labels", J::array(labels.begin(), labels.end())},
        {"occupation_warnings", warnings},
        {"events", events_arr},
    };
    return J::serialize(root);
}

std::string build_navigation_jsonl(const atom::AtomSummary& summary,
                                   const DecodeOptions& opts) {
    std::ostringstream out;
    out << std::setprecision(15);
    for (const auto& rec : summary.nav_records) {
        J::object obj{
            {"source_sha256", opts.source_sha256},
            {"frame_index", rec.frame_index},
            {"byte_offset", rec.byte_offset},
            {"payload_bytes", rec.payload_bytes},
            {"group", rec.group},
            {"version", rec.version},
            {"subtype", rec.subtype},
            {"status", rec.status},
        };
        if (rec.gps_1019) {
            const auto& e = *rec.gps_1019;
            obj["constellation"] = "GPS";
            obj["prn"] = e.prn;
            obj["gps_week_mod1024"] = e.week_mod1024;
            obj["sv_ura"] = e.sv_ura;
            obj["code_on_l2"] = e.code_on_l2;
            obj["iode"] = e.iode;
            obj["iodc"] = e.iodc;
            obj["toc_s"] = e.toc_s;
            obj["toe_s"] = e.toe_s;
            obj["af0_s"] = e.af0_s;
            obj["af1_s_s"] = e.af1_s_s;
            obj["af2_s_s2"] = e.af2_s_s2;
            obj["sqrt_a_m05"] = e.sqrt_a_m05;
            obj["ecc"] = e.ecc;
            obj["i0_rad"] = e.i0_rad;
            obj["omega0_rad"] = e.omega0_rad;
            obj["omega_rad"] = e.omega_rad;
            obj["m0_rad"] = e.m0_rad;
            obj["delta_n_rad_s"] = e.delta_n_rad_s;
            obj["idot_rad_s"] = e.idot_rad_s;
            obj["omega_dot_rad_s"] = e.omega_dot_rad_s;
            obj["cuc_rad"] = e.cuc_rad;
            obj["cus_rad"] = e.cus_rad;
            obj["crc_m"] = e.crc_m;
            obj["crs_m"] = e.crs_m;
            obj["cic_rad"] = e.cic_rad;
            obj["cis_rad"] = e.cis_rad;
            obj["tgd_s"] = e.tgd_s;
            obj["sv_health"] = e.sv_health;
            obj["l2_p_flag"] = e.l2_p_flag;
            obj["fit_interval_flag"] = e.fit_interval_flag;
        }
        out << J::serialize(obj) << '\n';
    }
    return out.str();
}

std::string build_epochs_csv(const atom::AtomSummary& summary,
                             const DecodeOptions& opts) {
    std::ostringstream out;
    out << "frame_index,byte_offset,payload_bytes,group,version,epoch_gps_s,satellite_count,signal_count,segment_id,gap_s,estado_interpretacao,motivo_ausencia,source_sha256\n";
    for (const auto& m : summary.mes_frames) {
        out << m.frame_index << ','
            << m.byte_offset << ','
            << m.payload_bytes << ','
            << 2 << ','
            << static_cast<unsigned>(m.version) << ','
            << ","  // epoch_gps_s: null/empty (not decoded without ATOM MES v1 spec)
            << ","  // satellite_count
            << ","  // signal_count
            << ","  // segment_id
            << ","  // gap_s
            << "pendente_especificacao_atom_mes,"
            << "especificacao_atom_mes_v1_nao_disponivel,"
            << csv_quote(opts.source_sha256) << '\n';
    }
    return out.str();
}

std::string build_observations_csv(const atom::AtomSummary& summary,
                                   const DecodeOptions& opts) {
    std::ostringstream out;
    out << "source_sha256,frame_index,byte_offset,group,version,subtype,constellation,prn,signal_code,pseudorange_m,carrier_phase_cycles,doppler_hz,cn0_dbhz,lock_time_s,estado_interpretacao,motivo_ausencia,decoder_version\n";
    for (const auto& m : summary.mes_frames) {
        out << csv_quote(opts.source_sha256) << ','
            << m.frame_index << ','
            << m.byte_offset << ','
            << 2 << ','
            << static_cast<unsigned>(m.version) << ','
            << "0,"
            << ","  // constellation
            << ","  // prn
            << ","  // signal_code
            << ","  // pseudorange_m
            << ","  // carrier_phase_cycles
            << ","  // doppler_hz
            << ","  // cn0_dbhz
            << ","  // lock_time_s
            << "pendente_especificacao_atom_mes,"
            << "especificacao_atom_mes_v1_nao_disponivel,"
            << "0.2.0\n";
    }
    return out.str();
}

}  // namespace

DecodeResult decode_raw_to_derived(const std::filesystem::path& run_dir,
                                   const std::filesystem::path& raw_file,
                                   const DecodeOptions& opts) {
    const std::string data = read_binary_file(raw_file);
    const std::string actual_sha = sha256_hex(data);
    if (!opts.source_sha256.empty() && actual_sha != opts.source_sha256) {
        throw std::runtime_error("SHA-256 do arquivo bruto diverge do solicitado");
    }

    DecodeOptions effective_opts = opts;
    if (effective_opts.source_sha256.empty()) {
        effective_opts.source_sha256 = actual_sha;
    }
    if (effective_opts.exec_id.empty()) {
        effective_opts.exec_id = make_exec_id();
    }

    const atom::AtomSummary summary = atom::decode_atom_stream(data);

    const auto decoded_root = run_dir / "decoded";
    std::filesystem::create_directories(decoded_root);
    const auto pending_dir = decoded_root / (".pending-" + effective_opts.exec_id);
    if (!std::filesystem::create_directory(pending_dir)) {
        throw std::runtime_error("Colisao de diretorio de decodificacao");
    }

    try {
        const std::string events_str = build_events_json(summary, effective_opts);
        const std::string nav_str = build_navigation_jsonl(summary, effective_opts);
        const std::string epochs_str = build_epochs_csv(summary, effective_opts);
        const std::string obs_str = build_observations_csv(summary, effective_opts);

        write_binary_file(pending_dir / "events.json", events_str);
        write_binary_file(pending_dir / "navigation.jsonl", nav_str);
        write_binary_file(pending_dir / "epochs.csv", epochs_str);
        write_binary_file(pending_dir / "observations.csv", obs_str);

        J::object catalog_json;
        for (const auto& [k, v] : summary.message_catalog) {
            catalog_json[k] = v;
        }

        J::object weeks_json;
        std::set<std::uint8_t> gps_prns;
        std::size_t nav_decoded_1019 = 0;
        for (const auto& rec : summary.nav_records) {
            if (rec.gps_1019) {
                ++nav_decoded_1019;
                gps_prns.insert(rec.gps_1019->prn);
            }
        }
        for (const auto& [w, cnt] : summary.gps_week_mod1024) {
            weeks_json[std::to_string(w)] = cnt;
        }

        const auto fn_date = time::parse_ashtech_filename_date(
            std::filesystem::path(effective_opts.source_name).filename().string());
        J::array rollover_arr;
        int resolved_week = 0;
        int resolved_leap_s = 18;
        for (const auto& [w, cnt] : summary.gps_week_mod1024) {
            const auto cands = time::resolve_rollover_candidates(
                static_cast<int>(w),
                effective_opts.target_date,
                fn_date ? fn_date->plus_1024_weeks_date : "",
                "");
            for (const auto& c : cands) {
                if (resolved_week == 0) {
                    resolved_week = c.absolute_gps_week;
                    resolved_leap_s = c.gps_minus_utc_s;
                }
                rollover_arr.push_back(J::object{
                    {"week_mod1024", w},
                    {"rollover_cycles", c.rollover_cycles},
                    {"absolute_gps_week", c.absolute_gps_week},
                    {"week_start_utc", c.week_start_utc},
                    {"source", c.source},
                    {"gps_minus_utc_s", c.gps_minus_utc_s},
                    {"leap_table_version", c.leap_table_version},
                });
            }
        }

        J::object derived_sha{
            {"events.json", sha256_hex(events_str)},
            {"navigation.jsonl", sha256_hex(nav_str)},
            {"epochs.csv", sha256_hex(epochs_str)},
            {"observations.csv", sha256_hex(obs_str)},
        };

        if (auto rnx_nav = rinex::generate_rinex304_nav(
                summary.nav_records,
                resolved_week,
                resolved_leap_s,
                "SOURCE SHA256: " + effective_opts.source_sha256.substr(0, 16))) {
            write_binary_file(pending_dir / "navigation.rnx", *rnx_nav);
            derived_sha["navigation.rnx"] = sha256_hex(*rnx_nav);
        }

        J::array prns_arr;
        for (auto p : gps_prns) {
            prns_arr.push_back(p);
        }

        J::object decode_manifest{
            {"decoder_version", "0.2.0"},
            {"exec_id", effective_opts.exec_id},
            {"run_id", effective_opts.run_id},
            {"source_name", safe_json_str(effective_opts.source_name)},
            {"source_sha256", effective_opts.source_sha256},
            {"target_date_hypothesis", effective_opts.target_date},
            {"frames_valid", summary.frames_valid},
            {"crc_or_length_failures", summary.crc_or_length_failures},
            {"unparsed_bytes", summary.unparsed_bytes},
            {"non_4095_frames", summary.non_4095_frames},
            {"obs_frames_mes", summary.obs_frames},
            {"nav_frames", summary.nav_frames},
            {"attr_frames", summary.attr_frames},
            {"unknown_group_frames", summary.unknown_group_frames},
            {"message_catalog", catalog_json},
            {"gps_week_mod1024", weeks_json},
            {"rollover_hypotheses", rollover_arr},
            {"navigation_summary", J::object{
                {"rtcm1019_decoded_count", nav_decoded_1019},
                {"distinct_gps_prns_in_ephemeris", prns_arr},
                {"pending_subtypes", J::array{"5/v1/sub3", "5/v1/sub11", "5/v1/sub13", "5/v1/sub21", "5/v1/sub22"}},
            }},
            {"external_validation", J::object{
                {"convbin_rtcm3_supported", false},
                {"atom_mes_spec_status", "pendente_especificacao_v1"},
                {"note", "convbin (RTKLIB 2.4.3) nao decodifica RTCM 4095 ATOM; subtipos MES 2/v1 aguardam especificacao ATOM v1.x ou conversor do fabricante."},
            }},
            {"field_matrix", build_field_matrix_json()},
            {"derived_sha256", derived_sha},
            {"ready_for_ppk", false},
            {"limitations", J::array{
                "Grupo MES (2/v1) catalogado por quadro e offset; medidas (pseudodistancia, fase, Doppler, C/N0) permanecem nulas ate obtencao da especificacao ATOM v1.x.",
                "Atributos de offset vertical (2.00 m e 2.14 m) sao preliminares ate confirmacao na secao ATR do manual ATOM.",
                "Coexistencia de identificadores de ocupacao exige segmentacao temporal antes de processamento diferencial.",
                "ready_for_ppk permanece false.",
            }},
        };

        write_binary_file(pending_dir / "decode.json", J::serialize(decode_manifest));
        const auto final_dir = decoded_root / effective_opts.exec_id;
        std::filesystem::rename(pending_dir, final_dir);

        return DecodeResult{
            effective_opts.exec_id,
            final_dir,
            final_dir / "decode.json",
        };
    } catch (...) {
        std::filesystem::remove_all(pending_dir);
        throw;
    }
}

}  // namespace gnss::observations
