// SPDX-License-Identifier: AGPL-3.0-or-later
// The rigs that come with Ghostnote (ADR-0437): clean, crunch, lead, metal,
// bass and acoustic, built on its own amp and the cabinets that come with it
// (ADR-0436), each with macros for gain, tone, ambience and level, and a
// snapshot or two. They live in the program: loading one into a track copies
// the rig, and the cabinets it plays are named, not carried.
#pragma once

#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace ghostnote::core {

/// The style a rig is for, one of the closed list the rig browser filters by
/// (ADR-0441, section 4).
enum class RigStyle : std::uint8_t { Clean, Crunch, Lead, Metal, Bass, Acoustic };
template <>
struct EnumNames<RigStyle> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"clean", "crunch", "lead", "metal", "bass", "acoustic"});
};
static_assert(namesEnd(RigStyle::Acoustic));

/// How much gain a rig plays with, the other tag the rig browser filters by.
enum class RigGain : std::uint8_t { Low, Medium, High };
template <>
struct EnumNames<RigGain> {
    static constexpr auto kNames = std::to_array<std::string_view>({"low", "medium", "high"});
};
static_assert(namesEnd(RigGain::High));

/// One rig that comes with the program.
struct BuiltinRig {
    /// How the command line names it: "crunch".
    std::string_view name;
    /// What the app calls it: "Crunch".
    std::string_view title;
    /// A line on how it sounds.
    std::string_view description;
    /// Its tags: the style it is for and the gain it plays with.
    RigStyle style;
    RigGain gain;
    /// The rig; its identifier is 0 until a track takes it.
    Rig rig;
};

/// The rigs, in the order they are listed.
[[nodiscard]] std::span<const BuiltinRig> builtinRigs();

/// The place in builtinRigs() of the rig called `name`.
[[nodiscard]] std::optional<std::size_t> findBuiltinRig(std::string_view name);

/// The macro slots every built-in rig uses.
inline constexpr std::uint8_t kRigMacroGain = 0;
inline constexpr std::uint8_t kRigMacroTone = 1;
inline constexpr std::uint8_t kRigMacroAmbience = 2;
inline constexpr std::uint8_t kRigMacroLevel = 3;

} // namespace ghostnote::core
