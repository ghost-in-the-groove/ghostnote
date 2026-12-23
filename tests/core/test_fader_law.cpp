// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/fader_law.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ghostnote::core;
using Catch::Approx;

TEST_CASE("fader law: unity at a fader's default, silence at its foot", "[core][mix]") {
    CHECK(faderGain(TrackMix::kDefaultVolume) == 1.0);
    CHECK(faderGain(kMasterUnity, kMasterUnity) == 1.0);
    CHECK(faderGain(0.4) == Approx(0.25));
    CHECK(faderDecibels(TrackMix::kDefaultVolume) == 0.0);
    CHECK(std::isinf(faderDecibels(0.0)));
    CHECK(faderPosition(0.0) == TrackMix::kDefaultVolume);
    CHECK(faderPosition(faderDecibels(0.5)) == Approx(0.5));
    CHECK(faderPosition(kFaderSilenceDb) == 0.0);
    CHECK(faderPosition(40.0) == 1.0); // held to the top
}
