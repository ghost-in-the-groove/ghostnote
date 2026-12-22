// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::audio {

struct LibraryEntry {
    std::filesystem::path path;
    std::string_view format;
    bool sameName = false;
    std::string version{};
};

struct LibraryScan {
    std::vector<LibraryEntry> entries;
    std::vector<std::filesystem::path> sets;
    std::size_t unavailable = 0;
    bool truncated = false;
};

/// Recognise a GP instrument by extension without reading its contents.
[[nodiscard]] bool isGpBank(const std::filesystem::path& path);

/// Existing local installation roots, queried only on request.
[[nodiscard]] std::vector<std::filesystem::path> libraryRoots();

/// Worker-side directory listing only. A candidate has not been validated.
/// A Guitar Pro bank is opened only by explicit local instrument selection.
[[nodiscard]] LibraryScan scanLibraries(std::span<const std::filesystem::path> roots,
                                        const std::atomic<bool>* stop = nullptr);

} // namespace ghostnote::audio
