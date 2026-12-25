// SPDX-License-Identifier: AGPL-3.0-or-later
// How far along its travel an effect parameter's value stands (ADR-0375,
// ADR-0413): the scale a lane, a knob and a macro all share, so that one
// position means the same value everywhere.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

namespace ghostnote::core {

/// Clamps `value` into `spec`'s range, rounded for a switch or a choice; NaN
/// gives its default, and a ratio may stay infinite.
[[nodiscard]] double clampParameterValue(const EffectParameter& spec, double value) noexcept;

/// Where `value` of `spec` stands along its travel, from 0 (its least) to 1
/// (its most): logarithmically for Hertz, Quality, Milliseconds and Seconds
/// when `min > 0` (Milliseconds from 0 too, past half of one),
/// asymptotically for a Ratio whose `max` is infinite, linearly otherwise.
[[nodiscard]] double parameterShare(const EffectParameter& spec, double value) noexcept;

/// The value of `spec` at `share` of its travel (0 to 1, clamped), clamped
/// and rounded as clampParameterValue(); the inverse of parameterShare().
[[nodiscard]] double parameterValueAt(const EffectParameter& spec, double share) noexcept;

} // namespace ghostnote::core
