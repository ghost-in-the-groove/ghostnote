// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/pitch_line.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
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
                               const BendCurve& whammy = {}, Vibrato bar = Vibrato::None) {
    std::vector<double> times;
    std::vector<PitchPoint> line;
    ghostnote::core::pitchLine(effects, whammy, bar, length, slideOut, times, line);
    return line;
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
