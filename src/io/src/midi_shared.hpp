// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal: choices the MIDI reader and writer must agree on (ADR-0009).
#pragma once

#include <ghostnote/core/instrument.hpp>

#include <cmath>

namespace ghostnote::io::detail {

/// The kind of instrument a track gets back from its General MIDI program:
/// channel 10 is drums, the rest as core::instrumentKindOf() says.
[[nodiscard]] constexpr core::InstrumentKind kindForProgram(int program, bool percussion) noexcept {
    return percussion ? core::InstrumentKind::Percussion : core::instrumentKindOf(program);
}

/// Quarter notes per minute read from a tempo event, rounded to hundredths.
[[nodiscard]] inline double bpmFromMicroseconds(long long microsecondsPerQuarter) noexcept {
    return std::round(6e9 / static_cast<double>(microsecondsPerQuarter)) / 100.0;
}

/// The tempo event's value for `quarterBpm` quarter notes per minute.
[[nodiscard]] inline long long microsecondsFromBpm(double quarterBpm) noexcept {
    return std::llround(60e6 / quarterBpm);
}

} // namespace ghostnote::io::detail
