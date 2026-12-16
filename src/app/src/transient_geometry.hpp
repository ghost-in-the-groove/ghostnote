// SPDX-License-Identifier: AGPL-3.0-or-later
// A transient shaper's displays as scene-graph geometry (ADR-0413, section 5;
// ADR-0449): the level and its two followers scrolling past with the gain the
// shaper asks for under them, and the response (the gain for how far the fast
// follower stands from the slow one) with the live point on it. The numbers
// are core's (transient_curve.hpp). Apart from Qt Quick so that it is tested
// without a window.
#pragma once

#include <ghostnote/core/transient_curve.hpp>

#include "knob_geometry.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace ghostnote::app {

/// One reading of the history: the peak of the level in over a tick, the two
/// followers' highest, all in dB full scale (-120 for silence), and the gain
/// asked for at its most, in dB.
struct FollowerSample {
    float peak = -120.0f;
    float fast = -120.0f;
    float slow = -120.0f;
    float gain = 0.0f;
};

/// The last kSamples readings, newest last: a ring that allocates once.
class FollowerHistory {
public:
    /// Eight seconds at the hub's 30 Hz.
    static constexpr std::size_t kSamples = 240;

    void push(const FollowerSample& sample) noexcept;
    void clear() noexcept;
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    /// Sample `i`, 0 the oldest.
    [[nodiscard]] const FollowerSample& at(std::size_t i) const noexcept;

private:
    std::array<FollowerSample, kSamples> samples_{};
    std::size_t head_ = 0; // where the next goes
    std::size_t size_ = 0;
};

/// How the history's height is shared: the levels above, the gain below.
struct FollowerLayout {
    double height = 0.0;
    /// The share of the height that holds the levels; a gap, then the gain.
    static constexpr double kLevels = 0.70;
    static constexpr double kGain = 0.24;
    /// The gain the strip shows each way, in dB.
    static constexpr double kGainRange = 24.0;

    [[nodiscard]] double levelHeight() const noexcept { return height * kLevels; }
    [[nodiscard]] double gainTop() const noexcept { return height * (1.0 - kGain); }
    [[nodiscard]] double gainHeight() const noexcept { return height * kGain; }
    /// Where a gain stands, down from the top of the display; 0 dB at the
    /// middle of the strip.
    [[nodiscard]] double gainY(double decibels) const noexcept;
};

/// Which of a sample's numbers a line follows.
enum class FollowerSeries : unsigned char { Peak, Fast, Slow };

/// Each appends to `out` and returns how many vertices it added.

/// The grid across the levels and the gain's strip (a DrawLines node on device
/// pixels of `ratio`): a line each 12 dB from 0 to -48, and the strip's 0 and
/// +-12 dB.
std::size_t appendFollowerGrid(std::vector<ArcVertex>& out, double width, double height,
                               double ratio);

/// The peak as a filled area from the bottom of the levels up, two vertices a
/// sample (a triangle strip); the newest at the right edge.
std::size_t appendPeakArea(std::vector<ArcVertex>& out, const FollowerHistory& history,
                           double width, double height);

/// A follower (or the peak) as a strip along its level
/// (stripVertices(history.size())).
std::size_t appendFollowerLine(std::vector<ArcVertex>& out, const FollowerHistory& history,
                               FollowerSeries series, double width, double height,
                               double thickness);

/// Where the shaper acts: the stretch between the fast follower and the slow
/// one wherever they stand further apart than the dead zone, the fast above for
/// an attack (`attack`), the slow above for a sustain, and nothing between
/// where they do not (two vertices a sample, a triangle strip).
std::size_t appendActingArea(std::vector<ArcVertex>& out, const FollowerHistory& history,
                             bool attack, double width, double height);

/// The gain it asked for, from the strip's 0 dB up or down, as a filled area
/// (two vertices a sample).
std::size_t appendGainArea(std::vector<ArcVertex>& out, const FollowerHistory& history,
                           double width, double height);

/// Where the difference of the followers and the gain stand on the response
/// display: the difference across, from -kRange to +kRange dB, the gain up,
/// from -kGainRange to +kGainRange.
struct ResponseAxes {
    double width = 0.0;
    double height = 0.0;

    static constexpr double kRange = 10.0;
    static constexpr double kGainRange = 24.0;

    [[nodiscard]] double x(double differenceDb) const noexcept;
    [[nodiscard]] double y(double gainDb) const noexcept;
};

/// The response's grid (a DrawLines node): the 0 dB gain across (alpha 1), +-12
/// dB (alpha 0.5), and up from the difference of 0, and the dead zone's two
/// edges (alpha 0.5).
std::size_t appendResponseGrid(std::vector<ArcVertex>& out, const ResponseAxes& axes, double ratio);

/// How many points the response's curve has.
inline constexpr std::size_t kResponsePoints = 161;

/// The response curve for `attackDb` and `sustainDb` (core::transientGainDb())
/// as a strip (stripVertices(kResponsePoints)).
std::size_t appendResponseCurve(std::vector<ArcVertex>& out, double attackDb, double sustainDb,
                                const ResponseAxes& axes, double thickness);

/// The difference of the point `i` of the response, in dB.
[[nodiscard]] double responseDifference(std::size_t i) noexcept;

} // namespace ghostnote::app
