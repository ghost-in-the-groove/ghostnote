// SPDX-License-Identifier: AGPL-3.0-or-later
// What each mix parameter is, said once (ADR-0456, section 7): one test walks
// every parameter and holds what the song, the validator and the settling say
// about it to its row, so that a new parameter fails here until each has it.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using core::MixChange;
using core::MixParameter;
using core::MixParameterFacts;
using core::MixRole;

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

core::Song oneGuitar() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(2);
    return song;
}

MixChange changeOf(MixParameter parameter, double value, bool gradual = false) {
    return {.measure = 1, .parameter = parameter, .value = value, .gradual = gradual};
}

// What setMixChanges() answers to one change, true when it takes it.
bool taken(MixParameter parameter, double value, bool gradual = false) {
    core::Song song = oneGuitar();
    try {
        song.setMixChanges(0, {changeOf(parameter, value, gradual)});
    } catch (const std::invalid_argument&) {
        return false;
    }
    return !core::malformation(song).has_value();
}

template <class Visit>
void forEachParameter(Visit&& visit) {
    for (std::size_t p = 0; p < core::kEnumCount<MixParameter>; ++p) {
        visit(static_cast<MixParameter>(p));
    }
}

} // namespace

TEST_CASE("mix parameters: every parameter has its row and its name", "[core][mix]") {
    forEachParameter([](MixParameter parameter) {
        const MixParameterFacts& row = core::mixParameterFacts(parameter);
        CAPTURE(core::nameOf(parameter));
        CHECK(row.parameter == parameter);
        CHECK(core::parseName<MixParameter>(std::string_view(core::nameOf(parameter))) ==
              parameter);
        CHECK(row.low < row.high);
        // What a row says about where its value stands before the first change.
        CHECK((row.inMix != nullptr) == (row.role == MixRole::Fader));
        CHECK((row.inSends != nullptr) == (row.role == MixRole::Send));
        CHECK_FALSE((row.wholeNumbers && row.mayBeGradual));
    });
}

TEST_CASE("mix parameters: a fresh track starts inside every range", "[core][mix]") {
    const core::Song song = oneGuitar();
    forEachParameter([&](MixParameter parameter) {
        const MixParameterFacts& row = core::mixParameterFacts(parameter);
        CAPTURE(core::nameOf(parameter));
        CHECK(row.accepts(core::startValue(song.track(0), parameter)));
    });
    CHECK(core::startValue(song.track(0), MixParameter::Volume) == core::TrackMix::kDefaultVolume);
    CHECK(core::startValue(song.track(0), MixParameter::Program) ==
          song.track(0).instrument().midiProgram);
}

TEST_CASE("mix parameters: a value just outside the range is refused", "[core][mix]") {
    forEachParameter([](MixParameter parameter) {
        const MixParameterFacts& row = core::mixParameterFacts(parameter);
        CAPTURE(core::nameOf(parameter));
        // Both ends are values a change may hold, and the song stays well formed.
        CHECK(taken(parameter, row.low));
        CHECK(taken(parameter, row.high));
        // A hair outside is not; nor is what is not a number.
        CHECK_FALSE(taken(parameter, std::nextafter(row.low, -kInf)));
        CHECK_FALSE(taken(parameter, std::nextafter(row.high, kInf)));
        CHECK_FALSE(taken(parameter, std::numeric_limits<double>::quiet_NaN()));
        CHECK_FALSE(taken(parameter, kInf));
        // A whole number only where the row says so.
        CHECK(taken(parameter, (row.low + row.high) / 2.0 + 0.25) != row.wholeNumbers);
        // Gradual only where the row says so.
        CHECK(taken(parameter, row.low, true) == row.mayBeGradual);
    });
}

TEST_CASE("mix parameters: a track's own values are held to the same ranges", "[core][mix]") {
    core::Song song = oneGuitar();
    for (const MixParameter parameter : {MixParameter::Volume, MixParameter::Pan}) {
        const MixParameterFacts& row = core::mixParameterFacts(parameter);
        CAPTURE(core::nameOf(parameter));
        for (const double value : {row.low, row.high}) {
            core::TrackMix mix;
            mix.*row.inMix = value;
            CHECK_NOTHROW(song.track(0).setMix(mix));
            CHECK(core::mixAccepted(mix));
        }
        for (const double value :
             {std::nextafter(row.low, -kInf), std::nextafter(row.high, kInf)}) {
            core::TrackMix mix;
            mix.*row.inMix = value;
            CHECK_THROWS_AS(song.track(0).setMix(mix), std::invalid_argument);
            CHECK_FALSE(core::mixAccepted(mix));
        }
    }
    for (const MixParameter parameter : {MixParameter::ReverbSend, MixParameter::DelaySend}) {
        const MixParameterFacts& row = core::mixParameterFacts(parameter);
        CAPTURE(core::nameOf(parameter));
        for (const double value : {row.low, row.high}) {
            core::TrackSends sends;
            sends.*row.inSends = value;
            CHECK_NOTHROW(song.track(0).setSends(sends));
        }
        for (const double value :
             {std::nextafter(row.low, -kInf), std::nextafter(row.high, kInf)}) {
            core::TrackSends sends;
            sends.*row.inSends = value;
            CHECK_THROWS_AS(song.track(0).setSends(sends), std::invalid_argument);
        }
    }
}

TEST_CASE("mix parameters: a change at the very start sets the value it stands for",
          "[core][mix]") {
    const core::Song song = oneGuitar();
    forEachParameter([&](MixParameter parameter) {
        const MixParameterFacts& row = core::mixParameterFacts(parameter);
        CAPTURE(core::nameOf(parameter));
        for (const double value : {row.low, row.high}) {
            const core::SettledMix settled = core::settleMixChanges(
                song, 0,
                std::vector<MixChange>{{.measure = 0, .parameter = parameter, .value = value}});
            CHECK(settled.changes.empty());
            const double held = row.inMix != nullptr     ? settled.mix.*row.inMix
                                : row.inSends != nullptr ? settled.sends.*row.inSends
                                                         : static_cast<double>(settled.program);
            CHECK(held == value);
        }
    });
}

TEST_CASE("mix parameters: what moves the fader and what moves a send", "[core][mix]") {
    forEachParameter([](MixParameter parameter) {
        const MixParameterFacts& row = core::mixParameterFacts(parameter);
        core::Song song = oneGuitar();
        song.setMixChanges(0, {changeOf(parameter, row.low)});
        CAPTURE(core::nameOf(parameter));
        CHECK(core::hasChanges(song.track(0), parameter));
        CHECK(core::hasLevelChanges(song.track(0)) == (row.role == MixRole::Fader));
        CHECK(core::hasSendChanges(song.track(0)) == (row.role == MixRole::Send));
    });
}
