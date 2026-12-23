// SPDX-License-Identifier: AGPL-3.0-or-later
// Versioned JSON persistence and atomic directory management for personal song
// templates (Milestone 9D, IT-12, ADR-0439).
#pragma once

#include <ghostnote/core/song_template.hpp>
#include <ghostnote/io/loss.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::io {

/// File extension used for persisted personal song templates.
inline constexpr std::string_view kSongTemplateExtension = ".ghosttemplate";

/// Classification of a file-level problem encountered while reading or loading
/// personal templates.
enum class TemplateFileProblemKind : std::uint8_t {
    None,
    UnsupportedVersion,
    DamagedData,
    IoError,
};

/// Structured report for a personal template file that failed to load without
/// blocking other templates in the same directory.
struct TemplateFileProblem {
    std::filesystem::path path{};
    std::string fileName{};
    TemplateFileProblemKind kind = TemplateFileProblemKind::None;
    std::string message{};

    friend bool operator==(const TemplateFileProblem&, const TemplateFileProblem&) = default;
};

/// A successfully loaded personal template together with any non-fatal
/// warnings (such as missing optional sounds).
struct PersonalTemplateFileEntry {
    std::filesystem::path path{};
    core::SongTemplate tmpl{};
    std::vector<Loss> warnings{};

    friend bool operator==(const PersonalTemplateFileEntry&,
                           const PersonalTemplateFileEntry&) = default;
};

/// Result of scanning a directory of personal `.ghosttemplate` files.
struct PersonalTemplateDirectoryLoad {
    bool ok = false;
    std::vector<PersonalTemplateFileEntry> templates{};
    std::vector<TemplateFileProblem> problems{};
    std::string error{};
};

/// Result of atomically writing a personal template file.
struct PersonalTemplateSaveResult {
    bool ok = false;
    std::filesystem::path path{};
    std::string error{};
};

/// Optional atomic write callback for testing interrupted/failed writes.
using AtomicTemplateWriter =
    std::function<void(const std::filesystem::path& path, std::string_view payload)>;

/// Returns the canonical file path `<directory>/<id>.ghosttemplate`.
[[nodiscard]] std::filesystem::path personalTemplateFilePath(const std::filesystem::path& directory,
                                                             std::string_view id);

/// Serializes `tmpl` to versioned JSON text (`formatVersion: 1`).
[[nodiscard]] std::string serializeSongTemplateJson(const core::SongTemplate& tmpl);

/// Parses a personal song template from JSON, classifying unsupported versions
/// and damaged payloads while preserving missing-sound and import warnings.
[[nodiscard]] std::expected<PersonalTemplateFileEntry, TemplateFileProblem>
parseSongTemplateJson(std::string_view json);

/// Atomically writes `tmpl` to `path`, preserving any existing file at `path`
/// on validation or I/O failure.
[[nodiscard]] PersonalTemplateSaveResult savePersonalTemplateFile(const std::filesystem::path& path,
                                                                  const core::SongTemplate& tmpl);

/// Overload accepting a custom atomic writer (for deterministic fault-injection
/// tests).
[[nodiscard]] PersonalTemplateSaveResult
savePersonalTemplateFile(const std::filesystem::path& path, const core::SongTemplate& tmpl,
                         const AtomicTemplateWriter& writer);

/// Reads and validates a single `.ghosttemplate` file from disk.
[[nodiscard]] std::expected<PersonalTemplateFileEntry, TemplateFileProblem>
loadPersonalTemplateFile(const std::filesystem::path& path);

/// Loads every `.ghosttemplate` file in `directory`. A non-existent directory
/// yields an empty result with `ok = true`. Unsupported or damaged files are
/// reported in `problems` without blocking valid templates.
[[nodiscard]] PersonalTemplateDirectoryLoad
loadPersonalTemplatesDirectory(const std::filesystem::path& directory);

/// Deletes a personal template file (a missing file is not an error).
[[nodiscard]] std::expected<void, std::string>
removePersonalTemplateFile(const std::filesystem::path& path);

} // namespace ghostnote::io
