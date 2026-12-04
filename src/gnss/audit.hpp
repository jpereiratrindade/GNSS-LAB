#pragma once

#include "gnss/os_identity.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace gnss {

/// Audits a ZIP archive into <root>/<id>/ with source.zip, raw/<sha256>, points.csv,
/// points.geojson, and audit.json. Preserves Patch 001 schema and adds inventory guards.
std::string audit_zip(std::string_view data,
                      const std::filesystem::path& root,
                      const std::string& date,
                      const std::string& role,
                      const identity::OsIdentity* actor = nullptr);

/// Marks an existing audit run as archived in <run_dir>/meta.json without deleting originals.
void archive_run(const std::filesystem::path& run_dir,
                 const std::string& reason,
                 const identity::OsIdentity* actor = nullptr);

}  // namespace gnss
