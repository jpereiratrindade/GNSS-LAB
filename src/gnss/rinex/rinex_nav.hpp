#pragma once

#include "gnss/atom/atom.hpp"

#include <optional>
#include <string>
#include <vector>

namespace gnss::rinex {

/// Generates a RINEX 3.04 GPS Navigation file from decoded RTCM 1019 records,
/// using the resolved absolute GPS week (if available; otherwise omits file or uses nullopt).
std::optional<std::string> generate_rinex304_nav(
    const std::vector<atom::NavFrameRecord>& nav_records,
    int resolved_gps_week,
    int leap_seconds,
    const std::string& marker_comment);

}  // namespace gnss::rinex
