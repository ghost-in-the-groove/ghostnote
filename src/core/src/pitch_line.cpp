// SPDX-License-Identifier: AGPL-3.0-or-later
// A note's pitch line (ADR-0023): what playback sounds and MIDI export writes.
#include <ghostnote/core/pitch_line.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace ghostnote::core {

namespace {

constexpr double kVibratoRate = 5.5;    // Hz
constexpr double kSlightVibrato = 20.0; // cents either side
constexpr double kWideVibrato = 50.0;
constexpr double kSlideIn = 0.1;  // seconds a slide into a note takes at most
constexpr double kSlideOut = 0.2; // seconds a slide out of a note takes at most

// A bend curve at `fraction` of the note (0 to 1), interpolated.
double curveAt(const BendCurve& curve, double fraction) {
    const std::vector<BendPoint>& points = curve.points();
    if (points.empty()) {
        return 0.0;
    }
    const double position = fraction * 100.0;
    if (position <= points.front().position) {
        return points.front().cents;
    }
    for (std::size_t i = 1; i < points.size(); ++i) {
        if (position <= points[i].position) {
            const BendPoint& a = points[i - 1];
            const BendPoint& b = points[i];
            return a.cents + ((b.cents - a.cents) * (position - a.position) /
                              static_cast<double>(b.position - a.position));
        }
    }
    return points.back().cents;
}

// A triangle wave of `depth` cents either side at kVibratoRate, rising first.
double vibratoAt(double depth, double time) {
    if (depth == 0.0) {
        return 0.0;
    }
    const double quarters = time * kVibratoRate * 4.0;
    const double whole = std::floor(quarters);
    constexpr std::array<double, 4> kCorners{0.0, 1.0, 0.0, -1.0};
    const auto corner = static_cast<std::size_t>(whole) % 4;
    const double from = kCorners[corner];
    const double to = kCorners[(corner + 1) % 4];
    return depth * (from + ((to - from) * (quarters - whole)));
}

} // namespace

double slideOutCents(SlideOut slide, int key, int nextKey) noexcept {
    switch (slide) {
    case SlideOut::Downwards:
        return -kSlideCents;
    case SlideOut::Upwards:
        return kSlideCents;
    case SlideOut::Shift:
    case SlideOut::Legato:
        return nextKey >= 0 ? 100.0 * (nextKey - key) : 0.0;
    case SlideOut::None:
        break;
    }
    return 0.0;
}

void pitchLine(const NoteEffects& effects, const BendCurve& whammy, Vibrato bar, double length,
               double slideOut,
               std::vector<double>& times, std::vector<PitchPoint>& out) {
    out.clear();
    if (length <= 0.0) {
        return;
    }
    const Vibrato vibrato = std::max(effects.vibrato, bar);
    const double depth = vibrato == Vibrato::Wide     ? kWideVibrato
                         : vibrato == Vibrato::Slight ? kSlightVibrato
                                                      : 0.0;
    const double slideIn = effects.slideIn == SlideIn::FromBelow   ? -kSlideCents
                           : effects.slideIn == SlideIn::FromAbove ? kSlideCents
                                                                   : 0.0;
    if (depth == 0.0 && slideIn == 0.0 && slideOut == 0.0 && effects.bend.isEmpty() &&
        whammy.isEmpty()) {
        return; // most notes: nothing moves them
    }
    const double in = std::min(length / 2.0, kSlideIn);
    const double out0 = length - std::min(length / 2.0, kSlideOut);

    times.assign({0.0, length});
    for (const BendCurve* curve : {&effects.bend, &whammy}) {
        for (const BendPoint& point : curve->points()) {
            times.push_back(length * point.position / 100.0);
        }
    }
    if (slideIn != 0.0) {
        times.push_back(in);
    }
    if (slideOut != 0.0) {
        times.push_back(out0);
    }
    if (depth != 0.0) {
        const double quarter = 1.0 / (4.0 * kVibratoRate);
        for (double t = quarter; t < length; t += quarter) {
            times.push_back(t);
        }
    }
    std::ranges::sort(times);
    const auto [first, last] = std::ranges::unique(times);
    times.erase(first, last);

    bool moves = false;
    for (const double t : times) {
        double cents =
            curveAt(effects.bend, t / length) + curveAt(whammy, t / length) + vibratoAt(depth, t);
        if (t < in) {
            cents += slideIn * (1.0 - (t / in));
        }
        if (t > out0) {
            cents += slideOut * (t - out0) / (length - out0);
        }
        moves = moves || cents != 0.0;
        out.push_back({.time = t, .cents = cents});
    }
    if (!moves) {
        out.clear();
    }
}

} // namespace ghostnote::core
