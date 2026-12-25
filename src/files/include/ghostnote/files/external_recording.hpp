// SPDX-License-Identifier: AGPL-3.0-or-later
// The recording an imported score links to, by a path of the system it was
// written on, found on this one (ADR-0381, ADR-0385).
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ghostnote::files {

/// Returns the filename component of `rawPath`, recognizing both `/` and `\`
/// separators and stripping a leading Windows `X:` drive prefix on every OS.
[[nodiscard]] std::string_view crossPlatformBasename(std::string_view rawPath) noexcept;

/// Cross-platform inspection of an external recording path (such as a Guitar
/// Pro `<OriginalFilePath>`), normalizing `\` to `/` and recognizing `X:`
/// drive prefixes on every OS.
struct ExternalRecordingPath {
    std::filesystem::path portablePath{};
    bool relative = false;
    bool explicitFolder = false;
    std::string basename{};

    friend bool operator==(const ExternalRecordingPath&, const ExternalRecordingPath&) = default;
};

/// Inspects `rawPath` for cross-platform path resolution and relocation.
[[nodiscard]] ExternalRecordingPath parseExternalRecordingPath(std::string_view rawPath);

/// Resolves an external recording path from an imported score:
/// 1. Normalizes `\` to `/` and checks `baseDir / portablePath` when `relative`
///    (neither rooted nor `X:` drive-prefixed), or `portablePath` directly.
/// 2. Unless `explicitFolder` is true (a relative path with a parent folder),
///    searches `searchDirs` for the cross-platform basename of `originalPath`
///    and then `suggestedFilename` (excluding `"recording.audio"`).
/// Never throws filesystem exceptions.
[[nodiscard]] std::optional<std::filesystem::path>
findExternalRecordingFile(std::string_view originalPath, std::string_view suggestedFilename,
                          const std::filesystem::path& baseDir,
                          std::span<const std::filesystem::path> searchDirs);

} // namespace ghostnote::files
