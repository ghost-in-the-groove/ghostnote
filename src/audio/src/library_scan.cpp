// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/library_scan.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace ghostnote::audio {
namespace {
namespace fs = std::filesystem;
constexpr std::size_t kMaxEntries = 4096;
constexpr std::size_t kMaxVisits = 50000;
constexpr int kMaxDepth = 8;
constexpr auto kStandard = "com.arobas-music.soundbank.standard";

#if defined(_WIN32)
fs::path programData() {
    wchar_t* data = nullptr;
    if (_wdupenv_s(&data, nullptr, L"ProgramData") != 0 || data == nullptr) {
        return {};
    }
    const fs::path base(data);
    std::free(data);
    return base.is_absolute() ? base : fs::path{};
}

std::string installedVersion() {
    constexpr auto key =
        LR"(Software\Microsoft\Windows\CurrentVersion\Uninstall\com.arobas-music.soundbank.standard_is1)";
    std::array<wchar_t, 64> value{};
    DWORD size = static_cast<DWORD>(sizeof(value));
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"DisplayVersion", RRF_RT_REG_SZ, nullptr,
                     value.data(), &size) != ERROR_SUCCESS) {
        return {};
    }
    std::string version;
    for (const wchar_t ch : value) {
        if (ch == 0) {
            break;
        }
        if ((ch < L'0' || ch > L'9') && ch != L'-' && ch != L'.') {
            return {};
        }
        version += static_cast<char>(ch);
    }
    return version;
}
#endif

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
    if (ext == fs::path(".json").native() && path.parent_path().filename() == "sets" &&
        path.parent_path().parent_path().filename() == kStandard) {
        return "set";
    }
    return {};
}

} // namespace

bool isGpBank(const fs::path& path) {
    return candidate(path) == "gp7bank";
}

std::vector<fs::path> libraryRoots() {
    std::vector<fs::path> roots;
    auto add = [&](const fs::path& path) {
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            roots.push_back(path);
        }
    };
#if defined(_WIN32)
    if (const auto base = programData(); !base.empty()) {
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
            if (++visits > kMaxVisits ||
                result.entries.size() + result.sets.size() == kMaxEntries || cancelled()) {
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
                } else if (const fs::directory_iterator folder(path, ec); ec) {
                    // One that cannot be read is skipped alone: going into it
                    // would end the whole iteration.
                    it.disable_recursion_pending();
                    ++result.unavailable;
                    ec.clear();
                }
            } else if (fs::is_regular_file(status)) {
                const auto format = candidate(path);
                if (format == "set") {
                    result.sets.push_back(path);
                } else if (!format.empty()) {
                    result.entries.push_back({path, format});
                }
            }
            it.increment(ec);
        }
        if (ec) {
            ++result.unavailable;
        }
        if (visits > kMaxVisits || result.entries.size() + result.sets.size() == kMaxEntries) {
            result.truncated = true;
            break;
        }
    }
    std::ranges::sort(result.entries, {}, &LibraryEntry::path);
    std::ranges::sort(result.sets);
    std::map<fs::path, LibraryEntry*> byName;
#if defined(_WIN32)
    const auto base = programData();
    const auto banks = base / "Arobas Music/Soundbanks" / kStandard / "banks";
    std::optional<std::string> version;
#endif
    for (auto& entry : result.entries) {
        const auto [it, inserted] = byName.emplace(entry.path.filename(), &entry);
        if (!inserted) {
            it->second->sameName = true;
            entry.sameName = true;
        }
#if defined(_WIN32)
        if (!base.empty() && entry.format == "gp7bank" && entry.path.parent_path() == banks) {
            if (!version) {
                version = installedVersion();
            }
            entry.version = *version;
        }
#endif
    }
    return result;
}

} // namespace ghostnote::audio
