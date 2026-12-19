// SPDX-License-Identifier: AGPL-3.0-or-later
// The chord library file (Milestone 9E, CH-14): personal chords and the
// built-in chords marked favourite, a one-file personal library (ADR-0459).
#pragma once

#include <ghostnote/core/chord_library.hpp>
#include <ghostnote/io/personal_library_store.hpp>

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace ghostnote::io {

inline constexpr int kChordLibraryFormatVersion = 1;

/// A chord library read from a file, with a line for each entry not taken.
using ChordLibraryLoad = PersonalLibraryLoad<core::ChordLibrary>;

/// Personal items and built-in favourite ids as JSON: `formatVersion`,
/// `builtinFavourites` and the list `items`.
[[nodiscard]] std::string serializeChordLibraryJson(const core::ChordLibrary& library);

/// Reads a chord library from JSON. A file that is not such JSON is an
/// error; an item that cannot be taken is skipped and named in `problems`.
[[nodiscard]] std::expected<ChordLibraryLoad, std::string>
parseChordLibraryJson(std::string_view jsonText, bool includeBuiltins = true);

/// Publishes `library` at `path` (writePersonalLibraryFile()).
[[nodiscard]] std::expected<void, std::string> saveChordLibrary(const core::ChordLibrary& library,
                                                                const std::filesystem::path& path);

/// Reads the chord library at `path`; the built-ins alone when there is no
/// file yet.
[[nodiscard]] std::expected<ChordLibraryLoad, std::string>
loadChordLibrary(const std::filesystem::path& path, bool includeBuiltins = true);

} // namespace ghostnote::io
