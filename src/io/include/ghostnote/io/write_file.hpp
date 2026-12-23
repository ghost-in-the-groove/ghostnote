// SPDX-License-Identifier: AGPL-3.0-or-later
// A file another module made, written as the files of this one are.
#pragma once

#include <filesystem>
#include <string_view>

namespace ghostnote::io {

/// Writes `content` to `path` atomically, as saveNative() writes a song: the
/// file there is left as it was unless the whole of it is written. Throws
/// std::runtime_error with the path.
void writeFile(const std::filesystem::path& path, std::string_view content);

} // namespace ghostnote::io
