// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/ascii.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/preset_library.hpp>

#include "personal_library_json.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace detail {
// Written by CMake from assets/presets/*.ghostpreset (src/io/CMakeLists.txt).
struct EmbeddedPreset {
    std::string_view stem;
    const std::uint8_t* data;
    std::size_t size;
};
extern const EmbeddedPreset kEmbeddedPresets[];
extern const std::size_t kEmbeddedPresetCount;
} // namespace detail

namespace {

namespace fs = std::filesystem;

bool hasPresetExtension(const fs::path& path) {
    return core::asciiLower(files::utf8(path.extension())) == core::kPresetFileExtension;
}

// Ghostnote's presets, read from the program: "<kind>.<id>" or "chain.<id>".
std::vector<BuiltinPreset> readBuiltins() {
    std::vector<BuiltinPreset> presets;
    presets.reserve(detail::kEmbeddedPresetCount);
    for (std::size_t i = 0; i < detail::kEmbeddedPresetCount; ++i) {
        const detail::EmbeddedPreset& embedded = detail::kEmbeddedPresets[i];
        const std::size_t dot = embedded.stem.find('.');
        if (dot == std::string_view::npos) {
            continue;
        }
        auto read = readPresetFile(
            std::string_view(reinterpret_cast<const char*>(embedded.data), embedded.size));
        if (!read || read->leftOut) {
            continue;
        }
        presets.push_back(
            {.id = std::string(embedded.stem.substr(dot + 1)), .preset = std::move(read->preset)});
    }
    // One effect's by kind, then id; the chains' after them.
    std::ranges::sort(presets, [](const BuiltinPreset& a, const BuiltinPreset& b) {
        const auto ka = a.preset.kind();
        const auto kb = b.preset.kind();
        if (a.preset.chain != b.preset.chain) {
            return b.preset.chain;
        }
        if (ka != kb) {
            return ka < kb;
        }
        return a.id < b.id;
    });
    return presets;
}

} // namespace

std::span<const BuiltinPreset> builtinPresets() {
    static const std::vector<BuiltinPreset> presets = readBuiltins();
    return presets;
}

std::size_t builtinPresetFileCount() noexcept {
    return detail::kEmbeddedPresetCount;
}

const BuiltinPreset* findBuiltinPreset(std::optional<core::EffectKind> kind, std::string_view id) {
    for (const BuiltinPreset& builtin : builtinPresets()) {
        if (builtin.id == id && builtin.preset.kind() == kind && builtin.preset.chain == !kind) {
            return &builtin;
        }
    }
    return nullptr;
}

std::expected<std::vector<FolderPreset>, std::string> listPresetFolder(const fs::path& folder) {
    std::vector<FolderPreset> listed;
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        if (ec && ec != std::errc::no_such_file_or_directory && ec != std::errc::not_a_directory) {
            return std::unexpected(
                std::format("cannot list the presets' folder: {}", ec.message()));
        }
        return listed;
    }
    fs::directory_iterator it(folder, ec);
    if (ec) {
        return std::unexpected(std::format("cannot list the presets' folder: {}", ec.message()));
    }
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
        if (ec) {
            return std::unexpected(
                std::format("cannot list the presets' folder: {}", ec.message()));
        }
        const fs::directory_entry& entry = *it;
        std::error_code kindError;
        if (!entry.is_regular_file(kindError) || !hasPresetExtension(entry.path())) {
            continue;
        }
        FolderPreset preset{.file = files::utf8(entry.path().filename())};
        auto read = openPresetFile(entry.path());
        if (!read) {
            preset.problem = read.error().message;
            preset.kind = read.error().problem;
            preset.unreadable = true;
        } else {
            preset.preset = std::move(read->preset);
            for (const Loss& warning : read->warnings) {
                preset.problem += preset.problem.empty() ? "" : "; ";
                preset.problem += toString(warning);
            }
            preset.warnings = std::move(read->warnings);
        }
        listed.push_back(std::move(preset));
    }
    std::ranges::sort(listed, [](const FolderPreset& a, const FolderPreset& b) {
        const std::string la = core::asciiLower(a.file);
        const std::string lb = core::asciiLower(b.file);
        return la != lb ? la < lb : a.file < b.file;
    });
    return listed;
}

std::expected<std::string, std::string> savePresetInFolder(const fs::path& folder,
                                                           const core::PresetFile& preset,
                                                           const std::string* replace) {
    std::string file;
    if (replace != nullptr) {
        if (!detail::isPlainFileName(*replace) ||
            !hasPresetExtension(files::pathFromUtf8(*replace))) {
            return std::unexpected(std::format("not a preset file of the folder: {}", *replace));
        }
        file = *replace;
    } else {
        // A name is taken when any file of the folder has it in any ASCII
        // case, or when the file system finds a file by it: some ignore the
        // case of other letters too, by rules only they know.
        std::vector<std::string> names;
        std::error_code ec;
        if (fs::is_directory(folder, ec)) {
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                names.push_back(core::asciiLower(files::utf8(it->path().filename())));
            }
        }
        file = core::presetFileNameFor(preset.name, [&](std::string_view candidate) {
            return std::ranges::find(names, core::asciiLower(candidate)) != names.end() ||
                   fs::exists(folder / files::pathFromUtf8(candidate), ec);
        });
    }
    try {
        std::error_code ec;
        fs::create_directories(folder, ec);
        if (ec) {
            return std::unexpected(
                std::format("cannot make the presets' folder: {}", ec.message()));
        }
        savePresetFile(preset, folder / files::pathFromUtf8(file));
    } catch (const std::exception& failure) {
        return std::unexpected(std::format("cannot save the preset: {}", failure.what()));
    }
    return file;
}

std::vector<double> ownDefaultOf(std::span<const FolderPreset> presets, core::EffectKind kind) {
    for (const FolderPreset& file : presets) {
        if (file.unreadable || file.preset.kind() != kind ||
            std::ranges::find(file.preset.tags, std::string(core::kDefaultPresetTag)) ==
                file.preset.tags.end()) {
            continue;
        }
        const std::span<const double> values = core::presetValues(file.preset);
        if (values.size() != core::effectParameters(kind).size()) {
            continue;
        }
        return {values.begin(), values.end()};
    }
    return {};
}

std::expected<void, std::string> removePresetFromFolder(const fs::path& folder,
                                                        std::string_view file) {
    if (!detail::isPlainFileName(file) || !hasPresetExtension(files::pathFromUtf8(file))) {
        return std::unexpected(std::format("not a preset file of the folder: {}", file));
    }
    std::error_code ec;
    fs::remove(folder / files::pathFromUtf8(file), ec);
    if (ec) {
        return std::unexpected(std::format("cannot delete {}: {}", file, ec.message()));
    }
    return {};
}

} // namespace ghostnote::io
