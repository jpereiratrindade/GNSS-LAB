#pragma once

#include "gnss/atom/rtcm3.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gnss::atom {

struct FieldSpec {
    std::uint8_t group = 0;
    std::uint8_t version = 0;
    std::uint16_t subtype = 0;
    std::string field_name;
    std::size_t bit_offset = 0;
    std::size_t bit_width = 0;
    std::string signedness;  // "unsigned", "twos_complement", "ascii", "bytes"
    std::string scale;
    std::string unit;
    std::string reference_source;
    std::string status;      // "padronizado", "observacao_experimental", "pendente_especificacao"
};

struct GpsEphemeris1019 {
    std::size_t frame_index = 0;
    std::size_t byte_offset = 0;
    std::uint8_t prn = 0;
    std::uint16_t week_mod1024 = 0;
    std::uint8_t sv_ura = 0;
    std::uint8_t code_on_l2 = 0;
    double idot_rad_s = 0.0;
    std::uint8_t iode = 0;
    double toc_s = 0.0;
    double af2_s_s2 = 0.0;
    double af1_s_s = 0.0;
    double af0_s = 0.0;
    std::uint16_t iodc = 0;
    double crs_m = 0.0;
    double delta_n_rad_s = 0.0;
    double m0_rad = 0.0;
    double cuc_rad = 0.0;
    double ecc = 0.0;
    double cus_rad = 0.0;
    double sqrt_a_m05 = 0.0;
    double toe_s = 0.0;
    double cic_rad = 0.0;
    double omega0_rad = 0.0;
    double cis_rad = 0.0;
    double i0_rad = 0.0;
    double crc_m = 0.0;
    double omega_rad = 0.0;
    double omega_dot_rad_s = 0.0;
    double tgd_s = 0.0;
    std::uint8_t sv_health = 0;
    bool l2_p_flag = false;
    bool fit_interval_flag = false;
};

struct NavFrameRecord {
    std::size_t frame_index = 0;
    std::size_t byte_offset = 0;
    std::size_t payload_bytes = 0;
    std::uint8_t group = 5;
    std::uint8_t version = 0;
    std::uint16_t subtype = 0;
    std::string status;  // "decodificado_rtcm1019" or "pendente_especificacao_atom"
    std::optional<GpsEphemeris1019> gps_1019;
};

struct AtrEvent {
    std::size_t frame_index = 0;
    std::size_t byte_offset = 0;
    std::size_t payload_bytes = 0;
    std::uint8_t version = 0;
    std::uint16_t subtype = 0;
    std::string kind;    // "antenna", "receiver", "antenna_offset_preliminar", "occupation_label", "unknown_atr"
    std::string status;  // "decodificado_ascii", "preliminar_nao_validado_atom_spec", "nao_suportado"
    std::optional<std::string> antenna_name;
    std::optional<std::string> radome;
    std::optional<std::string> receiver_model;
    std::optional<std::string> firmware;
    std::optional<std::string> serial;
    std::optional<std::string> label;
    std::optional<std::uint32_t> raw_tag_u32;
    std::optional<std::uint16_t> raw_offset_u16;
    std::optional<double> preliminary_offset_m;
    std::string raw_hex;
};

struct MesFrameSummary {
    std::size_t frame_index = 0;
    std::size_t byte_offset = 0;
    std::size_t payload_bytes = 0;
    std::uint8_t version = 0;
    std::string header_hex;
};

struct AtomSummary {
    std::size_t frames_valid = 0;
    std::size_t crc_or_length_failures = 0;
    std::size_t unparsed_bytes = 0;
    std::size_t non_4095_frames = 0;
    std::size_t obs_frames = 0;
    std::size_t nav_frames = 0;
    std::size_t attr_frames = 0;
    std::size_t unknown_group_frames = 0;
    std::map<unsigned, int> gps_week_mod1024;
    std::map<std::string, std::size_t> message_catalog;  // "g<G>/v<V>/sub<S>" -> count
    std::vector<MesFrameSummary> mes_frames;
    std::vector<AtrEvent> atr_events;
    std::vector<NavFrameRecord> nav_records;
};

/// Decodes RTCM-3 / ATOM 4095 frames from a binary stream without mutating or fabricating fields.
AtomSummary decode_atom_stream(std::string_view data);

/// Returns the documented field matrix for implemented ATOM / RTCM-3 fields.
std::vector<FieldSpec> atom_field_matrix();

}  // namespace gnss::atom
