// SPDX-License-Identifier: AGPL-3.0-or-later
// The personal tunings file (IT-09), a one-file personal library (ADR-0459).
#pragma once

#include <ghostnote/core/personal_tuning.hpp>
#include <ghostnote/io/personal_library_store.hpp>

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace ghostnote::io {

inline constexpr int kPersonalTuningsFormatVersion = 1;

/// Personal tunings read from a file, with a line for each entry not taken.
using PersonalTuningsLoad = PersonalLibraryLoad<core::PersonalTuningLibrary>;

/// The personal presets as JSON: `formatVersion` and the list `tunings`.
[[nodiscard]] std::string serializePersonalTuningsJson(const core::PersonalTuningLibrary& library);

/// Reads personal presets from JSON. A file that is not such JSON is an
/// error; an entry that cannot be taken is skipped and named in `problems`.
[[nodiscard]] std::expected<PersonalTuningsLoad, std::string>
parsePersonalTuningsJson(std::string_view json);

/// Publishes `library` at `path` (writePersonalLibraryFile()).
[[nodiscard]] std::expected<void, std::string>
savePersonalTuningsFile(const std::filesystem::path& path,
                        const core::PersonalTuningLibrary& library);

/// Reads the personal tunings at `path`; an empty library when there is no
/// file yet.
[[nodiscard]] std::expected<PersonalTuningsLoad, std::string>
loadPersonalTuningsFile(const std::filesystem::path& path);

} // namespace ghostnote::io
