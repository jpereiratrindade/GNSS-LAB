#pragma once

#include <filesystem>
#include <string>

namespace gnss::observations {

struct DecodeOptions {
    std::string run_id;
    std::string source_name;
    std::string source_sha256;
    std::string target_date;  // Optional YYYY-MM-DD hypothesis from audit.json
    std::string exec_id;      // Optional; auto-generated if empty
};

struct DecodeResult {
    std::string exec_id;
    std::filesystem::path output_dir;
    std::filesystem::path decode_json_path;
};

/// Decodes a raw ATOM binary file into versioned derived products under
/// <run_dir>/decoded/<exec_id>/ without modifying source.zip, raw/, or audit.json.
DecodeResult decode_raw_to_derived(const std::filesystem::path& run_dir,
                                   const std::filesystem::path& raw_file,
                                   const DecodeOptions& opts);

}  // namespace gnss::observations
