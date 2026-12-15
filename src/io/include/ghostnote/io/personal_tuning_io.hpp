// SPDX-License-Identifier: AGPL-3.0-or-later
// Versioned JSON storage for personal tuning presets (IT-09).
#pragma once

#include <ghostnote/core/personal_tuning.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace ghostnote::io {

/// Result of parsing or loading personal tuning presets.
struct PersonalTuningLoadResult {
    bool ok = false;
    core::PersonalTuningLibrary library{};
    std::string error{};
};

/// Result of writing personal tuning presets to disk.
struct PersonalTuningSaveResult {
    bool ok = false;
    std::string error{};
};

/// Encodes saved personal tuning presets into versioned JSON (`version: 1`).
[[nodiscard]] std::string serializePersonalTuningsJson(const core::PersonalTuningLibrary& library);

/// Parses personal tuning presets from JSON, rejecting corrupt or unsupported payloads.
[[nodiscard]] PersonalTuningLoadResult parsePersonalTuningsJson(std::string_view json);

/// Atomically writes `library` to `path` via temporaryBeside() and renameOver().
[[nodiscard]] PersonalTuningSaveResult
savePersonalTuningsFile(const std::filesystem::path& path,
                        const core::PersonalTuningLibrary& library);

/// Reads personal tuning presets from `path`; returns an empty library with
/// `ok = true` when the file does not exist yet.
[[nodiscard]] PersonalTuningLoadResult loadPersonalTuningsFile(const std::filesystem::path& path);

} // namespace ghostnote::io
