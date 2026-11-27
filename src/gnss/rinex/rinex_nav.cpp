#include "gnss/rinex/rinex_nav.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <set>
#include <sstream>
#include <tuple>

namespace gnss::rinex {
namespace {

std::string pad_header_line(std::string_view body, std::string_view label) {
    std::string line(80, ' ');
    for (std::size_t i = 0; i < std::min<std::size_t>(60, body.size()); ++i) {
        line[i] = body[i];
    }
    for (std::size_t i = 0; i < std::min<std::size_t>(20, label.size()); ++i) {
        line[60 + i] = label[i];
    }
    line.push_back('\n');
    return line;
}

std::string fmt_d19(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%19.12E", v);
    return std::string(buf);
}

struct TocCalendar {
    int year = 0;
    unsigned month = 0;
    unsigned day = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
};

TocCalendar gps_week_toc_to_calendar(int abs_gps_week, double toc_s) {
    constexpr std::chrono::sys_days kGpsEpoch{std::chrono::year{1980} / 1 / 6};
    const auto sec_total = static_cast<long long>(std::llround(toc_s));
    const auto days_offset = sec_total / 86400;
    const auto rem_s = sec_total % 86400;
    const auto d = kGpsEpoch + std::chrono::weeks{abs_gps_week} + std::chrono::days{days_offset};
    const std::chrono::year_month_day ymd{d};

    TocCalendar cal;
    cal.year = static_cast<int>(ymd.year());
    cal.month = static_cast<unsigned>(ymd.month());
    cal.day = static_cast<unsigned>(ymd.day());
    cal.hour = static_cast<int>(rem_s / 3600);
    cal.minute = static_cast<int>((rem_s % 3600) / 60);
    cal.second = static_cast<int>(rem_s % 60);
    return cal;
}

}  // namespace

std::optional<std::string> generate_rinex304_nav(
    const std::vector<atom::NavFrameRecord>& nav_records,
    int resolved_gps_week,
    int leap_seconds,
    const std::string& marker_comment) {
    if (resolved_gps_week <= 0) {
        return std::nullopt;
    }

    std::vector<const atom::GpsEphemeris1019*> unique_eph;
    std::set<std::tuple<std::uint8_t, std::uint8_t, long long>> seen;
    for (const auto& rec : nav_records) {
        if (!rec.gps_1019) continue;
        const auto& e = *rec.gps_1019;
        if ((resolved_gps_week % 1024) != static_cast<int>(e.week_mod1024)) continue;
        const auto key = std::make_tuple(e.prn, e.iode, static_cast<long long>(std::llround(e.toc_s)));
        if (seen.insert(key).second) {
            unique_eph.push_back(&e);
        }
    }

    if (unique_eph.empty()) {
        return std::nullopt;
    }

    std::ostringstream out;
    out << pad_header_line("     3.04           N: GNSS NAV DATA    G: GPS", "RINEX VERSION / TYPE");
    out << pad_header_line("gnss-lab 0.2.0      LABECO              UTC", "PGM / RUN BY / DATE");
    if (!marker_comment.empty()) {
        out << pad_header_line(marker_comment, "COMMENT");
    }
    if (leap_seconds > 0) {
        char ls_buf[32];
        std::snprintf(ls_buf, sizeof(ls_buf), "%6d", leap_seconds);
        out << pad_header_line(ls_buf, "LEAP SECONDS");
    }
    out << pad_header_line("", "END OF HEADER");

    for (const auto* e : unique_eph) {
        const auto cal = gps_week_toc_to_calendar(resolved_gps_week, e->toc_s);
        char hdr[32];
        std::snprintf(hdr, sizeof(hdr), "G%02u %04d %02u %02u %02d %02d %02d",
                      static_cast<unsigned>(e->prn),
                      cal.year, cal.month, cal.day,
                      cal.hour, cal.minute, cal.second);
        out << hdr << fmt_d19(e->af0_s) << fmt_d19(e->af1_s_s) << fmt_d19(e->af2_s_s2) << '\n';
        out << "    " << fmt_d19(static_cast<double>(e->iode)) << fmt_d19(e->crs_m)
            << fmt_d19(e->delta_n_rad_s) << fmt_d19(e->m0_rad) << '\n';
        out << "    " << fmt_d19(e->cuc_rad) << fmt_d19(e->ecc)
            << fmt_d19(e->cus_rad) << fmt_d19(e->sqrt_a_m05) << '\n';
        out << "    " << fmt_d19(e->toe_s) << fmt_d19(e->cic_rad)
            << fmt_d19(e->omega0_rad) << fmt_d19(e->cis_rad) << '\n';
        out << "    " << fmt_d19(e->i0_rad) << fmt_d19(e->crc_m)
            << fmt_d19(e->omega_rad) << fmt_d19(e->omega_dot_rad_s) << '\n';
        out << "    " << fmt_d19(e->idot_rad_s) << fmt_d19(static_cast<double>(e->code_on_l2))
            << fmt_d19(static_cast<double>(resolved_gps_week))
            << fmt_d19(e->l2_p_flag ? 1.0 : 0.0) << '\n';
        out << "    " << fmt_d19(static_cast<double>(e->sv_ura))
            << fmt_d19(static_cast<double>(e->sv_health))
            << fmt_d19(e->tgd_s) << fmt_d19(static_cast<double>(e->iodc)) << '\n';
        out << "    " << fmt_d19(e->toe_s)
            << fmt_d19(e->fit_interval_flag ? 1.0 : 0.0) << '\n';
    }

    return out.str();
}

}  // namespace gnss::rinex
