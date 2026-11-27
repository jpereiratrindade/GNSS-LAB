#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gnss::time {

struct LeapSecondEntry {
    std::string effective_utc_date;  // YYYY-MM-DD
    int gps_minus_utc_s = 0;
};

struct RolloverHypothesis {
    int rollover_cycles = 0;         // e.g., 2 * 1024 = 2048? Or week = mod1024 + k * 1024
    int absolute_gps_week = 0;
    std::string week_start_utc;      // Sunday of that GPS week (YYYY-MM-DD)
    std::string source;              // e.g., "target_date", "filename_plus_1024_weeks"
    int gps_minus_utc_s = 18;
    std::string leap_table_version = "IERS-Bulletin-C-2026";
};

struct FilenameDateInfo {
    std::string nominal_date;
    std::string plus_1024_weeks_date;
    int nominal_year = 0;
    int day_of_year = 0;
};

/// Returns the versioned GPS-UTC leap second table.
const std::vector<LeapSecondEntry>& leap_second_table();

/// Returns GPS - UTC (seconds) for a given UTC date (YYYY-MM-DD), or 0 before 1980-01-06.
int gps_minus_utc_seconds(const std::string& utc_date);

std::string format_date(std::chrono::sys_days d);
std::chrono::sys_days parse_date(const std::string& s);

/// Returns absolute GPS week number since 1980-01-06.
int absolute_gps_week(std::chrono::sys_days d);

/// Parses Ashtech G-file name like G0338A07.102 -> nominal 2007-04-12 and +1024 weeks 2026-11-26.
std::optional<FilenameDateInfo> parse_ashtech_filename_date(const std::string& filename);

/// Resolves candidate absolute GPS weeks for a modular week (0..1023) using independent date hypotheses.
std::vector<RolloverHypothesis> resolve_rollover_candidates(
    int week_mod1024,
    const std::string& target_date,
    const std::string& filename_plus_1024,
    const std::string& archive_plus_1024);

}  // namespace gnss::time
