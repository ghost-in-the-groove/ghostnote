// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect parameter's value as a person types it (ADR-0413): "-6 dB",
// "2k", "A4" for a frequency, "1/8." for a time, "inf" for a ratio.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <optional>
#include <string_view>

namespace ghostnote::core {

/// What a typed value is read against.
struct ValueReading {
    /// The seconds a whole note lasts where the song is, for a time typed as
    /// a note value ("1/8."): 2 s at 120 quarter notes a minute.
    double secondsPerWhole = 2.0;
    /// The pitch of A4 in Hz, for a frequency typed as a note name ("A4").
    double a4 = 440.0;
};

/// The value of `parameter` that `text` writes, as the window writes values
/// and as a person types them, in English and with a point or a comma for
/// the decimals; spaces around and inside are allowed, and letters may be of
/// either case:
///
/// - a level: "-6", "-6 dB", "+3.5dB";
/// - a share: "50", "50%", "-12.5 %";
/// - a frequency: "2000", "2000 Hz", "2k", "2.5 kHz", or a note name with an
///   optional sharp or flat and octave ("A4", "C#3", "Bb2"; octave 4 when
///   none), at `reading.a4`; "off" or "none" for one whose least value is 0;
/// - a filter's Q: "0.71", "Q 0.71";
/// - a time in ms or s: a number in the parameter's unit, or with "ms" or
///   "s" written, or a note value ("1/8", "1/8." dotted, "1/8t" a triplet)
///   at `reading.secondsPerWhole`;
/// - a ratio: "4", "4:1", "inf", "∞", "∞:1";
/// - a switch: "on", "off", "1", "0", "yes", "no", "true", "false";
/// - a choice: one of its names ("tube", "1/8."), or its place in the list.
///
/// The value is as written: neither clamped to the parameter's range nor
/// checked against it (EffectParameter::allows() says whether it may be its).
/// None for text that writes no value of that unit.
[[nodiscard]] std::optional<double> parseParameterValue(const EffectParameter& parameter,
                                                        std::string_view text,
                                                        const ValueReading& reading = {});

} // namespace ghostnote::core
