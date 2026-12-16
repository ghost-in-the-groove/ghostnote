// SPDX-License-Identifier: AGPL-3.0-or-later
// Which knob of a track's rig a hand holds while it plays (ADR-0441).
#pragma once

#include <ghostnote/core/rig.hpp>

#include <cstddef>
#include <cstdint>

namespace ghostnote::audio {

/// A knob of a track's rig that a hand may hold while the song plays
/// (Player::previewRig(), ADR-0441): one parameter of a block, a macro, or the
/// rig's trim.
struct RigKnob {
    enum class Of : std::uint8_t { Block, Macro, Trim };

    std::size_t track = 0; ///< the song track whose rig it is
    core::RigId rig = 0;
    Of of = Of::Trim;
    core::RigBlockId block = 0; ///< the block's identifier, for a parameter
    std::size_t place = 0; ///< the parameter's place in effectParameters(), or the macro's slot

    [[nodiscard]] static RigKnob ofBlock(std::size_t track, core::RigId rig, core::RigBlockId block,
                                         std::size_t parameter) noexcept {
        return {.track = track, .rig = rig, .of = Of::Block, .block = block, .place = parameter};
    }
    [[nodiscard]] static RigKnob ofMacro(std::size_t track, core::RigId rig,
                                         std::uint8_t slot) noexcept {
        return {.track = track, .rig = rig, .of = Of::Macro, .place = slot};
    }
    [[nodiscard]] static RigKnob ofTrim(std::size_t track, core::RigId rig) noexcept {
        return {.track = track, .rig = rig};
    }

    friend bool operator==(const RigKnob&, const RigKnob&) = default;
};

} // namespace ghostnote::audio
