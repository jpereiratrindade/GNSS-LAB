#include "gnss/atom/atom.hpp"
#include "gnss/atom/bit_reader.hpp"

#include <cmath>
#include <numbers>

namespace gnss::atom {
namespace {

constexpr double kPi = std::numbers::pi;

std::optional<std::string> read_len_prefixed_ascii(std::string_view payload,
                                                   std::size_t& offset) {
    if (offset >= payload.size()) {
        return std::nullopt;
    }
    const std::size_t len = static_cast<unsigned char>(payload[offset]);
    ++offset;
    if (offset + len > payload.size()) {
        return std::nullopt;
    }
    std::string val = sanitize_ascii(payload.substr(offset, len));
    offset += len;
    return val;
}

std::optional<GpsEphemeris1019> decode_rtcm1019(const Rtcm3Frame& frame,
                                                 const BitReader& r) {
    // ATOM NAV Group 5, Version 1, Subtype 1: RTCM 1019 starts at bit 40.
    constexpr std::size_t kBase = 40;
    if (frame.payload.size() != 66 || !r.has_bits(kBase, 488)) {
        return std::nullopt;
    }
    const auto msg_id = r.read_u64(kBase + 0, 12);
    if (!msg_id || *msg_id != 1019ULL) {
        return std::nullopt;
    }

    auto u = [&](std::size_t off, std::size_t w) {
        return *r.read_u64(kBase + off, w);
    };
    auto s = [&](std::size_t off, std::size_t w) {
        return *r.read_i64(kBase + off, w);
    };

    GpsEphemeris1019 eph;
    eph.frame_index = frame.index;
    eph.byte_offset = frame.byte_offset;
    eph.prn = static_cast<std::uint8_t>(u(12, 6));
    eph.week_mod1024 = static_cast<std::uint16_t>(u(18, 10));
    eph.sv_ura = static_cast<std::uint8_t>(u(28, 4));
    eph.code_on_l2 = static_cast<std::uint8_t>(u(32, 2));
    eph.idot_rad_s = static_cast<double>(s(34, 14)) * std::ldexp(kPi, -43);
    eph.iode = static_cast<std::uint8_t>(u(48, 8));
    eph.toc_s = static_cast<double>(u(56, 16)) * 16.0;
    eph.af2_s_s2 = static_cast<double>(s(72, 8)) * std::ldexp(1.0, -55);
    eph.af1_s_s = static_cast<double>(s(80, 16)) * std::ldexp(1.0, -43);
    eph.af0_s = static_cast<double>(s(96, 22)) * std::ldexp(1.0, -31);
    eph.iodc = static_cast<std::uint16_t>(u(118, 10));
    eph.crs_m = static_cast<double>(s(128, 16)) * std::ldexp(1.0, -5);
    eph.delta_n_rad_s = static_cast<double>(s(144, 16)) * std::ldexp(kPi, -43);
    eph.m0_rad = static_cast<double>(s(160, 32)) * std::ldexp(kPi, -31);
    eph.cuc_rad = static_cast<double>(s(192, 16)) * std::ldexp(1.0, -29);
    eph.ecc = static_cast<double>(u(208, 32)) * std::ldexp(1.0, -33);
    eph.cus_rad = static_cast<double>(s(240, 16)) * std::ldexp(1.0, -29);
    eph.sqrt_a_m05 = static_cast<double>(u(256, 32)) * std::ldexp(1.0, -19);
    eph.toe_s = static_cast<double>(u(288, 16)) * 16.0;
    eph.cic_rad = static_cast<double>(s(304, 16)) * std::ldexp(1.0, -29);
    eph.omega0_rad = static_cast<double>(s(320, 32)) * std::ldexp(kPi, -31);
    eph.cis_rad = static_cast<double>(s(352, 16)) * std::ldexp(1.0, -29);
    eph.i0_rad = static_cast<double>(s(368, 32)) * std::ldexp(kPi, -31);
    eph.crc_m = static_cast<double>(s(400, 16)) * std::ldexp(1.0, -5);
    eph.omega_rad = static_cast<double>(s(416, 32)) * std::ldexp(kPi, -31);
    eph.omega_dot_rad_s = static_cast<double>(s(448, 24)) * std::ldexp(kPi, -43);
    eph.tgd_s = static_cast<double>(s(472, 8)) * std::ldexp(1.0, -31);
    eph.sv_health = static_cast<std::uint8_t>(u(480, 6));
    eph.l2_p_flag = u(486, 1) != 0;
    eph.fit_interval_flag = u(487, 1) != 0;
    return eph;
}

AtrEvent decode_atr(const Rtcm3Frame& frame, std::uint8_t version, const BitReader& r) {
    AtrEvent ev;
    ev.frame_index = frame.index;
    ev.byte_offset = frame.byte_offset;
    ev.payload_bytes = frame.payload_length;
    ev.version = version;
    ev.raw_hex = to_hex(frame.payload);

    // Bytes 0..2: 12-bit 4095, 4-bit group(4), 3-bit version, 5-bit flags/reserved;
    // Bytes 3..4 (bits 24..39): 16-bit ATR subtype observed in ProMark 200 samples.
    const auto sub = r.read_u64(24, 16);
    if (!sub) {
        ev.kind = "unknown_atr";
        ev.status = "truncado";
        return ev;
    }
    ev.subtype = static_cast<std::uint16_t>(*sub);

    if (version == 1 && ev.subtype == 1 && frame.payload.size() >= 7) {
        std::size_t off = 5;
        auto ant = read_len_prefixed_ascii(frame.payload, off);
        if (off < frame.payload.size()) {
            ++off;  // 1-byte separator/setup byte observed between antenna and radome
        }
        auto rad = read_len_prefixed_ascii(frame.payload, off);
        if (ant) {
            ev.kind = "antenna";
            ev.status = "decodificado_ascii";
            ev.antenna_name = *ant;
            ev.radome = rad;
            return ev;
        }
    }

    if (version == 1 && ev.subtype == 2 && frame.payload.size() >= 8) {
        std::size_t off = 5;
        auto model = read_len_prefixed_ascii(frame.payload, off);
        auto fw = read_len_prefixed_ascii(frame.payload, off);
        auto ser = read_len_prefixed_ascii(frame.payload, off);
        if (model && fw && ser) {
            ev.kind = "receiver";
            ev.status = "decodificado_ascii";
            ev.receiver_model = *model;
            ev.firmware = *fw;
            ev.serial = *ser;
            return ev;
        }
    }

    if (version == 1 && ev.subtype == 21 && frame.payload.size() >= 11) {
        // Bytes 9..10 (bits 72..87): 16-bit integer observed as 20000 (0x4e20) and 21400 (0x5398).
        const auto raw_off = r.read_u64(72, 16);
        if (raw_off) {
            ev.kind = "antenna_offset_preliminar";
            ev.status = "preliminar_nao_validado_atom_spec";
            ev.raw_offset_u16 = static_cast<std::uint16_t>(*raw_off);
            ev.preliminary_offset_m = static_cast<double>(*raw_off) * 0.0001;
            return ev;
        }
    }

    if (version == 1 && ev.subtype == 23 && frame.payload.size() >= 11) {
        const auto tag = r.read_u64(40, 32);
        std::size_t off = 9;
        auto lbl = read_len_prefixed_ascii(frame.payload, off);
        if (tag && lbl) {
            ev.kind = "occupation_label";
            ev.status = "decodificado_ascii_tag_bruta";
            ev.raw_tag_u32 = static_cast<std::uint32_t>(*tag);
            ev.label = *lbl;
            return ev;
        }
    }

    ev.kind = "unknown_atr";
    ev.status = "nao_suportado";
    return ev;
}

}  // namespace

AtomSummary decode_atom_stream(std::string_view data) {
    AtomSummary summary;
    const Rtcm3ScanResult scan = scan_rtcm3(data);
    summary.frames_valid = scan.frames_valid;
    summary.crc_or_length_failures = scan.crc_or_length_failures;
    summary.unparsed_bytes = scan.unparsed_bytes;

    for (const auto& frame : scan.frames) {
        if (frame.payload_length < 3 || frame.message_number != 4095) {
            ++summary.non_4095_frames;
            continue;
        }
        BitReader r(frame.payload);
        const auto grp_opt = r.read_u64(12, 4);
        const auto ver_opt = r.read_u64(16, 3);
        if (!grp_opt || !ver_opt) {
            ++summary.unknown_group_frames;
            continue;
        }
        const auto grp = static_cast<std::uint8_t>(*grp_opt);
        const auto ver = static_cast<std::uint8_t>(*ver_opt);

        if (grp == 2) {
            ++summary.obs_frames;
            ++summary.message_catalog["g2/v" + std::to_string(ver)];
            MesFrameSummary mes;
            mes.frame_index = frame.index;
            mes.byte_offset = frame.byte_offset;
            mes.payload_bytes = frame.payload_length;
            mes.version = ver;
            mes.header_hex = to_hex(frame.payload.substr(0, std::min<std::size_t>(12, frame.payload.size())));
            summary.mes_frames.push_back(std::move(mes));
        } else if (grp == 4) {
            ++summary.attr_frames;
            AtrEvent ev = decode_atr(frame, ver, r);
            ++summary.message_catalog["g4/v" + std::to_string(ver) + "/sub" + std::to_string(ev.subtype)];
            summary.atr_events.push_back(std::move(ev));
        } else if (grp == 5) {
            ++summary.nav_frames;
            const auto sub_opt = r.read_u64(31, 9);
            const auto sub = static_cast<std::uint16_t>(sub_opt.value_or(0));
            ++summary.message_catalog["g5/v" + std::to_string(ver) + "/sub" + std::to_string(sub)];

            NavFrameRecord rec;
            rec.frame_index = frame.index;
            rec.byte_offset = frame.byte_offset;
            rec.payload_bytes = frame.payload_length;
            rec.version = ver;
            rec.subtype = sub;

            if (ver == 1 && sub == 1) {
                if (auto eph = decode_rtcm1019(frame, r)) {
                    ++summary.gps_week_mod1024[eph->week_mod1024];
                    rec.status = "decodificado_rtcm1019";
                    rec.gps_1019 = *eph;
                } else {
                    rec.status = "rtcm1019_invalido_ou_truncado";
                }
            } else {
                rec.status = "pendente_especificacao_atom";
            }
            summary.nav_records.push_back(std::move(rec));
        } else {
            ++summary.unknown_group_frames;
            ++summary.message_catalog["g" + std::to_string(grp) + "/v" + std::to_string(ver)];
        }
    }

    return summary;
}

std::vector<FieldSpec> atom_field_matrix() {
    const std::string rtcm_ref = "RTCM 10403.3 / Ashtech ATOM 4095";
    const std::string rtcm1019_ref = "RTCM 10403.3 Sec. 3.5.10 (MT 1019) via ATOM NAV 5/v1/sub1 (base bit 40)";
    const std::string atr_obs_ref = "Observacao experimental em G0338A07.102 (pendente ATOM Manual v1.x/v2.x)";

    return {
        {0, 0, 0, "rtcm_message_number", 0, 12, "unsigned", "1", "id", rtcm_ref, "padronizado"},
        {0, 0, 0, "atom_group", 12, 4, "unsigned", "1", "id", rtcm_ref, "padronizado"},
        {0, 0, 0, "atom_version", 16, 3, "unsigned", "1", "id", rtcm_ref, "padronizado"},

        {5, 1, 1, "nav_subtype", 31, 9, "unsigned", "1", "id", rtcm_ref, "padronizado"},
        {5, 1, 1, "DF002_msg_number", 40, 12, "unsigned", "1", "id", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF009_gps_prn", 52, 6, "unsigned", "1", "prn", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF076_gps_week_mod1024", 58, 10, "unsigned", "1", "week", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF077_sv_ura", 68, 4, "unsigned", "1", "index", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF078_code_on_l2", 72, 2, "unsigned", "1", "enum", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF079_idot", 74, 14, "twos_complement", "2^-43 * pi", "rad/s", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF071_iode", 88, 8, "unsigned", "1", "id", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF081_toc", 96, 16, "unsigned", "16", "s", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF082_af2", 112, 8, "twos_complement", "2^-55", "s/s^2", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF083_af1", 120, 16, "twos_complement", "2^-43", "s/s", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF084_af0", 136, 22, "twos_complement", "2^-31", "s", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF085_iodc", 158, 10, "unsigned", "1", "id", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF086_crs", 168, 16, "twos_complement", "2^-5", "m", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF087_delta_n", 184, 16, "twos_complement", "2^-43 * pi", "rad/s", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF088_m0", 200, 32, "twos_complement", "2^-31 * pi", "rad", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF089_cuc", 232, 16, "twos_complement", "2^-29", "rad", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF090_ecc", 248, 32, "unsigned", "2^-33", "dimensionless", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF091_cus", 280, 16, "twos_complement", "2^-29", "rad", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF092_sqrt_a", 296, 32, "unsigned", "2^-19", "m^0.5", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF093_toe", 328, 16, "unsigned", "16", "s", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF094_cic", 344, 16, "twos_complement", "2^-29", "rad", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF095_omega0", 360, 32, "twos_complement", "2^-31 * pi", "rad", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF096_cis", 392, 16, "twos_complement", "2^-29", "rad", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF097_i0", 408, 32, "twos_complement", "2^-31 * pi", "rad", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF098_crc", 440, 16, "twos_complement", "2^-5", "m", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF099_omega", 456, 32, "twos_complement", "2^-31 * pi", "rad", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF100_omega_dot", 488, 24, "twos_complement", "2^-43 * pi", "rad/s", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF101_tgd", 512, 8, "twos_complement", "2^-31", "s", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF102_sv_health", 520, 6, "unsigned", "1", "bitmask", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF103_l2_p_flag", 526, 1, "unsigned", "1", "bool", rtcm1019_ref, "padronizado"},
        {5, 1, 1, "DF137_fit_interval", 527, 1, "unsigned", "1", "bool", rtcm1019_ref, "padronizado"},

        {4, 1, 1, "atr_antenna_radome_ascii", 40, 0, "ascii", "len_prefixed", "text", atr_obs_ref, "observacao_experimental"},
        {4, 1, 2, "atr_receiver_fw_serial_ascii", 40, 0, "ascii", "len_prefixed", "text", atr_obs_ref, "observacao_experimental"},
        {4, 1, 21, "atr_offset_preliminar_u16", 72, 16, "unsigned", "0.0001_preliminar", "m_preliminar", atr_obs_ref, "observacao_experimental"},
        {4, 1, 23, "atr_occupation_label_ascii", 72, 0, "ascii", "len_prefixed", "text", atr_obs_ref, "observacao_experimental"},

        {2, 1, 0, "mes_observables", 19, 0, "bytes", "undocumented", "n/a", "ATOM Manual v1.x (pendente)", "pendente_especificacao"},
    };
}

}  // namespace gnss::atom
