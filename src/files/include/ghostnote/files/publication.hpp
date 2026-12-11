// SPDX-License-Identifier: AGPL-3.0-or-later
// A file written under a temporary name, then published over its target
// (ADR-0391).
#pragma once

#include <filesystem>
#include <string_view>
#include <system_error>

namespace ghostnote::files {

/// A name for a temporary file beside `target`: the target's name, a tag no
/// other thread or process uses at the same time, then `suffix`
/// ("song.wav" gives "song.wav.<process>-<n>.part" for ".part"). When that
/// would make the name too long, the tag follows a short shared prefix instead.
/// Writing there and calling renameOver() publishes the file whole or not at all.
[[nodiscard]] std::filesystem::path temporaryBeside(const std::filesystem::path& target,
                                                    std::string_view suffix);

/// Renames `from` over `to`, replacing it. On Windows a file being replaced,
/// or held open without leave to be deleted (another writer renaming onto it
/// at the same moment, a virus scanner, a player), refuses the rename for a
/// moment: it is tried again for up to two seconds before giving up.
/// Elsewhere the folder is synced after, so that the rename survives a power
/// cut where the file system allows it. Returns the last error, or none.
[[nodiscard]] std::error_code renameOver(const std::filesystem::path& from,
                                         const std::filesystem::path& to);

} // namespace ghostnote::files
