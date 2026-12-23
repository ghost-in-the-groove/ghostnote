// SPDX-License-Identifier: AGPL-3.0-or-later
// Where presets are (ADR-0413, section 7; ADR-0457): Ghostnote's own, preset
// files carried in the program, read once; and the player's own, the preset
// files of a folder of the settings folder, read when listed, saved and
// deleted one at a time. The files are the native format's preset files
// (native_format.hpp); what a preset is and does is core's (preset_file.hpp).
#pragma once

#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/io/result.hpp>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::io {

/// A preset that comes with Ghostnote.
struct BuiltinPreset {
    /// What `effect-preset` and `chain-preset` call it: its file's name in
    /// the program without its kind and its extension ("glue" for
    /// compressor.glue.ghostpreset, "clean-guitar" for chain.clean-guitar...).
    std::string id;
    core::PresetFile preset;
};

/// Ghostnote's preset files (assets/presets): each effect's by kind, then by
/// id, then the chains' by id. Read from the program the first time they
/// are asked for, on any thread, and kept; a file that cannot be read (the
/// tests see that none) is left out.
[[nodiscard]] std::span<const BuiltinPreset> builtinPresets();
/// How many preset files the program carries: builtinPresets() holds them all
/// when every one could be read.
[[nodiscard]] std::size_t builtinPresetFileCount() noexcept;

/// Ghostnote's preset of one effect of `kind` called `id`, or with no kind
/// its chain preset called `id`; none when there is none.
[[nodiscard]] const BuiltinPreset* findBuiltinPreset(std::optional<core::EffectKind> kind,
                                                     std::string_view id);

/// A preset file of the player's folder.
struct FolderPreset {
    /// The file's name in the folder, as UTF-8.
    std::string file;
    /// What it holds; empty (no name, no effect) when it could not be read.
    core::PresetFile preset{};
    /// Why it could not be read, or what was left out of it; empty when
    /// nothing was.
    std::string problem{};
    /// What was left out of a readable one, as facts.
    std::vector<Loss> warnings{};
    /// It could not be read at all.
    bool unreadable = false;
    /// What kind of problem keeps an unreadable one from being read.
    FormatProblem kind = FormatProblem::Damaged;
};

/// The preset files in `folder` (names ending in .ghostpreset, ASCII case
/// ignored), each read, in the order of their names (ASCII case ignored,
/// then exactly). A folder that does not exist is an empty list and is not
/// made. A file that cannot be read stays in the list with its reason. The
/// error is a folder that cannot be listed.
[[nodiscard]] std::expected<std::vector<FolderPreset>, std::string>
listPresetFolder(const std::filesystem::path& folder);

/// The player's own default for `kind` among `presets`: every value, in order,
/// of the first preset of theirs that opens, holds one effect of that kind and
/// is tagged core::kDefaultPresetTag. Empty for no such file (or one of
/// another number of values than the kind has).
[[nodiscard]] std::vector<double> ownDefaultOf(std::span<const FolderPreset> presets,
                                               core::EffectKind kind);

/// Writes `preset` into `folder` (made when it is missing) as a new file
/// named after it (core::presetFileNameFor(), a number added to keep it from
/// replacing another), or over `replace`, a file of the folder. Returns the
/// file's name; the error says why nothing was written.
[[nodiscard]] std::expected<std::string, std::string>
savePresetInFolder(const std::filesystem::path& folder, const core::PresetFile& preset,
                   const std::string* replace = nullptr);

/// Deletes preset file `file` of `folder`; one already gone is not an error.
[[nodiscard]] std::expected<void, std::string>
removePresetFromFolder(const std::filesystem::path& folder, std::string_view file);

} // namespace ghostnote::io
