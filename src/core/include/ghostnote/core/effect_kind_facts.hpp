// SPDX-License-Identifier: AGPL-3.0-or-later
// What each kind of effect is, said once (ADR-0466): where its blocks may
// stand, what they do to the width of the sound, whether they route it, are
// made at the source or stand at a rig's input. A new EffectKind fails to
// compile until it has its row here; the rules that vary by kind (onlyInRig(),
// the rig's width turns, the strip's sections) read the row and keep no list of
// their own, and one test walks every kind against the other tables.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace ghostnote::core {

/// What a block of a kind does to the width of the frames it gets
/// (ADR-0410, section 4): fixed by kind, never by a value, so that a knob
/// never changes the rig's structure.
enum class KindWidth : std::uint8_t {
    Either,   ///< runs at the width it gets
    TwoSides, ///< makes two sides of one: from it on, the rig is stereo
    Mono,     ///< runs in mono: two sides reaching it are summed first
};

/// Where a kind's blocks may stand (ADR-0410, section 2).
enum class Placement : std::uint8_t {
    ChainAndRig, ///< in a track's or a bus's chain, and in a rig
    RigOnly,     ///< only in a rig: it needs a file, a cable or the track's notes
};

/// The facts about one kind of effect that do not depend on its values.
struct EffectKindFacts {
    EffectKind kind = EffectKind::Utility; ///< the row's own kind: checked against its place
    Placement placement = Placement::ChainAndRig;
    KindWidth width = KindWidth::Either;
    /// Its block sends the sound along several cables (a split, a mix): it
    /// has no values a lane can move and cannot be switched off.
    bool routes = false;
    /// Made at the source, from the track's notes rather than from its sound
    /// (an octaver, a whammy pedal): it stands at a rig's input.
    bool madeAtSource = false;
    /// Stands at a rig's input, before every other block: what is made at the
    /// source, and a gate, which listens to the notes.
    bool atRigInput = false;
};

namespace detail {

using enum EffectKind;
using enum Placement;

// The widths, and why: a phaser and a tremolo are pedals one guitar goes through,
// but a stereo input is kept stereo, their sides swung out of step by their
// width (ADR-0426), while a chorus and a flanger make two sides of one; a
// rotary speaker's two mics make two sides of one; a volume pedal and a wah
// take mono or stereo as they come; what is made at the source passes the
// sound as it comes; the drives, the amp, the cabinet, captures and gates run
// in mono.
inline constexpr std::array<EffectKindFacts, kEnumCount<EffectKind>> kEffectKindFacts{{
    {.kind = Utility,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Equalizer,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Compressor,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Saturation,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Reverb,
     .placement = ChainAndRig,
     .width = KindWidth::TwoSides,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Delay,
     .placement = ChainAndRig,
     .width = KindWidth::TwoSides,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = TransientShaper,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Limiter,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Multiband,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Overdrive,
     .placement = ChainAndRig,
     .width = KindWidth::Mono,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Distortion,
     .placement = ChainAndRig,
     .width = KindWidth::Mono,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Fuzz,
     .placement = ChainAndRig,
     .width = KindWidth::Mono,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    // It plays the files its block carries.
    {.kind = Cabinet,
     .placement = RigOnly,
     .width = KindWidth::Mono,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Amp,
     .placement = ChainAndRig,
     .width = KindWidth::Mono,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    // Two outputs, both the whole sound or a part of it.
    {.kind = Split,
     .placement = RigOnly,
     .width = KindWidth::Either,
     .routes = true,
     .madeAtSource = false,
     .atRigInput = false},
    // Several inputs made one stereo output.
    {.kind = Mix,
     .placement = RigOnly,
     .width = KindWidth::TwoSides,
     .routes = true,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Chorus,
     .placement = ChainAndRig,
     .width = KindWidth::TwoSides,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Flanger,
     .placement = ChainAndRig,
     .width = KindWidth::TwoSides,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Phaser,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Tremolo,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    // It plays the file its block carries.
    {.kind = Capture,
     .placement = RigOnly,
     .width = KindWidth::Mono,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    // Keyed by the track's notes, or by a threshold on the level.
    {.kind = Gate,
     .placement = RigOnly,
     .width = KindWidth::Mono,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = true},
    {.kind = Rotary,
     .placement = ChainAndRig,
     .width = KindWidth::TwoSides,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Wah,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Volume,
     .placement = ChainAndRig,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = false,
     .atRigInput = false},
    {.kind = Octaver,
     .placement = RigOnly,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = true,
     .atRigInput = true},
    {.kind = Whammy,
     .placement = RigOnly,
     .width = KindWidth::Either,
     .routes = false,
     .madeAtSource = true,
     .atRigInput = true},
}};

constexpr bool rowsInOrder() noexcept {
    for (std::size_t k = 0; k < kEffectKindFacts.size(); ++k) {
        if (static_cast<std::size_t>(kEffectKindFacts[k].kind) != k) {
            return false;
        }
    }
    return true;
}
static_assert(rowsInOrder(), "every kind has its row in kEffectKindFacts, in the kinds' order");

} // namespace detail

/// The facts about `kind`.
[[nodiscard]] constexpr const EffectKindFacts& effectKindFacts(EffectKind kind) noexcept {
    return detail::kEffectKindFacts[static_cast<std::size_t>(kind)];
}

/// How many kinds a chain takes (every kind but those only in a rig).
[[nodiscard]] constexpr std::size_t chainKindCount() noexcept {
    std::size_t count = 0;
    for (const EffectKindFacts& row : detail::kEffectKindFacts) {
        count += row.placement == Placement::ChainAndRig ? 1 : 0;
    }
    return count;
}

} // namespace ghostnote::core
