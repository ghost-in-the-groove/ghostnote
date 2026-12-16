// SPDX-License-Identifier: AGPL-3.0-or-later
// What a delay does to a single sound (ADR-0346, ADR-0446), from its values and
// the tempo: the time between repeats in ms or in note values, held to the
// line's room; each repeat's level from the mix, the feedback and the cuts;
// the sides in ping-pong; where the list ends; and the repeats worked out
// again only when a value they depend on, or the tempo, changes. The audio
// tests hold these numbers to what an impulse comes out as.
#include <ghostnote/core/delay_repeats.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <span>

namespace {

using Catch::Approx;
using ghostnote::core::DelayMode;
using ghostnote::core::DelayRepeats;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::TempoSync;
using P = ghostnote::core::DelayParameter;

// A delay with every value of its own, then `time` ms, `feedback` %, the mix
// at 100 % and no cuts.
Effect delay(double time, double feedback) {
    Effect effect = Effect::of(EffectKind::Delay);
    effect.values[P::kTime] = time;
    effect.values[P::kTimeNote] = static_cast<double>(TempoSync::Off);
    effect.values[P::kFeedback] = feedback;
    effect.values[P::kLowCut] = 0.0;
    effect.values[P::kHighCut] = 20000.0;
    effect.values[P::kMix] = 100.0;
    return effect;
}

} // namespace

TEST_CASE("Delay repeats: the time is in ms, or a note value at the tempo, held to the room",
          "[core][effects][delay]") {
    Effect effect = delay(375.0, 50.0);
    CHECK(ghostnote::core::delaySeconds(effect.values, 2.0) == Approx(0.375));
    // A note value ignores the ms: an eighth of a whole note of 2 s, and of 1.5 s.
    effect.values[P::kTimeNote] = static_cast<double>(TempoSync::Eighth);
    CHECK(ghostnote::core::delaySeconds(effect.values, 2.0) == Approx(0.25));
    CHECK(ghostnote::core::delaySeconds(effect.values, 1.5) == Approx(0.1875));
    effect.values[P::kTimeNote] = static_cast<double>(TempoSync::DottedQuarter);
    CHECK(ghostnote::core::delaySeconds(effect.values, 2.0) == Approx(0.75));
    // Never beyond what the line holds.
    effect.values[P::kTimeNote] = static_cast<double>(TempoSync::Whole);
    CHECK(ghostnote::core::delaySeconds(effect.values, 10.0) ==
          Approx(ghostnote::core::kMostDelaySeconds));
}

TEST_CASE("Delay repeats: each repeat is the feedback's share of the last, at the mix",
          "[core][effects][delay]") {
    Effect effect = delay(100.0, 50.0);
    effect.values[P::kMix] = 50.0;
    DelayRepeats repeats;
    REQUIRE(repeats.take(effect.values, 2.0));
    const auto list = repeats.repeats();
    REQUIRE(list.size() > 4);
    CHECK(repeats.seconds() == Approx(0.1));
    for (std::size_t n = 0; n < 4; ++n) {
        CHECK(list[n].seconds == Approx(0.1 * static_cast<double>(n + 1)));
        // 50 % mix is -6.02 dB, and each repeat 6.02 dB under the last.
        CHECK(list[n].levelDb == Approx(-6.0206 - (6.0206 * static_cast<double>(n))).margin(1e-3));
        // No cuts: the highs and the lows are the same.
        CHECK(list[n].highsDb == Approx(list[n].levelDb));
        CHECK(list[n].lowsDb == Approx(list[n].levelDb));
        CHECK_FALSE(list[n].right);
    }
    // It ends once a repeat is 60 dB under the first.
    CHECK(list.back().levelDb < list.front().levelDb - 54.0);
    CHECK(list.back().levelDb >= list.front().levelDb - DelayRepeats::kRangeDb - 6.1);
}

TEST_CASE("Delay repeats: no feedback is one repeat, no mix is none heard, and the list is bounded",
          "[core][effects][delay]") {
    DelayRepeats repeats;
    Effect effect = delay(100.0, 0.0);
    repeats.take(effect.values, 2.0);
    CHECK(repeats.repeats().size() == 1);
    CHECK(repeats.repeats()[0].levelDb == Approx(0.0));
    effect.values[P::kMix] = 0.0;
    repeats.take(effect.values, 2.0);
    REQUIRE(repeats.repeats().size() == 1);
    CHECK(repeats.repeats()[0].levelDb == -std::numeric_limits<double>::infinity());
    // At the most feedback the repeats fall slowly: the list stops at kMost.
    effect = delay(100.0, 95.0);
    repeats.take(effect.values, 2.0);
    CHECK(repeats.repeats().size() == DelayRepeats::kMost);
}

TEST_CASE("Delay repeats: in ping-pong every second repeat is on the right",
          "[core][effects][delay]") {
    Effect effect = delay(100.0, 60.0);
    effect.values[P::kMode] = static_cast<double>(DelayMode::PingPong);
    DelayRepeats repeats;
    repeats.take(effect.values, 2.0);
    CHECK(repeats.pingPong());
    const auto list = repeats.repeats();
    REQUIRE(list.size() > 4);
    for (std::size_t n = 0; n < list.size(); ++n) {
        CHECK(list[n].right == (n % 2 == 1));
    }
}

TEST_CASE("Delay repeats: the cuts take from each repeat as the filters do",
          "[core][effects][delay]") {
    constexpr double kRate = 48000.0;
    Effect effect = delay(100.0, 50.0);
    // No cuts, no loss.
    CHECK(ghostnote::core::delayCutsDb(effect.values, kRate, 1000.0) == Approx(0.0).margin(1e-9));
    // A high cut is down 3 dB at its frequency and 12 dB an octave above, not
    // far off a Butterworth of the second order.
    effect.values[P::kHighCut] = 4000.0;
    CHECK(ghostnote::core::delayCutsDb(effect.values, kRate, 4000.0) ==
          Approx(-3.0103).margin(1e-3));
    CHECK(ghostnote::core::delayCutsDb(effect.values, kRate, 400.0) > -0.01);
    CHECK(ghostnote::core::delayCutsDb(effect.values, kRate, 12000.0) < -9.0);
    // A low cut likewise, from below.
    effect.values[P::kHighCut] = 20000.0;
    effect.values[P::kLowCut] = 200.0;
    CHECK(ghostnote::core::delayCutsDb(effect.values, kRate, 200.0) ==
          Approx(-3.0103).margin(1e-3));
    CHECK(ghostnote::core::delayCutsDb(effect.values, kRate, 2000.0) > -0.01);
    CHECK(ghostnote::core::delayCutsDb(effect.values, kRate, 50.0) < -20.0);
    // Each repeat has been through them once more than the last: the highs
    // lose again at every one.
    effect.values[P::kLowCut] = 0.0;
    effect.values[P::kHighCut] = 3000.0;
    DelayRepeats repeats;
    repeats.take(effect.values, 2.0);
    const auto list = repeats.repeats();
    REQUIRE(list.size() > 3);
    const double perPass =
        ghostnote::core::delayCutsDb(effect.values, kRate, DelayRepeats::kHighsHz);
    CHECK(perPass < -3.0);
    for (std::size_t n = 1; n < 4; ++n) {
        const double step = list[n].highsDb - list[n - 1].highsDb;
        // The feedback's -6.02 dB and one more pass of the highs' loss.
        CHECK(step == Approx(-6.0206 + perPass).margin(1e-3));
        // The middle loses much less than the highs.
        CHECK(list[n].levelDb > list[n].highsDb);
    }
    CHECK(repeats.highCut());
    CHECK_FALSE(repeats.lowCut());
}

TEST_CASE("Delay repeats: they are worked out again only when a value they depend on changes",
          "[core][effects][delay]") {
    Effect effect = delay(100.0, 50.0);
    DelayRepeats repeats;
    CHECK(repeats.take(effect.values, 2.0));
    CHECK_FALSE(repeats.take(effect.values, 2.0));
    // A value the repeats do not depend on (the width, the character's drive).
    effect.values[P::kWidth] = 20.0;
    effect.values[P::kDrive] = 12.0;
    CHECK_FALSE(repeats.take(effect.values, 2.0));
    // One they do, the tempo, or the rate.
    effect.values[P::kFeedback] = 60.0;
    CHECK(repeats.take(effect.values, 2.0));
    CHECK_FALSE(repeats.take(effect.values, 2.0));
    effect.values[P::kTimeNote] = static_cast<double>(TempoSync::Quarter);
    CHECK(repeats.take(effect.values, 2.0));
    CHECK(repeats.seconds() == Approx(0.5));
    CHECK(repeats.take(effect.values, 1.0));
    CHECK(repeats.seconds() == Approx(0.25));
    CHECK(repeats.take(effect.values, 1.0, 44100.0));
}
