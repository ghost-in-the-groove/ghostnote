// SPDX-License-Identifier: AGPL-3.0-or-later
// Files that hold a personal library (tunings, chords, templates, rigs).
#pragma once

#include <expected>
#include <filesystem>
#include <string>

namespace ghostnote::io {

/// Moves a personal library file that could not be read to a free name beside
/// it (`<name>.unreadable`, then `<name>.unreadable-2`, ...), unchanged, so
/// that saving the library afresh never writes over it. Returns the new path,
/// or an empty path when `path` no longer exists. Never replaces a file.
[[nodiscard]] std::expected<std::filesystem::path, std::string>
keepUnreadableAside(const std::filesystem::path& path);

} // namespace ghostnote::io
