// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::audio {

struct LibraryEntry {
    std::filesystem::path path;
    std::string_view format;
};

struct LibraryScan {
    std::vector<LibraryEntry> entries;
    std::size_t unavailable = 0;
    bool truncated = false;
};

/// Existing local installation roots, queried only on request.
[[nodiscard]] std::vector<std::filesystem::path> libraryRoots();

/// Worker-side directory listing only. A candidate has not been validated.
/// Guitar Pro banks are listed for identification only and never opened.
[[nodiscard]] LibraryScan scanLibraries(std::span<const std::filesystem::path> roots,
                                        const std::atomic<bool>* stop = nullptr);

} // namespace ghostnote::audio
