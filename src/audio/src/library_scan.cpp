// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/library_scan.hpp>

#include <algorithm>
#include <cstdlib>
#include <set>
#include <string>
#include <system_error>

namespace ghostnote::audio {
namespace {
namespace fs = std::filesystem;
constexpr std::size_t kMaxEntries = 4096;
constexpr std::size_t kMaxVisits = 50000;
constexpr int kMaxDepth = 8;

std::string_view candidate(const fs::path& path) {
    auto ext = path.extension().native();
    for (auto& ch : ext) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<fs::path::value_type>(ch + ('a' - 'A'));
        }
    }
    if (ext == fs::path(".sf2").native()) {
        return "sf2";
    }
    if (ext == fs::path(".sf3").native()) {
        return "sf3";
    }
    if (ext == fs::path(".sfz").native()) {
        return "sfz";
    }
    if (ext == fs::path(".gp7bank").native()) {
        return "gp7bank";
    }
    return {};
}

} // namespace

std::vector<fs::path> libraryRoots() {
    std::vector<fs::path> roots;
    auto add = [&](const fs::path& path) {
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            roots.push_back(path);
        }
    };
#if defined(_WIN32)
    wchar_t* data = nullptr;
    if (_wdupenv_s(&data, nullptr, L"ProgramData") == 0 && data != nullptr) {
        const fs::path base(data);
        std::free(data);
        add(base / "Arobas Music/Soundbanks");
        add(base / "SoundFonts");
        add(base / "SFZ");
    }
#elif defined(__APPLE__)
    add("/Library/Application Support/Arobas Music/Soundbanks");
    add("/Library/Audio/Sounds/Banks");
#else
    add("/usr/share/sounds/sf2");
    add("/usr/share/sounds/sf3");
    add("/usr/share/sounds/sfz");
    add("/usr/share/soundfonts");
#endif
    return roots;
}

LibraryScan scanLibraries(std::span<const fs::path> roots, const std::atomic<bool>* stop) {
    const auto cancelled = [stop] {
        return stop && stop->load(std::memory_order_relaxed);
    };
    LibraryScan result;
    std::set<fs::path> seen;
    std::size_t visits = 0;
    for (const auto& root : roots) {
        if (cancelled()) {
            break;
        }
        std::error_code ec;
        const auto absolute = fs::absolute(root, ec).lexically_normal();
        if (ec || !fs::is_directory(fs::symlink_status(absolute, ec))) {
            ++result.unavailable;
            continue;
        }
        if (!seen.insert(absolute).second) {
            continue;
        }
        fs::recursive_directory_iterator it(absolute, ec);
        while (!ec && it != fs::recursive_directory_iterator{}) {
            if (++visits > kMaxVisits || result.entries.size() == kMaxEntries || cancelled()) {
                result.truncated = true;
                break;
            }
            const auto& path = it->path();
            const auto status = it->symlink_status(ec);
            if (ec || fs::is_symlink(status)) {
                it.disable_recursion_pending();
                if (ec) {
                    ++result.unavailable;
                    ec.clear();
                }
            } else if (fs::is_directory(status)) {
                if (it.depth() >= kMaxDepth) {
                    it.disable_recursion_pending();
                    result.truncated = true;
                } else if (!seen.insert(path).second) {
                    it.disable_recursion_pending();
                }
            } else if (fs::is_regular_file(status)) {
                const auto format = candidate(path);
                if (!format.empty()) {
                    result.entries.push_back({path, format});
                }
            }
            it.increment(ec);
        }
        if (ec) {
            ++result.unavailable;
        }
        if (visits > kMaxVisits || result.entries.size() == kMaxEntries) {
            result.truncated = true;
            break;
        }
    }
    std::ranges::sort(result.entries, {}, &LibraryEntry::path);
    return result;
}

} // namespace ghostnote::audio
