// SPDX-License-Identifier: AGPL-3.0-or-later
// What a reverb (ADR-0345) makes of its decay, for the display.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <span>

namespace ghostnote::audio {

/// The seconds the reverb `effect` (a core::EffectKind::Reverb) takes to fall
/// 60 dB at `frequency` Hz when it runs at `sampleRate`: its decay per
/// frequency as its lines' absorbent filters make it from the decays set at
/// the low, middle and high frequencies (the curve a display draws). The
/// measured tail follows it (tests/audio/test_reverb.cpp).
[[nodiscard]] double reverbDecay(const core::Effect& effect, double sampleRate,
                                 double frequency) noexcept;

/// The longest pre-delay a reverb has, in seconds, in ms or in note values.
inline constexpr double kMostReverbPreDelay = 0.5;

/// The seconds before a reverb's tail begins: its pre-delay in ms, or its note
/// value at `secondsPerWhole` seconds a whole note when it follows the tempo;
/// held to kMostReverbPreDelay. The reverb's own pre-delay is this.
[[nodiscard]] double reverbPreDelay(const core::Effect& effect, double secondsPerWhole) noexcept;

/// reverbDecay() at each of `frequencies`, written to `seconds` (as many as
/// the shorter of the two): the lines' filters are designed once for all of
/// them, so that a display's curve costs little more than a point. Exactly
/// what reverbDecay() gives at each.
void reverbDecayCurve(const core::Effect& effect, double sampleRate,
                      std::span<const double> frequencies, std::span<double> seconds) noexcept;

} // namespace ghostnote::audio
