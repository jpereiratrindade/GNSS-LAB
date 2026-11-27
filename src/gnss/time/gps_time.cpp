#include "gnss/time/gps_time.hpp"

#include <iomanip>
#include <regex>
#include <sstream>
#include <stdexcept>

namespace gnss::time {
namespace {

constexpr std::chrono::sys_days kGpsEpoch{std::chrono::year{1980} / 1 / 6};

}  // namespace

const std::vector<LeapSecondEntry>& leap_second_table() {
    static const std::vector<LeapSecondEntry> kTable = {
        {"1980-01-06", 0},  {"1981-07-01", 1},  {"1982-07-01", 2},
        {"1983-07-01", 3},  {"1985-07-01", 4},  {"1988-01-01", 5},
        {"1990-01-01", 6},  {"1991-01-01", 7},  {"1992-07-01", 8},
        {"1993-07-01", 9},  {"1994-07-01", 10}, {"1996-01-01", 11},
        {"1997-07-01", 12}, {"1999-01-01", 13}, {"2006-01-01", 14},
        {"2009-01-01", 15}, {"2012-07-01", 16}, {"2015-07-01", 17},
        {"2017-01-01", 18},
    };
    return kTable;
}

int gps_minus_utc_seconds(const std::string& utc_date) {
    int current = 0;
    for (const auto& entry : leap_second_table()) {
        if (utc_date >= entry.effective_utc_date) {
            current = entry.gps_minus_utc_s;
        }
    }
    return current;
}

std::string format_date(std::chrono::sys_days d) {
    const std::chrono::year_month_day ymd{d};
    std::ostringstream o;
    o << static_cast<int>(ymd.year()) << '-'
      << std::setw(2) << std::setfill('0') << static_cast<unsigned>(ymd.month()) << '-'
      << std::setw(2) << std::setfill('0') << static_cast<unsigned>(ymd.day());
    return o.str();
}

std::chrono::sys_days parse_date(const std::string& s) {
    static const std::regex kDateRe("[0-9]{4}-[0-9]{2}-[0-9]{2}");
    if (!std::regex_match(s, kDateRe)) {
        throw std::runtime_error("Data: AAAA-MM-DD");
    }
    const std::chrono::year_month_day d{
        std::chrono::year{std::stoi(s.substr(0, 4))},
        std::chrono::month{static_cast<unsigned>(std::stoi(s.substr(5, 2)))},
        std::chrono::day{static_cast<unsigned>(std::stoi(s.substr(8, 2)))}};
    if (!d.ok() || static_cast<int>(d.year()) < 1980) {
        throw std::runtime_error("Data invalida");
    }
    const std::chrono::sys_days sd{d};
    if (sd < kGpsEpoch) {
        throw std::runtime_error("Data anterior a epoca GPS (1980-01-06)");
    }
    return sd;
}

int absolute_gps_week(std::chrono::sys_days d) {
    return static_cast<int>((d - kGpsEpoch).count() / 7);
}

std::optional<FilenameDateInfo> parse_ashtech_filename_date(const std::string& filename) {
    static const std::regex kGFileRe("G[0-9A-Z]{5}[0-9]{2}\\.[0-9]{3}", std::regex::icase);
    if (!std::regex_match(filename, kGFileRe)) {
        return std::nullopt;
    }
    const int y = 2000 + std::stoi(filename.substr(6, 2));
    const int doy = std::stoi(filename.substr(9, 3));
    if (doy <= 0) {
        return std::nullopt;
    }
    const auto d = std::chrono::sys_days{std::chrono::year{y} / 1 / 1} + std::chrono::days{doy - 1};
    if (static_cast<int>(std::chrono::year_month_day{d}.year()) != y) {
        return std::nullopt;
    }
    FilenameDateInfo info;
    info.nominal_year = y;
    info.day_of_year = doy;
    info.nominal_date = format_date(d);
    info.plus_1024_weeks_date = format_date(d + std::chrono::weeks{1024});
    return info;
}

std::vector<RolloverHypothesis> resolve_rollover_candidates(
    int week_mod1024,
    const std::string& target_date,
    const std::string& filename_plus_1024,
    const std::string& archive_plus_1024) {
    std::vector<RolloverHypothesis> out;
    if (week_mod1024 < 0 || week_mod1024 >= 1024) {
        return out;
    }

    auto try_add = [&](const std::string& date_str, const std::string& source) {
        if (date_str.empty()) {
            return;
        }
        try {
            const auto sd = parse_date(date_str);
            const int abs_week = absolute_gps_week(sd);
            if ((abs_week % 1024) != week_mod1024) {
                return;
            }
            for (const auto& existing : out) {
                if (existing.absolute_gps_week == abs_week) {
                    return;
                }
            }
            RolloverHypothesis h;
            h.rollover_cycles = abs_week / 1024;
            h.absolute_gps_week = abs_week;
            h.week_start_utc = format_date(kGpsEpoch + std::chrono::weeks{abs_week});
            h.source = source;
            h.gps_minus_utc_s = gps_minus_utc_seconds(date_str);
            out.push_back(std::move(h));
        } catch (...) {
        }
    };

    try_add(target_date, "target_date_hipotese_operador");
    try_add(filename_plus_1024, "filename_plus_1024_weeks");
    try_add(archive_plus_1024, "archive_plus_1024_weeks");
    return out;
}

}  // namespace gnss::time
