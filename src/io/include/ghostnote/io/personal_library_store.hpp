// SPDX-License-Identifier: AGPL-3.0-or-later
// The files that hold a personal library (ADR-0459): personal tunings and the
// chord library are one JSON file each, song templates and rigs one file per
// entry. All are read and written here the same way: a bounded read, a
// version under kPersonalLibraryVersionKey, and a publication that puts the
// whole text on the disk before it takes the file's name. What could not be
// read is never written over.
#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::io {

/// The key under which every personal library file holds its format's version.
inline constexpr std::string_view kPersonalLibraryVersionKey = "formatVersion";

/// The largest personal library file read, in bytes: far above any real one.
inline constexpr std::size_t kMaxPersonalLibraryBytes = std::size_t{16} << 20U;

/// A personal library read from a file whose entries were not all taken.
/// An entry that could not be taken leaves the others loaded and gives a
/// line in `problems` ("Entry 3 ('Drop C'): ..."); a file that cannot be
/// read at all is an error instead. Either way the file is kept aside, with
/// keepUnreadableAside(), before the library is next written to it.
template <class Library>
struct PersonalLibraryLoad {
    Library library{};
    std::vector<std::string> problems{};
};

/// The whole text of the personal library file at `path`, read only when it
/// is at most kMaxPersonalLibraryBytes long; nullopt when there is no file.
[[nodiscard]] std::expected<std::optional<std::string>, std::string>
readPersonalLibraryFile(const std::filesystem::path& path);

/// Publishes `text` as the file at `path`, whole or not at all: makes the
/// folder, writes the text beside the file, waits until the system has put it
/// on the disk, then renames it over the file (io's atomic write).
[[nodiscard]] std::expected<void, std::string>
writePersonalLibraryFile(const std::filesystem::path& path, std::string_view text);

/// Moves a personal library file that could not be read to a free name beside
/// it (`<name>.unreadable`, then `<name>.unreadable-2`, ...), unchanged, so
/// that saving the library afresh never writes over it. Returns the new path,
/// or an empty path when `path` no longer exists. Never replaces a file.
[[nodiscard]] std::expected<std::filesystem::path, std::string>
keepUnreadableAside(const std::filesystem::path& path);

} // namespace ghostnote::io
