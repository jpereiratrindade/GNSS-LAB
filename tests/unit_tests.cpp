#include "gnss/atom/atom.hpp"
#include "gnss/atom/bit_reader.hpp"
#include "gnss/atom/rtcm3.hpp"
#include "gnss/time/gps_time.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::string make_rtcm3_frame(std::string_view payload) {
    std::string out;
    out.push_back(static_cast<char>(0xD3));
    out.push_back(static_cast<char>((payload.size() >> 8) & 0x03));
    out.push_back(static_cast<char>(payload.size() & 0xFF));
    out.append(payload);
    const auto c = gnss::atom::crc24q(out);
    out.push_back(static_cast<char>((c >> 16) & 0xFF));
    out.push_back(static_cast<char>((c >> 8) & 0xFF));
    out.push_back(static_cast<char>(c & 0xFF));
    return out;
}

void test_bit_reader() {
    const std::string buf = {static_cast<char>(0xAB), static_cast<char>(0xCD)};
    gnss::atom::BitReader r(buf);
    assert(r.bit_size() == 16);
    assert(r.read_u64(0, 8) == 0xABULL);
    assert(r.read_u64(4, 8) == 0xBCULL);
    assert(r.read_i64(0, 4) == -6);  // 0xA = 1010 -> -6
    assert(!r.read_u64(12, 5).has_value());  // Out of bounds
    assert(!r.read_u64(17, 1).has_value());  // Out of bounds
    assert(!r.read_i64(0, 0).has_value());   // Invalid width
}

void test_rtcm3_scanner() {
    const std::string payload = {static_cast<char>(0xFF), static_cast<char>(0xF2), static_cast<char>(0x20), 0x01};
    const std::string good = make_rtcm3_frame(payload);

    // Valid frame
    {
        auto s = gnss::atom::scan_rtcm3(good);
        assert(s.frames_valid == 1);
        assert(s.crc_or_length_failures == 0);
        assert(s.unparsed_bytes == 0);
        assert(s.frames[0].message_number == 4095);
    }

    // Corrupted CRC
    {
        std::string bad = good;
        bad.back() ^= 0x01;
        auto s = gnss::atom::scan_rtcm3(bad);
        assert(s.frames_valid == 0);
        assert(s.crc_or_length_failures >= 1);
    }

    // Truncated frame
    {
        std::string trunc = good.substr(0, good.size() - 2);
        auto s = gnss::atom::scan_rtcm3(trunc);
        assert(s.frames_valid == 0);
        assert(s.crc_or_length_failures >= 1);
    }

    // Garbage + valid frame
    {
        std::string mixed = std::string("GARBAGE") + good;
        auto s = gnss::atom::scan_rtcm3(mixed);
        assert(s.frames_valid == 1);
        assert(s.unparsed_bytes == 7);
    }
}

void test_atom_unknown_and_determinism() {
    // Non-4095 RTCM frame (message 1005 = 0x3ED)
    const std::string p1005 = {0x3E, static_cast<char>(0xD0), 0x00, 0x00};
    // Unknown ATOM group 7, v1 (4095 = 0xFFF, g=7, v=1 -> 0x72)
    const std::string p_unk = {static_cast<char>(0xFF), static_cast<char>(0xF7), 0x20, 0x00};
    // Truncated ATR frame (4095, g=4, v=1, len=3 -> missing subtype)
    const std::string p_atr_trunc = {static_cast<char>(0xFF), static_cast<char>(0xF4), 0x20};

    const std::string stream = make_rtcm3_frame(p1005) + make_rtcm3_frame(p_unk) + make_rtcm3_frame(p_atr_trunc);
    const auto a1 = gnss::atom::decode_atom_stream(stream);
    const auto a2 = gnss::atom::decode_atom_stream(stream);

    assert(a1.frames_valid == 3);
    assert(a1.non_4095_frames == 1);
    assert(a1.unknown_group_frames == 1);
    assert(a1.attr_frames == 1);
    assert(a1.atr_events.size() == 1);
    assert(a1.atr_events[0].status == "truncado");
    assert(a1.frames_valid == a2.frames_valid);
    assert(a1.message_catalog == a2.message_catalog);
}

void test_gps_time_and_rollover() {
    const auto f101 = gnss::time::parse_ashtech_filename_date("G0338A07.101");
    const auto f102 = gnss::time::parse_ashtech_filename_date("G0338A07.102");
    assert(f101.has_value() && f102.has_value());
    assert(f101->nominal_date == "2007-04-11");
    assert(f101->plus_1024_weeks_date == "2026-11-25");
    assert(f102->nominal_date == "2007-04-12");
    assert(f102->plus_1024_weeks_date == "2026-11-26");

    assert(gnss::time::gps_minus_utc_seconds("2026-11-26") == 18);
    assert(gnss::time::gps_minus_utc_seconds("1999-01-01") == 13);

    const auto cands = gnss::time::resolve_rollover_candidates(398, "2026-11-26", "2026-11-26", "");
    assert(cands.size() == 1);
    assert(cands[0].absolute_gps_week == 2446);
    assert(cands[0].rollover_cycles == 2);
}

}  // namespace

int main() {
    test_bit_reader();
    test_rtcm3_scanner();
    test_atom_unknown_and_determinism();
    test_gps_time_and_rollover();
    std::cout << "PASS: unit_tests (BitReader, RTCM-3, ATOM unknown/truncation, GPS rollover)\n";
    return 0;
}
