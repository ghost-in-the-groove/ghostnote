// SPDX-License-Identifier: AGPL-3.0-or-later
// The frequency response of a cabinet's impulse responses, as the cabinet
// block makes and plays them (ADR-0441, section 7): drawn by the window from
// the processor's own numbers.
#pragma once

#include <ghostnote/core/asset.hpp>

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::audio {

/// The level of a response at sixth-octave steps from 62.5 Hz up to 12 kHz or
/// the Nyquist frequency's 90 %, in dB, against the response's own
/// A-weighted level (the one the cabinet levels each response to), so that two
/// responses read against each other as they would sound.
struct CabinetCurve {
    /// The first step's frequency, and the number of steps from one to the
    /// next, in octaves.
    static constexpr double kFirstHertz = 62.5;
    static constexpr double kStepOctaves = 1.0 / 6.0;
    /// The highest frequency a curve reaches.
    static constexpr double kLastHertz = 12000.0;

    std::vector<double> decibels;

    /// The frequency of step `index`.
    [[nodiscard]] static double hertzOf(std::size_t index) noexcept;
};

/// The curve of the one response `files` (one or two impulse responses, those
/// missing left out) make at `sampleRate`, `blend` per cent of the second
/// (cabinetSamples()), or why they make none. Not real-time safe: a worker.
[[nodiscard]] std::expected<CabinetCurve, std::string>
cabinetCurve(std::span<const core::AssetRef> files, double blend, double sampleRate);

} // namespace ghostnote::audio
