// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/pitch_line.hpp>
#include <ghostnote/core/stray.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::BendCurve;
using ghostnote::core::NoteEffects;
using ghostnote::core::PitchPoint;
using ghostnote::core::SlideIn;
using ghostnote::core::SlideOut;
using ghostnote::core::Vibrato;

namespace {

std::vector<PitchPoint> lineOf(const NoteEffects& effects, double length, double slideOut = 0.0,
                               const BendCurve& whammy = {}, Vibrato bar = Vibrato::None,
                               bool fretted = false) {
    std::vector<double> times;
    std::vector<PitchPoint> line;
    ghostnote::core::pitchLine(effects, whammy, bar, fretted, length, slideOut, times, line);
    return line;
}

// The line of a fretted note with a wide vibrato and this bend.
std::vector<PitchPoint> shakenOnAFret(double length, const BendCurve& bend = {}) {
    NoteEffects effects;
    effects.vibrato = Vibrato::Wide;
    effects.bend = bend;
    return lineOf(effects, length, 0.0, {}, Vibrato::None, true);
}

// The furthest the line goes from `cents` between two times, both included.
double furthest(const std::vector<PitchPoint>& line, double cents, double from, double to) {
    double result = 0.0;
    for (const PitchPoint& point : line) {
        if (point.time >= from && point.time <= to) {
            result = std::max(result, std::abs(point.cents - cents));
        }
    }
    return result;
}

} // namespace

TEST_CASE("A slide out goes off the string, or to the next note on it", "[core][pitch-line]") {
    using ghostnote::core::slideOutCents;
    CHECK(slideOutCents(SlideOut::None, 60, 62) == 0.0);
    CHECK(slideOutCents(SlideOut::Downwards, 60, 62) == -500.0);
    CHECK(slideOutCents(SlideOut::Upwards, 60, -1) == 500.0);
    CHECK(slideOutCents(SlideOut::Shift, 60, 62) == 200.0);
    CHECK(slideOutCents(SlideOut::Legato, 60, 57) == -300.0);
    // A shift or legato slide with no next note on its string goes nowhere.
    CHECK(slideOutCents(SlideOut::Shift, 60, -1) == 0.0);
}

TEST_CASE("A note's pitch line follows its bend, whammy bar, slides and vibrato",
          "[core][pitch-line]") {
    SECTION("a note that does not move has none") {
        CHECK(lineOf(NoteEffects{}, 1.0).empty());
        NoteEffects shaken;
        shaken.vibrato = Vibrato::Slight;
        CHECK(lineOf(shaken, 0.0).empty());
    }
    SECTION("a bend and the whammy bar add up") {
        NoteEffects bent;
        bent.bend = BendCurve::bend(200);
        const auto line = lineOf(bent, 2.0, 0.0, BendCurve::bend(100));
        CHECK(line == std::vector<PitchPoint>{{.time = 0.0, .cents = 0.0},
                                              {.time = 1.0, .cents = 300.0},
                                              {.time = 2.0, .cents = 300.0}});
    }
    SECTION("slides in over a tenth of a second and out over a fifth") {
        NoteEffects slid;
        slid.slideIn = SlideIn::FromBelow;
        const auto line = lineOf(slid, 1.0, -500.0);
        REQUIRE(line.size() == 4);
        CHECK(line[0] == PitchPoint{.time = 0.0, .cents = -500.0});
        CHECK(line[1] == PitchPoint{.time = 0.1, .cents = 0.0});
        CHECK_THAT(line[2].time, WithinAbs(0.8, 1e-12));
        CHECK(line[2].cents == 0.0);
        CHECK(line[3].time == 1.0);
        CHECK_THAT(line[3].cents, WithinAbs(-500.0, 1e-9));
    }
    SECTION("each slide takes at most half a short note") {
        NoteEffects slid;
        slid.slideIn = SlideIn::FromAbove;
        const auto line = lineOf(slid, 0.1, 500.0);
        REQUIRE(line.size() == 3);
        CHECK(line[0] == PitchPoint{.time = 0.0, .cents = 500.0});
        CHECK_THAT(line[1].time, WithinAbs(0.05, 1e-12));
        CHECK(line[2].time == 0.1);
        CHECK_THAT(line[2].cents, WithinAbs(500.0, 1e-9));
    }
    SECTION("wide vibrato goes 50 cents either way at 5.5 Hz") {
        NoteEffects shaken;
        shaken.vibrato = Vibrato::Wide;
        const auto line = lineOf(shaken, 1.0);
        REQUIRE(line.size() > 20);
        CHECK(line[1].time == 1.0 / 22.0);
        CHECK_THAT(line[1].cents, WithinAbs(50.0, 1e-9));
        CHECK_THAT(line[3].cents, WithinAbs(-50.0, 1e-9));
        const auto [low, high] = std::ranges::minmax(line, {}, &PitchPoint::cents);
        CHECK_THAT(high.cents, WithinAbs(50.0, 1e-9));
        CHECK_THAT(low.cents, WithinAbs(-50.0, 1e-9));
    }
}

TEST_CASE("Vibrato with the whammy bar shakes a note as its own does", "[core][pitch-line]") {
    // ADR-0478.
    NoteEffects shaken;
    shaken.vibrato = Vibrato::Wide;
    const std::vector<PitchPoint> own = lineOf(shaken, 1.0);
    REQUIRE(own.size() > 2);
    CHECK(lineOf({}, 1.0, 0.0, {}, Vibrato::Wide) == own);
    CHECK(lineOf({}, 1.0) != own);
}

TEST_CASE("The whammy bar goes as a hand takes it, and each string as far as it gives",
          "[core][pitch-line]") {
    const auto dived = [](const BendCurve& curve, double share) {
        std::vector<double> times;
        std::vector<PitchPoint> line;
        ghostnote::core::pitchLine({}, curve, Vibrato::None, true, 1.0, 0.0, times, line,
                                   {.bar = share});
        return line;
    };
    const auto at = [](const std::vector<PitchPoint>& line, double time) {
        const auto after = std::ranges::find_if(
            line, [&](const PitchPoint& point) { return point.time >= time - 1e-9; });
        REQUIRE(after != line.end());
        return after->cents;
    };
    const BendCurve dive({{.position = 0, .cents = 0},
                          {.position = 50, .cents = -700},
                          {.position = 100, .cents = -700}});
    const auto line = dived(dive, 1.0);
    CHECK(at(line, 0.06) == 0.0); // it sets off late
    CHECK_THAT(at(line, 0.5), WithinAbs(-700.0, 1e-9));
    CHECK_THAT(line.back().cents, WithinAbs(-700.0, 1e-9));
    CHECK(std::ranges::is_sorted(line, std::ranges::greater{}, &PitchPoint::cents));
    // Little by little: the first of its eight parts is not a tenth of the way.
    CHECK(at(line, 0.06 + (0.44 / 8.0)) > -70.0);
    CHECK_THAT(at(line, 0.28), WithinAbs(-350.0, 1e-9));
    // It goes through a point on its way without stopping there.
    const auto through = dived(BendCurve({{.position = 0, .cents = 0},
                                          {.position = 50, .cents = -300},
                                          {.position = 100, .cents = -600}}),
                               1.0);
    CHECK_THAT(at(through, 0.5), WithinAbs(-300.0, 1e-9));
    CHECK(at(through, 0.5 + (0.44 / 8.0) + 0.06) < -340.0);

    using ghostnote::core::barShare;
    const std::vector<int> all{6, 5, 4, 3, 2, 1};
    CHECK(barShare(6, all) == 1.0);
    CHECK_THAT(barShare(1, all), WithinAbs(134.0 / 401.0, 1e-9));
    CHECK(barShare(1, std::vector<int>{1}) == 1.0);
    CHECK(barShare(3, std::vector<int>{3, 2, 1}) == 1.0);
    // Up three semitones with the third string, two with the second, one with the first.
    const BendCurve up({{.position = 0, .cents = 0}, {.position = 100, .cents = 300}});
    CHECK_THAT(dived(up, barShare(2, std::vector<int>{3, 2})).back().cents, WithinAbs(200.0, 10.0));
    CHECK_THAT(dived(up, barShare(1, std::vector<int>{3, 1})).back().cents, WithinAbs(110.0, 15.0));
}

TEST_CASE("On a fret the vibrato comes in late and opens little by little", "[core][pitch-line]") {
    // ADR-0498.
    SECTION("a fifth of a second into a plain note, open half a second later") {
        const auto line = shakenOnAFret(2.0);
        CHECK(furthest(line, 0.0, 0.0, 0.2) == 0.0);
        CHECK(furthest(line, 0.0, 0.21, 0.3) > 0.0);
        CHECK(furthest(line, 0.0, 0.21, 0.3) < 15.0);
        CHECK(furthest(line, 0.0, 0.3, 0.6) < 45.0);
        CHECK_THAT(furthest(line, 0.0, 0.7, 2.0), WithinAbs(50.0, 1e-9));
    }
    SECTION("once the bend is up") {
        const auto line = shakenOnAFret(2.0, BendCurve::bend(200)); // up at half the note
        for (const PitchPoint& point : line) {
            if (point.time <= 1.0) {
                CHECK_THAT(point.cents, WithinAbs(200.0 * point.time, 1e-9));
            }
        }
        CHECK(furthest(line, 200.0, 1.0, 1.1) < 15.0);
        CHECK_THAT(furthest(line, 200.0, 1.5, 2.0), WithinAbs(50.0, 1e-9));
    }
    SECTION("a string bent before it is struck waits as a plain note does") {
        const auto line = shakenOnAFret(2.0, BendCurve::preBend(200));
        CHECK(furthest(line, 200.0, 0.0, 0.2) == 0.0);
        CHECK_THAT(furthest(line, 200.0, 0.7, 2.0), WithinAbs(50.0, 1e-9));
    }
    SECTION("almost at once in a short note, which still shakes in full") {
        const auto line = shakenOnAFret(0.25);
        CHECK(furthest(line, 0.0, 0.0, 0.0625) == 0.0);
        CHECK_THAT(furthest(line, 0.0, 0.0625, 0.25), WithinAbs(50.0, 1e-9));
    }
    SECTION("a bend up to the end of the note leaves its last quarter to shake") {
        const BendCurve slow({{.position = 0, .cents = 0}, {.position = 100, .cents = 200}});
        const auto line = shakenOnAFret(2.0, slow);
        double early = 0.0;
        double late = 0.0;
        for (const PitchPoint& point : line) {
            double& most = point.time <= 1.5 ? early : late;
            most = std::max(most, std::abs(point.cents - (100.0 * point.time)));
        }
        CHECK_THAT(early, WithinAbs(0.0, 1e-9));
        CHECK_THAT(late, WithinAbs(50.0, 1e-9));
    }
    SECTION("without frets it shakes from the start") {
        NoteEffects shaken;
        shaken.vibrato = Vibrato::Wide;
        CHECK_THAT(furthest(lineOf(shaken, 1.0), 0.0, 0.0, 0.05), WithinAbs(50.0, 1e-9));
    }
}

namespace {

using ghostnote::core::PitchTouch;

std::vector<PitchPoint> byHand(const NoteEffects& effects, double length, PitchTouch touch,
                               bool fretted = true, const BendCurve& whammy = {},
                               Vibrato bar = Vibrato::None, double slideOut = 0.0) {
    std::vector<double> times;
    std::vector<PitchPoint> line;
    ghostnote::core::pitchLine(effects, whammy, bar, fretted, length, slideOut, times, line, touch);
    return line;
}

NoteEffects shaking(Vibrato vibrato, const BendCurve& bend = {}) {
    NoteEffects effects;
    effects.vibrato = vibrato;
    effects.bend = bend;
    return effects;
}

// The tops of a line: the points above both of their neighbours.
std::vector<PitchPoint> topsOf(const std::vector<PitchPoint>& line) {
    std::vector<PitchPoint> tops;
    for (std::size_t i = 1; i + 1 < line.size(); ++i) {
        if (line[i].cents > line[i - 1].cents && line[i].cents > line[i + 1].cents) {
            tops.push_back(line[i]);
        }
    }
    return tops;
}

double at(const std::vector<PitchPoint>& line, double time) {
    const auto after = std::ranges::lower_bound(line, time, {}, &PitchPoint::time);
    REQUIRE(after != line.end());
    return after->cents;
}

} // namespace

TEST_CASE("A hand never shakes a note twice alike", "[core][pitch-line]") {
    // ADR-0513.
    const auto line = byHand(shaking(Vibrato::Wide), 6.0, {.seed = 11, .pushed = true});
    CHECK(line == byHand(shaking(Vibrato::Wide), 6.0, {.seed = 11, .pushed = true}));
    CHECK(line != byHand(shaking(Vibrato::Wide), 6.0, {.seed = 12, .pushed = true}));
    std::vector<PitchPoint> tops = topsOf(line);
    std::erase_if(tops, [](const PitchPoint& top) { return top.time < 1.2; }); // still opening
    REQUIRE(tops.size() > 15);
    std::vector<double> cycles;
    for (std::size_t i = 1; i < tops.size(); ++i) {
        cycles.push_back(tops[i].time - tops[i - 1].time);
    }
    const auto [shortest, longest] = std::ranges::minmax(cycles);
    CHECK(shortest > 0.16); // about 5 Hz
    CHECK(longest < 0.25);
    CHECK(longest - shortest > 0.01);
    const auto [low, high] = std::ranges::minmax(tops, {}, &PitchPoint::cents);
    CHECK(high.cents - low.cents > 5.0);
    CHECK(high.cents < 80.0 * 1.3 * 1.18);
    CHECK(low.cents > 80.0 * 0.7 * 0.82);
    // It waits, and opens little by little.
    CHECK(furthest(line, 0.0, 0.0, 0.2) == 0.0);
    CHECK(furthest(line, 0.0, 0.0, 0.45) < 0.5 * high.cents);
}

TEST_CASE("A string pushed across the neck only goes up from its note, and down from its bend",
          "[core][pitch-line]") {
    const PitchTouch pushed{.seed = 5, .pushed = true};
    const auto plain = byHand(shaking(Vibrato::Slight), 3.0, pushed);
    const auto [low, high] = std::ranges::minmax(plain, {}, &PitchPoint::cents);
    CHECK(low.cents >= 0.0);
    CHECK(high.cents > 15.0);
    CHECK(high.cents < 50.0);

    const auto bent = byHand(shaking(Vibrato::Slight, BendCurve::bend(200)), 3.0, pushed);
    const double top = at(bent, 1.5); // where the bend is up and the vibrato starts
    CHECK_THAT(top, WithinAbs(200.0, 6.0));
    for (const PitchPoint& point : bent) {
        CHECK(point.cents <= top + 1e-9);
    }
    CHECK(furthest(bent, top, 2.0, 3.0) > 15.0);
    // Let go of its bend, or bent by less than it shakes, it does not go under its fret.
    for (const BendCurve& bend : {BendCurve::bendRelease(200), BendCurve::bend(25)}) {
        const auto line = byHand(shaking(Vibrato::Wide, bend), 3.0, pushed);
        CHECK(std::ranges::min(line, {}, &PitchPoint::cents).cents > -1e-9);
        CHECK(furthest(line, 0.0, 2.0, 3.0) > 30.0);
    }

    // Rolled along the string it goes both ways, as it does on a violin.
    for (const bool fretted : {true, false}) {
        const auto rolled = byHand(shaking(Vibrato::Slight), 3.0, {.seed = 5}, fretted);
        const auto [under, over] = std::ranges::minmax(rolled, {}, &PitchPoint::cents);
        CHECK(under.cents < -8.0);
        CHECK(over.cents > 8.0);
        CHECK(furthest(rolled, 0.0, 0.0, 0.2) == 0.0);
    }
    // So does the bar, whoever pushes the string.
    const auto barred = byHand({}, 3.0, pushed, true, {}, Vibrato::Wide);
    CHECK(std::ranges::min(barred, {}, &PitchPoint::cents).cents < -30.0);
}

TEST_CASE("A hand eases into a bend and misses it by a little", "[core][pitch-line]") {
    double sum = 0.0;
    double least = 0.0;
    double most = 0.0;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        NoteEffects bent;
        bent.bend = BendCurve::bend(200);
        const auto line = byHand(bent, 2.0, {.seed = ghostnote::core::mixed(9, seed)});
        CHECK(line.front() == PitchPoint{.time = 0.0, .cents = 0.0});
        const double top = line.back().cents;
        CHECK(at(line, 1.0) == top); // held, it does not move
        // Slow to set off and to arrive.
        CHECK(at(line, 0.25) < 0.2 * top);
        CHECK(at(line, 0.75) > 0.8 * top);
        CHECK_THAT(at(line, 0.5), WithinAbs(top / 2.0, 1e-9));
        sum += (top - 200.0) / 200.0;
        least = std::min(least, top - 200.0);
        most = std::max(most, top - 200.0);
    }
    CHECK_THAT(sum, WithinAbs(-1.5, 0.7)); // a little flat
    CHECK(least >= -6.0);
    CHECK(most <= 6.0);
    CHECK(most - least > 5.0);

    // Let go, the string is back on its note.
    NoteEffects released;
    released.bend = BendCurve::bendRelease(200);
    CHECK(byHand(released, 2.0, {.seed = 3}).back().cents == 0.0);
}

TEST_CASE("A note off its pitch stays off, and a slight vibrato may come unasked",
          "[core][pitch-line]") {
    CHECK(byHand({}, 1.0, {.seed = 3}).empty());
    CHECK(byHand({}, 1.0, {.seed = 3, .cents = 4.0}) ==
          std::vector<PitchPoint>{{.time = 0.0, .cents = 4.0}, {.time = 1.0, .cents = 4.0}});
    // Without a human touch it is the even one that is written.
    CHECK(byHand({}, 2.0, {.vibrates = true}) == byHand(shaking(Vibrato::Slight), 2.0, {}));
    CHECK(byHand({}, 2.0, {.seed = 3, .vibrates = true}) ==
          byHand(shaking(Vibrato::Slight), 2.0, {.seed = 3}));
    CHECK(byHand(shaking(Vibrato::Wide), 2.0, {.vibrates = true}) ==
          byHand(shaking(Vibrato::Wide), 2.0, {}));
}
