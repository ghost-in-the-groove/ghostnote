// SPDX-License-Identifier: AGPL-3.0-or-later
// What the transient shaper listens to (ADR-0349, ADR-0449): the followers'
// steps, their difference in dB and the gain that asks for, which the
// processor and the window share.
#include <ghostnote/core/transient_curve.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using Catch::Approx;
using namespace ghostnote::core;

TEST_CASE("Transient curve: nothing in the dead zone, all of it past the ranges",
          "[core][effects][transient-shaper]") {
    CHECK(transientGainDb(0.0, 12.0, -12.0) == 0.0);
    CHECK(transientGainDb(kTransientDeadDb, 12.0, -12.0) == 0.0);
    CHECK(transientGainDb(-kTransientDeadDb, 12.0, -12.0) == 0.0);
    CHECK(transientGainDb(kTransientAttackFullDb, 12.0, -12.0) == Approx(12.0));
    CHECK(transientGainDb(40.0, 12.0, -12.0) == Approx(12.0));
    CHECK(transientGainDb(kTransientSustainFullDb, 12.0, -12.0) == Approx(-12.0));
    CHECK(transientGainDb(-40.0, 12.0, -12.0) == Approx(-12.0));
    // Half way into the attack's range, half of it.
    CHECK(transientGainDb(kTransientDeadDb + (0.5 * kTransientAttackRangeDb), 10.0, 0.0) ==
          Approx(5.0));
}

TEST_CASE("Transient curve: a sound that starts raises the fast follower over the slow",
          "[core][effects][transient-shaper]") {
    const TransientSteps steps = TransientSteps::at(100.0, 48000.0);
    CHECK(steps.fast > steps.chase);
    CHECK(steps.chase > steps.letGo);
    TransientFollowers f;
    for (int i = 0; i < 48000; ++i) {
        advanceFollowers(f, steps, 0.01); // a steady sound: they meet
    }
    CHECK(followersDifferenceDb(f) == Approx(0.0).margin(0.01));
    CHECK(followerDb(f.fast) == Approx(-20.0).margin(0.01));
    for (int i = 0; i < 480; ++i) {
        advanceFollowers(f, steps, 1.0); // ten ms of a start
    }
    CHECK(followersDifferenceDb(f) > kTransientDeadDb);
    for (int i = 0; i < 4800; ++i) {
        advanceFollowers(f, steps, 0.0); // a hundred ms of its fall
    }
    CHECK(followersDifferenceDb(f) < -kTransientDeadDb);
}

TEST_CASE("Transient curve: a faster speed has bigger steps", "[core][effects][transient-shaper]") {
    const TransientSteps slow = TransientSteps::at(50.0, 48000.0);
    const TransientSteps quick = TransientSteps::at(200.0, 48000.0);
    CHECK(quick.fast > slow.fast);
    CHECK(quick.letGo > slow.letGo);
}
