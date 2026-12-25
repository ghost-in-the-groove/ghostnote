// SPDX-License-Identifier: AGPL-3.0-or-later
// A compressor's displays as scene-graph geometry (ADR-0413, section 5;
// ADR-0442): its transfer curve (level in across, level out up), a point on
// it for the live level, and the history of the level in, the level out and
// the gain reduction scrolling past. Apart from Qt Quick so that it is tested
// without a window.
#pragma once

#include <ghostnote/core/compressor_curve.hpp>

#include "knob_geometry.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

/// Where levels stand on a compressor's transfer display: the level in across,
/// from CompressorLevels::kLowest at the left to kHighest at the right, the
/// level out up, from kBottom at the bottom to `top` at the top.
struct CompressorAxes {
    double width = 0.0;
    double height = 0.0;
    double top = 0.0;

    static constexpr double kBottom = core::CompressorLevels::kLowest;
    /// The highest level out a display shows, in dB, one of these: the least
    /// that holds every level the curve puts out.
    static constexpr std::array<double, 5> kTops{0.0, 6.0, 12.0, 24.0, 36.0};

    [[nodiscard]] double x(double inputDb) const noexcept;
    [[nodiscard]] double inputAt(double x) const noexcept;
    [[nodiscard]] double y(double outputDb) const noexcept;
    [[nodiscard]] double outputAt(double y) const noexcept;
    /// The least top that shows `highest` dB.
    [[nodiscard]] static double topFor(double highest) noexcept;
};

/// The levels the grid marks on either axis, in dB, every 12 dB from -48 to
/// 0 (and above on the output axis, to `top`).
[[nodiscard]] std::vector<double> compressorGridLevels(double top);

/// Each appends to `out` and returns how many vertices it added.

/// The grid (a DrawLines node on device pixels of `ratio`): a line each of
/// compressorGridLevels() across and up (alpha 1 for 0 dB, 0.5 for the
/// others), and the diagonal where the level out is the level in (alpha 0.5).
std::size_t appendCompressorGrid(std::vector<ArcVertex>& out, const CompressorAxes& axes,
                                 double ratio);

/// The transfer curve of `output` (CompressorCurve::output()) as a strip
/// (stripVertices(output.size())).
std::size_t appendTransferCurve(std::vector<ArcVertex>& out, std::span<const float> output,
                                const CompressorAxes& axes, double thickness);

/// A disc of `radius` pixels at (x, y), a pixel of feather around it, as
/// triangles (a DrawTriangles node): kDiscVertices of them.
inline constexpr std::size_t kDiscSegments = 16;
inline constexpr std::size_t kDiscVertices = kDiscSegments * 9;
std::size_t appendDisc(std::vector<ArcVertex>& out, double x, double y, double radius);

/// What the live level is on the transfer display: a disc on the curve, and a
/// line from it down to the level axis and left to the output axis (lines, a
/// DrawLines node).
std::size_t appendLevelGuides(std::vector<ArcVertex>& out, const CompressorAxes& axes, double x,
                              double y);

/// One reading of the history: the peaks in and out over a tick, in dB
/// (-120 for silence), and the gain reduction in dB.
struct LevelSample {
    float input = -120.0f;
    float output = -120.0f;
    float reduction = 0.0f;
};

/// The last kSamples readings, newest last: a ring that allocates once.
class LevelHistory {
public:
    /// Eight seconds at the hub's 30 Hz.
    static constexpr std::size_t kSamples = 240;
    /// The gain reduction the history's top half shows, in dB.
    static constexpr double kReductionRange = 24.0;

    void push(const LevelSample& sample) noexcept;
    void clear() noexcept;
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    /// Sample `i`, 0 the oldest.
    [[nodiscard]] const LevelSample& at(std::size_t i) const noexcept;

private:
    std::array<LevelSample, kSamples> samples_{};
    std::size_t head_ = 0; // where the next goes
    std::size_t size_ = 0;
};

/// What a dynamics effect does to four notes played one after another, as a full
/// history: what its display shows until something plays. `curve` takes off a
/// level what it says, `attackMs` and `releaseMs` long in coming and in going,
/// before `makeup` dB; `mix` of it, 0 to 1, over the notes as they came.
[[nodiscard]] LevelHistory exampleHistory(const core::GainCurve& curve, double attackMs,
                                          double releaseMs, double makeup, double mix) noexcept;

/// Which of a sample's numbers a history shape follows.
enum class LevelSeries : unsigned char { Input, Output, Reduction };

/// A series of `history` as a filled triangle strip, two vertices a sample:
/// a level from the bottom up on the one decibel scale (DecibelScale), a gain
/// reduction hanging from the top, down to kReductionRange of the upper half.
/// The newest sample is at the right edge; one that is not yet there leaves
/// the left empty.
std::size_t appendHistoryArea(std::vector<ArcVertex>& out, const LevelHistory& history,
                              LevelSeries series, double width, double height);

/// A level series as a strip along its top (stripVertices(history.size())).
std::size_t appendHistoryLine(std::vector<ArcVertex>& out, const LevelHistory& history,
                              LevelSeries series, double width, double height, double thickness);

/// A horizontal line across the history at `decibels` on the decibel scale,
/// on a device pixel of `ratio` (a DrawLines node): two vertices; none when
/// the level is off the scale.
std::size_t appendLevelLine(std::vector<ArcVertex>& out, double decibels, double width,
                            double height, double ratio);

} // namespace ghostnote::app
