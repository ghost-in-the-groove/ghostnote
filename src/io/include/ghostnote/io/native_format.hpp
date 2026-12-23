// SPDX-License-Identifier: AGPL-3.0-or-later
// The native .ghost format (ADR-0006): a zip archive holding song.json and
// the files its rigs carry (ADR-0414); a rig's own file, .ghostrig; and a
// preset's, .ghostpreset (ADR-0457).
#pragma once

#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/result.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::io {

inline constexpr int kNativeFormatVersion = 1;
inline constexpr std::string_view kNativeMimeType = "application/vnd.ghostnote.song+zip";
inline constexpr std::string_view kNativeExtension = ".ghost";
/// A rig file (ADR-0414): the same archive holding rig.json and its assets.
inline constexpr std::string_view kRigMimeType = "application/vnd.ghostnote.rig+zip";
inline constexpr std::string_view kRigExtension = ".ghostrig";

/// The song as the song.json text of a native file (compact JSON).
[[nodiscard]] std::string songToJson(const core::Song& song);

/// Reads song.json text. Errors start with the JSON path of the problem when
/// there is one, e.g. "tracks[0].staves[0].clef: unknown clef: x". Rejects invalid JSON, a newer
/// formatVersion and any value the model does not accept; ignores keys it does not know.
[[nodiscard]] std::expected<core::Song, FormatError> songFromJson(std::string_view json);

/// Reads song.json text as songFromJson() does, with what this Ghostnote may not keep of it
/// (ADR-0139): a warning when a newer Ghostnote wrote it (its "generator", "Ghostnote X.Y.Z"),
/// since what that version added is not read and saving here leaves it out.
[[nodiscard]] std::expected<ImportResult, FormatError> readSongJson(std::string_view json);

/// The bytes of a native file: a zip archive with "mimetype", "song.json" and
/// each asset a block plays, once, as "assets/<hash>.<type>" (ADR-0414).
/// Reading checks each asset against its hash and the reader's budgets: one
/// that is missing, damaged, too large or does not match stays in its block
/// without its bytes (core::Asset::missing(), ADR-0447), with a warning, and
/// is written again as it was listed.
[[nodiscard]] std::vector<std::uint8_t> encodeNative(const core::Song& song);
[[nodiscard]] std::expected<core::Song, FormatError>
decodeNative(std::span<const std::uint8_t> bytes);
/// The song of a native file's bytes with readSongJson()'s warnings.
[[nodiscard]] std::expected<ImportResult, FormatError>
readNative(std::span<const std::uint8_t> bytes);

/// Writes a native file atomically: a temporary file next to `path`, then a
/// rename over it. Throws std::runtime_error on I/O failure (with the path)
/// and, writing nothing, for a song that is not well formed
/// (core::malformation()), which would not open again.
void saveNative(const core::Song& song, const std::filesystem::path& path);
[[nodiscard]] std::expected<core::Song, FormatError> loadNative(const std::filesystem::path& path);
/// A native file's song with readSongJson()'s warnings: what openFile() gives for a .ghost file.
[[nodiscard]] std::expected<ImportResult, FormatError>
openNative(const std::filesystem::path& path);

/// A rig read from a rig file, with warnings of what could not be kept of it
/// (an unknown kind of block) or is missing from it (a file that could not be
/// read, which stays in its block without its bytes, ADR-0447).
struct RigImport {
    core::Rig rig{};
    std::vector<std::string> warnings{};
    /// Whether something was left out on reading, so that writing the rig over
    /// its file would lose it. A missing file is not: it is written as it was.
    bool leftOut = false;
    /// The tags the file carries beside the rig, so that they travel with it
    /// (ADR-0441, section 4); none when it has none.
    core::RigTags tags{};
};

/// What the player's library of rigs keeps of a rig file without opening the
/// rig: its name and its tags. Only the file's rig.json is read, and only
/// its format, name and tags are checked; the rig is checked when it is opened.
struct RigFileSummary {
    std::string name;
    core::RigTags tags{};
};

/// The bytes of a rig file: "mimetype", "rig.json" (the rig as song.json
/// writes one, the assets it plays and the `tags`, written only when it has
/// some) and its assets, as a native file holds them. Throws
/// std::invalid_argument for a rig checkRig() refuses.
[[nodiscard]] std::vector<std::uint8_t> encodeRigFile(const core::Rig& rig,
                                                      const core::RigTags& tags = {});
[[nodiscard]] std::expected<RigImport, FormatError>
readRigFile(std::span<const std::uint8_t> bytes);
/// Writes a rig file atomically, as saveNative() does.
void saveRigFile(const core::Rig& rig, const std::filesystem::path& path,
                 const core::RigTags& tags = {});
/// The name and tags of a rig file's rig, without reading the rig.
[[nodiscard]] std::expected<RigFileSummary, FormatError>
readRigFileSummary(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::expected<RigFileSummary, FormatError>
readRigFileSummary(const std::filesystem::path& path);
[[nodiscard]] std::expected<RigImport, FormatError> openRigFile(const std::filesystem::path& path);

/// The largest preset file read: a chain of 16 equalisers with every band in
/// use takes about 60 KB.
inline constexpr std::size_t kMaxPresetFileBytes = 1024 * 1024;

/// A preset read from a preset file (ADR-0457), with warnings of what could
/// not be kept of it: an effect of a chain, or a parameter, this Ghostnote
/// does not know.
struct PresetImport {
    core::PresetFile preset{};
    std::vector<std::string> warnings{};
    /// Whether something was left out on reading, so that writing the preset
    /// over its file would lose it.
    bool leftOut = false;
};

/// A preset file's text: JSON, `"format": "ghostnote-preset"`, its name, its
/// tags when it has some, and its `"effect"` or its `"chain"`, each effect
/// written as song.json writes one of a chain (its kind, its parameters away
/// from their defaults, a chain's "bypassed"), with no identifier and no
/// changes. Throws std::invalid_argument for a preset checkPresetFile()
/// refuses.
[[nodiscard]] std::string encodePresetFile(const core::PresetFile& preset);
[[nodiscard]] std::expected<PresetImport, FormatError> readPresetFile(std::string_view json);
/// Writes a preset file atomically, as saveNative() does.
void savePresetFile(const core::PresetFile& preset, const std::filesystem::path& path);
[[nodiscard]] std::expected<PresetImport, FormatError>
openPresetFile(const std::filesystem::path& path);

} // namespace ghostnote::io
