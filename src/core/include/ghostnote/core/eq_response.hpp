// SPDX-License-Identifier: AGPL-3.0-or-later
// What an equaliser does to each frequency (ADR-0424): the response the
// window draws and the auto gain's estimate, worked out from the values with
// the very sections the audio thread runs (eq_design.hpp), when a value
// changes, never while the sound plays.
#pragma once

#include "eq_design.hpp"
#include "mix_effects.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::core {

/// The lowest and highest frequencies an equaliser's response is drawn and
/// estimated over, in Hz.
inline constexpr double kEqLowest = 20.0;
inline constexpr double kEqHighest = 20000.0;

/// Fills `out` with frequencies from `low` to `high`, evenly spaced on a
/// logarithmic scale, both ends included (one frequency: `low`).
void logFrequencies(double low, double high, std::span<double> out) noexcept;

/// What the sections of `design` (designBand()) do at `frequency` at
/// `sampleRate`, as a factor on power: the state-variable filters' own
/// transfer function, exact for the trapezoidal rule.
[[nodiscard]] double sectionsPower(const BandDesign& design, double frequency,
                                   double sampleRate) noexcept;

/// What `band` does at each of `frequencies` at `sampleRate`, in dB, written
/// to `decibels` (of the same size): 0 everywhere for a band that changes
/// nothing (no shape, bypassed, a bell at 0 dB).
void eqBandResponse(const EqBand& band, double sampleRate, std::span<const double> frequencies,
                    std::span<float> decibels) noexcept;

/// The points of the grid the auto gain is estimated on: six an octave from
/// kEqLowest to kEqHighest.
inline constexpr std::size_t kEqEstimatePoints = 61;

/// That grid's frequencies.
[[nodiscard]] const std::array<double, kEqEstimatePoints>& eqEstimateFrequencies() noexcept;

/// How much louder a response makes pink noise (the same power in every
/// octave), in dB, from the response on eqEstimateFrequencies(): ten times
/// the logarithm of the mean of its powers. An estimate: music is not pink
/// noise, and loudness weighs frequencies unevenly.
[[nodiscard]] double eqLevelChange(std::span<const float> decibels) noexcept;

/// The most auto gain raises or lowers the output, in dB.
inline constexpr double kMostAutoGain = 24.0;

/// The gain auto gain adds to an equaliser's output for the bands of
/// `values` at `sampleRate`, in dB: minus eqLevelChange(), within
/// kMostAutoGain. Allocates nothing; designs every band that changes the
/// sound.
[[nodiscard]] double eqAutoGain(std::span<const double> values, double sampleRate) noexcept;

/// An equaliser's response kept band by band at fixed frequencies, worked
/// out again only for the bands whose values change (ADR-0424). Made (and its
/// room allocated) on any thread; take() allocates nothing, so the audio
/// thread may use one made beforehand.
class EqCurve {
public:
    /// A curve at `frequencies` (copied) for a player at `sampleRate`.
    EqCurve(double sampleRate, std::span<const double> frequencies);

    /// Takes the values of an equaliser, `values` in the order of its
    /// parameters, working out again the bands that changed since the last
    /// call. Returns whether a band's response changed.
    bool take(std::span<const double> values) noexcept;

    /// Takes band `band` as `value` alone, as take() would with that band
    /// changed: a node dragged, before the song changes.
    bool takeBand(std::size_t band, const EqBand& value) noexcept;

    /// The bands' sum at each frequency, in dB: neither the output gain nor
    /// the auto gain.
    [[nodiscard]] std::span<const float> bands() const noexcept { return sum_; }
    /// Band `band`'s own response, in dB; zeros for a free band.
    [[nodiscard]] std::span<const float> band(std::size_t band) const noexcept;
    /// The band as last taken.
    [[nodiscard]] const EqBand& bandValue(std::size_t band) const noexcept { return held_[band]; }
    [[nodiscard]] std::span<const double> frequencies() const noexcept { return frequencies_; }
    [[nodiscard]] double sampleRate() const noexcept { return rate_; }

private:
    // Works band `band` out again as `value`; adds the difference to the sum.
    void redo(std::size_t band, const EqBand& value) noexcept;

    double rate_;
    std::vector<double> frequencies_;
    std::vector<float> responses_; // band after band, frequencies_.size() each
    std::vector<float> sum_;
    std::array<EqBand, EqParameter::kBands> held_{};
    std::array<bool, EqParameter::kBands> sounds_{}; // whether a band's response is not flat
    bool primed_ = false;
};

/// The kind of band a click at `frequency` adds to an equaliser's curve
/// (ADR-0424): a low cut below kEqCutBelow, a high cut above kEqCutAbove, a
/// bell between.
inline constexpr double kEqCutBelow = 30.0;
inline constexpr double kEqCutAbove = 15000.0;
[[nodiscard]] EqShape eqShapeAt(double frequency) noexcept;

/// The shelf a band added at an end of the curve becomes once dragged away
/// from it (ADR-0424): a low shelf for a low cut, a high shelf for a high
/// cut; none for another shape.
[[nodiscard]] std::optional<EqShape> eqShelfOf(EqShape shape) noexcept;

} // namespace ghostnote::core
