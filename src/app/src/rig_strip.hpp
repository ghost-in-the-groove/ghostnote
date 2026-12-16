// SPDX-License-Identifier: AGPL-3.0-or-later
// How the Rig tab's quick view lays a rig out as a strip (ADR-0441, section 3):
// which blocks it shows, in which section, in what order, and the stretches
// where the sound runs along more than one path.
#pragma once

#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

/// The sections of the strip, left to right.
enum class StripSection : std::uint8_t {
    Input,    ///< the blocks made at the rig's input: an octaver, a whammy pedal, a gate first
    Pedals,   ///< what comes before the amp
    Amp,      ///< the amp, or the capture that stands in for it
    Cabinet,  ///< the cabinet after the amp
    AfterAmp, ///< what comes after the cabinet
};
inline constexpr std::size_t kStripSections = 5;

/// One place of the strip: a block, or a stretch where the sound runs along
/// several paths, side by side, until it meets again. Blocks are named by
/// their place in the rig's list.
struct StripEntry {
    /// A block's card: its place in the list. Unused for a stretch of paths.
    std::size_t block = 0;
    /// The paths of a stretch, each the places of the blocks of that path, in
    /// the rig's order, none for a path that goes by with no block. Empty for a
    /// card.
    std::vector<std::vector<std::size_t>> paths;
    /// The blocks of a stretch that route the sound (a split, a mix), in the
    /// rig's order.
    std::vector<std::size_t> routers;

    /// Whether it is a stretch of paths and not one block.
    [[nodiscard]] bool parallel() const noexcept { return !paths.empty(); }
    /// The place of the first block of the entry in the rig's list: where
    /// something put in front of the entry goes.
    [[nodiscard]] std::size_t first() const noexcept;

    friend bool operator==(const StripEntry&, const StripEntry&) = default;
};

/// A rig as the strip shows it: the entries of each section in order. Every
/// block of the rig is in exactly one entry. The entries, read section after
/// section, are the rig's blocks in the order they run.
struct RigStrip {
    std::array<std::vector<StripEntry>, kStripSections> sections;
    /// Whether the rig holds an amp or a capture, and a cabinet, anywhere: a
    /// section without entries shows an empty place only when it has none.
    bool hasAmp = false;
    bool hasCabinet = false;

    [[nodiscard]] const std::vector<StripEntry>& of(StripSection section) const noexcept {
        return sections[static_cast<std::size_t>(section)];
    }
    /// How many blocks the strip holds.
    [[nodiscard]] std::size_t blocks() const noexcept;
    /// The place in the rig's list of the first block of the first entry at or
    /// after section `section`; none when none is there: what a block added
    /// at the end of the section before it goes in front of.
    [[nodiscard]] std::optional<std::size_t> firstFrom(StripSection section) const noexcept;
    /// The section and the place in it of the entry whose first block is at
    /// place `block` of the list; none for one that is not the first of its
    /// entry.
    struct Place {
        StripSection section = StripSection::Input;
        std::size_t entry = 0;
    };
    [[nodiscard]] std::optional<Place> placeOf(std::size_t block) const noexcept;

    friend bool operator==(const RigStrip&, const RigStrip&) = default;
};

/// Puts `rig`'s blocks in the strip, by where each stands, never by its kind
/// alone (ADR-0441, section 3):
///  - Input: the blocks of kind octaver, whammy or gate that stand first.
///  - The amp is the rig's first amp block or, with none, its last capture
///    before the cabinet; what stands before it is a pedal, and what stands
///    between it and the cabinet is shown with it.
///  - Cabinet: the cabinet blocks that follow the amp (or, with no amp, the
///    first cabinet).
///  - After the amp: what follows.
///  - A stretch where more than one path runs is one entry, put in the
///    section of the amp when it holds one, else where it stands.
/// A rig with no block gives a strip with no entry.
[[nodiscard]] RigStrip rigStrip(const core::Rig& rig);

/// The kinds of block a section's "+" offers: those that belong there.
[[nodiscard]] std::span<const core::EffectKind> kindsOfSection(StripSection section) noexcept;

} // namespace ghostnote::app
