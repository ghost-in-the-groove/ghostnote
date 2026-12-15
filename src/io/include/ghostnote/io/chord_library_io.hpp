// SPDX-License-Identifier: AGPL-3.0-or-later
// JSON serialisation and atomic file persistence for personal chord libraries
// and favourite chords (Milestone 9E, CH-14).
#pragma once

#include <ghostnote/core/chord_library.hpp>

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace ghostnote::io {

inline constexpr int kChordLibraryFormatVersion = 1;

/// Serialises personal items and built-in favourite ids as versioned JSON.
[[nodiscard]] std::string serializeChordLibraryJson(const core::ChordLibrary& library);

/// Parses a versioned chord library JSON payload.
[[nodiscard]] std::expected<core::ChordLibrary, std::string>
parseChordLibraryJson(std::string_view jsonText, bool includeBuiltins = true);

/// Atomically writes `library` to `path` (creates parent directory if needed).
[[nodiscard]] std::expected<void, std::string> saveChordLibrary(const core::ChordLibrary& library,
                                                                const std::filesystem::path& path);

/// Loads a chord library from `path`, returning default items when `path` does not exist.
[[nodiscard]] std::expected<core::ChordLibrary, std::string>
loadChordLibrary(const std::filesystem::path& path, bool includeBuiltins = true);

} // namespace ghostnote::io
