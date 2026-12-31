// SPDX-License-Identifier: AGPL-3.0-or-later
// A note's pitch line (ADR-0023): what playback sounds and MIDI export writes.
#include <ghostnote/core/pitch_line.hpp>
#include <ghostnote/core/stray.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace ghostnote::core {

namespace {

constexpr double kVibratoRate = 5.5;    // Hz
constexpr double kSlightVibrato = 20.0; // cents either side
constexpr double kWideVibrato = 50.0;
constexpr double kVibratoWait = 0.2;  // seconds a fretted note sounds still at most
constexpr double kVibratoOpens = 0.5; // seconds its vibrato takes to open at most
constexpr double kSlideIn = 0.1;      // seconds a slide into a note takes at most
constexpr double kSlideOut = 0.2;     // seconds a slide out of a note takes at most

// By hand (ADR-0513, docs/human-playing-study.md), slight and wide.
constexpr std::array kPushed{30.0, 80.0}; // cents up, a string pushed across the neck
constexpr std::array kRolled{15.0, 40.0}; // cents either side, a finger rolled along it
constexpr double kFretRate = 5.0;         // Hz, of a hand on a neck
constexpr double kSlideStrays = 0.15;     // of the time a slide takes, from one to the next

// A number of `seed` that strays by `share` of it.
double about(double number, double share, std::uint64_t seed) {
    return number * (1.0 + (share * strayed(seed, 2.0)));
}

// From 0 to 1 as a hand goes: it sets off and arrives little by little.
double eased(double fraction) {
    return 0.5 - (0.5 * std::cos(std::numbers::pi * fraction));
}

// How far a hand misses the target of a bend at point `i`, in cents: as much for as long as it
// is held, a little flat, and by more when the string is bent before it is struck.
double missed(const std::vector<BendPoint>& points, std::size_t i, std::uint64_t seed) {
    if (seed == 0 || points[i].cents == 0) {
        return 0.0;
    }
    while (i > 0 && points[i - 1].cents == points[i].cents) {
        --i;
    }
    const std::uint64_t target = mixed(seed, i);
    return i == 0 ? 4.0 * strayed(target, 2.0) : -1.5 + (3.0 * strayed(target, 1.5));
}

// A bend curve at `fraction` of the note (0 to 1), interpolated; with a seed, by hand.
double curveAt(const BendCurve& curve, double fraction, std::uint64_t seed) {
    const std::vector<BendPoint>& points = curve.points();
    if (points.empty()) {
        return 0.0;
    }
    const double position = fraction * 100.0;
    if (position <= points.front().position) {
        return points.front().cents + missed(points, 0, seed);
    }
    for (std::size_t i = 1; i < points.size(); ++i) {
        if (position <= points[i].position) {
            const BendPoint& a = points[i - 1];
            const BendPoint& b = points[i];
            if (seed != 0) {
                const double from = a.cents + missed(points, i - 1, seed);
                const double to = b.cents + missed(points, i, seed);
                return from + ((to - from) * eased((position - a.position) /
                                                   static_cast<double>(b.position - a.position)));
            }
            return a.cents + ((b.cents - a.cents) * (position - a.position) /
                              static_cast<double>(b.position - a.position));
        }
    }
    return points.back().cents + missed(points, points.size() - 1, seed);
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

// The cycles of a vibrato made by hand, from the first: each strays from the note's own rate
// and depth, not far from the one before.
class Cycles {
public:
    Cycles(std::uint64_t seed, double start, double rate) : seed_(seed), end_(start), rate_(rate) {
        next();
    }

    void next() {
        start_ = end_;
        pace_ = after(pace_, 2 * count_);
        depth_ = after(depth_, (2 * count_) + 1);
        end_ = start_ + (1.0 / (rate_ * (1.0 + (0.045 * std::clamp(pace_, -2.0, 2.0)))));
        ++count_;
    }
    [[nodiscard]] double end() const noexcept { return end_; }
    // The time `part` of the way through it, 0 to 1, and the other way round.
    [[nodiscard]] double time(double part) const { return start_ + ((end_ - start_) * part); }
    [[nodiscard]] double part(double time) const { return (time - start_) / (end_ - start_); }
    // How far it goes, of what the note does.
    [[nodiscard]] double depth() const { return 1.0 + (0.09 * std::clamp(depth_, -2.0, 2.0)); }

private:
    [[nodiscard]] double after(double last, std::uint64_t draw) const {
        return (0.5 * last) + (0.866 * strayed(mixed(seed_, draw))); // of deviation 1
    }

    std::uint64_t seed_;
    std::uint64_t count_ = 0;
    double start_ = 0.0;
    double end_;
    double rate_;
    double pace_ = 0.0;
    double depth_ = 0.0;
};
constexpr int kCyclePoints = 8;

// When a note's vibrato starts, `wait` seconds into it (ADR-0498): or with its bend up, and
// never so late that its last quarter does not shake.
double vibratoStart(const BendCurve& bend, double length, double wait) {
    const std::vector<BendPoint>& points = bend.points();
    const auto top = std::ranges::max_element(points, {}, &BendPoint::cents); // the first of them
    const double up = top == points.begin() ? 0.0 : length * top->position / 100.0;
    return std::min(std::max(up, wait), length * 3.0 / 4.0);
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

void pitchLine(const NoteEffects& effects, const BendCurve& whammy, Vibrato bar, bool fretted,
               double length, double slideOut, std::vector<double>& times,
               std::vector<PitchPoint>& out, const PitchTouch& touch) {
    out.clear();
    if (length <= 0.0) {
        return;
    }
    const bool byHand = touch.seed != 0;
    const auto seedOf = [&](std::uint64_t what) {
        return byHand ? mixed(touch.seed, what) : 0;
    };
    const Vibrato vibrato =
        std::max({effects.vibrato, bar, touch.vibrates ? Vibrato::Slight : Vibrato::None});
    const bool byBar = bar > effects.vibrato;
    const bool pushed = byHand && touch.pushed && !byBar;
    double depth = vibrato == Vibrato::Wide     ? kWideVibrato
                   : vibrato == Vibrato::Slight ? kSlightVibrato
                                                : 0.0;
    if (byHand && depth != 0.0) {
        if (fretted && !byBar) {
            depth = (pushed ? kPushed : kRolled)[vibrato == Vibrato::Wide ? 1 : 0];
        }
        depth = about(depth, 0.15, seedOf(1));
    }
    const double slideIn = effects.slideIn == SlideIn::FromBelow   ? -kSlideCents
                           : effects.slideIn == SlideIn::FromAbove ? kSlideCents
                                                                   : 0.0;
    if (depth == 0.0 && slideIn == 0.0 && slideOut == 0.0 && effects.bend.isEmpty() &&
        whammy.isEmpty() && touch.cents == 0.0) {
        return; // most notes: nothing moves them
    }
    const double slides = byHand ? about(1.0, kSlideStrays, seedOf(2)) : 1.0;
    const double in = std::min(length / 2.0, kSlideIn * slides);
    const double out0 = length - std::min(length / 2.0, kSlideOut * slides);
    const bool late = fretted || byHand; // the vibrato comes in once the note is there
    const double wait = byHand ? about(std::clamp(length / 5.0, 0.1, 0.35), 0.15, seedOf(3))
                               : std::min(kVibratoWait, length / 4.0);
    const double shakes = late ? vibratoStart(effects.bend, length, wait) : 0.0;
    const double opens = std::min(kVibratoOpens, (length - shakes) / 2.0);

    times.assign({0.0, length});
    for (const BendCurve* curve : {&effects.bend, &whammy}) {
        const std::vector<BendPoint>& points = curve->points();
        for (std::size_t i = 0; i < points.size(); ++i) {
            times.push_back(length * points[i].position / 100.0);
            if (byHand && i > 0 && points[i].cents != points[i - 1].cents) {
                for (const double part : {0.25, 0.5, 0.75}) { // the way there is not straight
                    times.push_back(length *
                                    std::lerp(points[i - 1].position, points[i].position, part) /
                                    100.0);
                }
            }
        }
    }
    if (slideIn != 0.0) {
        times.push_back(in);
    }
    if (slideOut != 0.0) {
        times.push_back(out0);
    }
    Cycles cycle(seedOf(4), shakes, about(fretted ? kFretRate : kVibratoRate, 0.04, seedOf(5)));
    if (depth != 0.0 && byHand) {
        for (Cycles each = cycle; each.time(0.0) < length; each.next()) {
            for (int point = 0; point < kCyclePoints; ++point) {
                const double t = each.time(static_cast<double>(point) / kCyclePoints);
                if (t < length) {
                    times.push_back(t);
                }
            }
        }
    } else if (depth != 0.0) {
        const double quarter = 1.0 / (4.0 * kVibratoRate);
        times.push_back(shakes);
        for (double t = shakes + quarter; t < length; t += quarter) {
            times.push_back(t);
        }
    }
    std::ranges::sort(times);
    const auto [first, last] = std::ranges::unique(times);
    times.erase(first, last);

    bool moves = false;
    for (const double t : times) {
        const double bent = curveAt(effects.bend, t / length, seedOf(6));
        double cents = bent + curveAt(whammy, t / length, seedOf(7)) + touch.cents;
        if (t > shakes && depth != 0.0) {
            const double open = late ? std::min((t - shakes) / opens, 1.0) : 1.0;
            if (byHand) {
                while (t >= cycle.end()) {
                    cycle.next();
                }
                const double turn = 2.0 * std::numbers::pi * cycle.part(t);
                const double goes = depth * cycle.depth();
                // A pushed string goes up from its fret, or is let go from where it is bent
                // and pushed up again.
                cents += eased(open) * (pushed ? (goes * (0.5 - (0.5 * std::cos(turn)))) -
                                                     std::clamp(bent, 0.0, goes)
                                               : goes * std::sin(turn));
            } else {
                cents += vibratoAt(depth * open, t - shakes);
            }
        }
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
