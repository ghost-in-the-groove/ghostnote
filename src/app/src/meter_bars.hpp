// SPDX-License-Identifier: AGPL-3.0-or-later
// The meters' bars (ADR-0413) as rectangles of the scene graph: a level and a
// loudness on the one decibel scale (DecibelScale), the stereo correlation,
// and a gain reduction band by band. Apart from Qt Quick so that it is tested
// without a window.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace ghostnote::app {

/// What a rectangle of a meter is painted with; the item gives each its
/// colour.
enum class MeterInk : std::uint8_t {
    Track,     ///< the empty bar under a level
    Level,     ///< a level up to 0 dBFS
    Hot,       ///< a level over 0 dBFS, the correlation below 0
    Loudness,  ///< the momentary loudness
    Hold,      ///< the true peak held, the correlation's middle
    Reduction, ///< what an effect takes off
};

/// A rectangle of a meter, its edges on device pixels.
struct MeterRect {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
    MeterInk ink = MeterInk::Track;

    friend bool operator==(const MeterRect&, const MeterRect&) = default;
};

/// The rectangles of one meter, without allocating: a meter is painted 30
/// times a second.
struct MeterShapes {
    static constexpr std::size_t kMost = 12;
    std::array<MeterRect, kMost> rects{};
    std::size_t count = 0;

    [[nodiscard]] std::span<const MeterRect> shown() const noexcept {
        return std::span(rects).first(count);
    }
    /// Adds a rectangle, when it has an area and there is room for it.
    void add(float left, float top, float right, float bottom, MeterInk ink) noexcept;
};

/// What a level meter shows, in dB (dBFS and LUFS on the same scale); -inf
/// for nothing.
struct LevelValues {
    static constexpr double kNothing = -std::numeric_limits<double>::infinity();
    double peak = kNothing;         ///< the sample peak, as it falls (MeterBars::fall())
    double truePeakHeld = kNothing; ///< the largest true peak since the meter began
    double momentary = kNothing;    ///< the momentary loudness, as it falls
    double correlation = 0.0;       ///< -1 to +1
};

struct MeterBars {
    /// The room between the level's bar and the loudness's, in pixels.
    static constexpr double kGap = 2.0;
    /// The correlation's height under the bars, and the room over it.
    static constexpr double kCorrelation = 4.0;
    static constexpr double kCorrelationGap = 4.0;
    /// How fast a bar falls once the level has dropped, in dB a second
    /// (between IEC 60268-10's peak meters and a VU's): it rises at once.
    static constexpr double kFall = 20.0;

    /// The level shown next: `reading` when it is higher than `shown`,
    /// else `shown` fallen for `seconds`, and nothing below the scale.
    [[nodiscard]] static double fall(double shown, double reading, double seconds) noexcept;

    /// A level meter `width` by `height` pixels at device pixel ratio
    /// `ratio`: the level's bar on the left and the loudness's on the right,
    /// each filled from the bottom (DecibelScale::kBottom) up to its value
    /// on DecibelScale::share(), the part over 0 dBFS hot, a line of two
    /// device pixels where the true peak was held; under them, when
    /// `correlation`, a strip from -1 on the left to +1 on the right filled
    /// from its middle. Nothing for a size under 4 pixels.
    [[nodiscard]] static MeterShapes level(const LevelValues& values, double width, double height,
                                           double ratio, bool correlation) noexcept;

    /// A gain reduction meter `width` by `height` pixels at device pixel
    /// ratio `ratio`: a row a band, one over the other with a device pixel
    /// between them, each filled from 0 dB on the decibel scale, left to
    /// right as levels are, down to minus the band's reduction. Nothing for
    /// no band or a size under 2 pixels.
    [[nodiscard]] static MeterShapes reduction(std::span<const float> bands, double width,
                                               double height, double ratio) noexcept;
    /// The deepest of `bands` as a bare line that grows from the right edge,
    /// whole at kReductionLine dB: what fits along the foot of a console insert.
    [[nodiscard]] static MeterShapes reductionLine(std::span<const float> bands, double width,
                                                   double height, double ratio) noexcept;
    static constexpr double kReductionLine = 16.0;
};

/// Sample level for the tracks panel. The peak latch belongs to the display,
/// so clearing it does not reset another meter of the same signal.
struct ChannelPeak {
    double level = LevelValues::kNothing;
    double held = LevelValues::kNothing;

    void take(double sample, double seconds) noexcept;
    void reset() noexcept { *this = {}; }
    void append(MeterShapes& bars, double width, double top, double bottom, double ratio,
                double inset = 0) const noexcept;
};

} // namespace ghostnote::app
