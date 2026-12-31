// SPDX-License-Identifier: AGPL-3.0-or-later
// The cabinets that come with Ghostnote (ADR-0436): impulse responses, some
// designed by tools/make_cabinets.py and some measured by others (ADR-0521).
// They live in the program, so a song that plays one names it and does not
// carry its bytes.
#pragma once

#include <ghostnote/core/asset.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace ghostnote::core {

/// One cabinet that comes with the program.
struct BuiltinCabinet {
    /// How a song and the command line name it: "1x12-closed".
    std::string_view name;
    /// What the app calls it: "1x12 closed".
    std::string_view title;
    /// A line on how it sounds.
    std::string_view description;
    /// Who made it, under which licence.
    std::string_view author;
    std::string_view licence;
    /// Its file, a mono 24-bit WAV.
    std::span<const std::uint8_t> wav;

    /// Whether filters made it, and no microphone measured it.
    [[nodiscard]] bool designed() const noexcept { return author == "Ghostnote contributors"; }
};

/// The cabinets, in the order they are listed.
[[nodiscard]] std::span<const BuiltinCabinet> builtinCabinets() noexcept;

/// The place in builtinCabinets() of the cabinet called `name`.
[[nodiscard]] std::optional<std::size_t> findBuiltinCabinet(std::string_view name) noexcept;

/// The asset of cabinet `index` of builtinCabinets(): its bytes, a kind of
/// impulse response, the file type "wav", the cabinet's title as its name, its
/// author and its licence. Made once and shared. Throws std::out_of_range for a place past the
/// list.
[[nodiscard]] std::shared_ptr<const Asset> builtinCabinetAsset(std::size_t index);

/// The asset of the built-in cabinet with this hash, or null: how a file that
/// is missing from a song is known to be one of the program's (ADR-0447).
[[nodiscard]] std::shared_ptr<const Asset> builtinCabinetWithHash(const Sha256& hash);

/// The built-in cabinet whose bytes `asset` holds, with what it says about
/// itself as the program says it (a player's copy of a response under another
/// name is theirs, and carried), or nothing.
[[nodiscard]] std::optional<std::size_t> builtinCabinetOf(const Asset& asset) noexcept;

} // namespace ghostnote::core
