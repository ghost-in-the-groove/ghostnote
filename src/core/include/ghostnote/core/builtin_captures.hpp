// SPDX-License-Identifier: AGPL-3.0-or-later
// The captures that come with Ghostnote (ADR-0521), and what is asked of any
// file that comes with it, a capture or a cabinet (ADR-0436): a song that plays
// one names it and does not carry its bytes. The captures are files beside the
// programs, read when a block plays one: together they are ten times what the
// programs' cabinets are.
#pragma once

#include <ghostnote/core/asset.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

namespace ghostnote::core {

/// One capture that comes with the program.
struct BuiltinCapture {
    /// How a song and the command line name it, and its file: "british-lead".
    /// No cabinet has the same.
    std::string_view name;
    /// What the app calls it: "British Lead".
    std::string_view title;
    /// A line on what it is and how it sounds.
    std::string_view description;
    /// Who made it, under which licence (THIRD_PARTY_NOTICES.md has the rest).
    std::string_view author;
    std::string_view licence;
    /// The SHA-256 of its file, in hexadecimal: the file never changes once
    /// released, as songs know it by this.
    std::string_view hash;
    /// A pedal's, that goes before an amplifier; else an amplifier's.
    bool pedal = false;
};

/// The captures, in the order they are listed.
[[nodiscard]] std::span<const BuiltinCapture> builtinCaptures() noexcept;

/// Where their files are. Said once, as the program starts and before any song
/// is read; until then none is found.
void setBuiltinCaptureFolder(std::filesystem::path folder);

/// The asset of capture `index` of builtinCaptures(), its title as its name;
/// read from its file and shared while anything holds it. Missing
/// (Asset::missing()) when the file is not there or not the one it was. Throws
/// std::out_of_range for a place past the list.
[[nodiscard]] std::shared_ptr<const Asset> builtinCaptureAsset(std::size_t index);

/// The capture or cabinet that comes with the program under `name`, or null.
[[nodiscard]] std::shared_ptr<const Asset> builtinFile(std::string_view name);

/// The one with this hash, or null, also when its file is not there: how a file
/// missing from a song is known to be one of the program's (ADR-0447).
[[nodiscard]] std::shared_ptr<const Asset> builtinFileWithHash(const Sha256& hash);

/// The capture `asset` is, by the same rule as builtinNameOf(), or null.
[[nodiscard]] const BuiltinCapture* builtinCaptureOf(const Asset& asset);

/// The name of the capture or cabinet `asset` is, with what it says about
/// itself as the program says it (a player's copy under another name is theirs,
/// and carried); empty for a file that does not come with the program.
[[nodiscard]] std::string_view builtinNameOf(const Asset& asset);

} // namespace ghostnote::core
