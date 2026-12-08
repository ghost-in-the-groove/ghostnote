// SPDX-License-Identifier: AGPL-3.0-or-later
// What a reverb (ADR-0345) makes of its decay, for the display.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

namespace ghostnote::audio {

/// The seconds the reverb `effect` (a core::EffectKind::Reverb) takes to fall
/// 60 dB at `frequency` Hz when it runs at `sampleRate`: its decay per
/// frequency as its lines' absorbent filters make it from the decays set at
/// the low, middle and high frequencies (the curve a display draws). The
/// measured tail follows it (tests/audio/test_reverb.cpp).
[[nodiscard]] double reverbDecay(const core::Effect& effect, double sampleRate,
                                 double frequency) noexcept;

} // namespace ghostnote::audio
