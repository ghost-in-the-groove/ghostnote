// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's mix changes asked by parameter, place and play order, and settled
// from what a file gives.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Fraction;
using ghostnote::core::MixChange;
using ghostnote::core::MixParameter;
using ghostnote::core::MixSettling;
using ghostnote::core::SettledMix;
using ghostnote::core::Song;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;

namespace {

Track presetTrack(std::string_view id) {
    const auto* preset = findInstrumentPreset(id);
    REQUIRE(preset != nullptr);
    return Track::fromPreset(*preset);
}

// A guitar (program 27 by its preset or not, as it comes) and a drum kit over
// four measures of 4/4, the third in 3/4.
Song guitarAndDrums() {
    Song song;
    song.addTrack(presetTrack("electric-guitar"));
    song.addTrack(presetTrack("drum-kit"));
    song.appendMeasures(4);
    song.measureHeader(2).timeSignature = TimeSignature(3, 4);
    return song;
}

MixChange volume(std::size_t measure, Fraction offset, double value, bool gradual = false) {
    return {.measure = measure,
            .offset = offset,
            .parameter = MixParameter::Volume,
            .value = value,
            .gradual = gradual};
}

MixChange pan(std::size_t measure, Fraction offset, double value) {
    return {.measure = measure, .offset = offset, .parameter = MixParameter::Pan, .value = value};
}

MixChange program(std::size_t measure, Fraction offset, int number) {
    return {.measure = measure,
            .offset = offset,
            .parameter = MixParameter::Program,
            .value = static_cast<double>(number)};
}

} // namespace

TEST_CASE("Mix changes: a parameter's, a measure's and the value before the first",
          "[core][mix changes]") {
    Song song = guitarAndDrums();
    song.setMixChanges(0, {volume(1, Fraction(1, 4), 0.5), pan(1, Fraction(1, 4), -0.5),
                           program(2, {}, 29), volume(3, {}, 0.25)});
    const Track& guitar = song.track(0);

    std::vector<double> volumes;
    for (const MixChange& change : ghostnote::core::changesOf(guitar, MixParameter::Volume)) {
        volumes.push_back(change.value);
    }
    CHECK(volumes == std::vector{0.5, 0.25});
    CHECK(ghostnote::core::changesIn(guitar, 1).size() == 2);
    CHECK(ghostnote::core::changesIn(guitar, 0).empty());
    CHECK(ghostnote::core::changesIn(guitar, 2).front().parameter == MixParameter::Program);
    CHECK(ghostnote::core::hasChanges(guitar, MixParameter::Program));
    CHECK(ghostnote::core::hasLevelChanges(guitar));
    CHECK_FALSE(ghostnote::core::hasChanges(song.track(1), MixParameter::Volume));

    song.setMixChanges(0, {program(2, {}, 29)});
    CHECK_FALSE(ghostnote::core::hasLevelChanges(song.track(0))); // a sound change is no lane

    CHECK(ghostnote::core::startValue(guitar, MixParameter::Volume) == guitar.mix().volume);
    CHECK(ghostnote::core::startValue(guitar, MixParameter::Pan) == guitar.mix().pan);
    CHECK(ghostnote::core::startValue(guitar, MixParameter::Program) ==
          guitar.instrument().midiProgram);
}

TEST_CASE("Mix changes: the value at a place holds after a sudden change and moves after a "
          "gradual one, in the score's time",
          "[core][mix changes]") {
    Song song = guitarAndDrums();
    // From the second beat of measure 1, the volume moves from 0.2 to 0.8,
    // reached at the start of measure 3: across 3/4 + 3/4 = 6/4.
    song.setMixChanges(0, {volume(1, Fraction(1, 4), 0.2, true), volume(3, {}, 0.8),
                           program(2, Fraction(1, 2), 30)});
    const double start = song.track(0).mix().volume;
    using ghostnote::core::mixValueAt;
    CHECK(mixValueAt(song, 0, MixParameter::Volume, 0, Fraction(3, 4)) == start);
    CHECK(mixValueAt(song, 0, MixParameter::Volume, 1, Fraction(1, 4)) == 0.2);
    // Halfway: three quarters into the six.
    CHECK_THAT(mixValueAt(song, 0, MixParameter::Volume, 2, Fraction(0)), WithinAbs(0.5, 1e-12));
    CHECK(mixValueAt(song, 0, MixParameter::Volume, 3, Fraction(1, 2)) == 0.8);
    CHECK(mixValueAt(song, 0, MixParameter::Program, 2, Fraction(1, 4)) ==
          song.track(0).instrument().midiProgram);
    CHECK(mixValueAt(song, 0, MixParameter::Program, 2, Fraction(1, 2)) == 30);
    CHECK_THROWS_AS(mixValueAt(song, 2, MixParameter::Volume, 0, {}), std::out_of_range);

    const std::vector<Fraction> places =
        ghostnote::core::writtenPlaces(song, song.track(0).mixChanges());
    CHECK(places == std::vector{Fraction(5, 4), Fraction(5, 2), Fraction(11, 4)});
}

TEST_CASE("Mix changes: the program in force just before a place", "[core][mix changes]") {
    Song song = guitarAndDrums();
    const int instrument = song.track(0).instrument().midiProgram;
    song.setMixChanges(0, {program(1, Fraction(1, 2), 30), volume(2, {}, 0.5), program(3, {}, 31)});
    const Track& guitar = song.track(0);
    CHECK(ghostnote::core::programBefore(guitar, 0, {}) == instrument);
    CHECK(ghostnote::core::programBefore(guitar, 1, Fraction(1, 2)) == instrument); // not its own
    CHECK(ghostnote::core::programBefore(guitar, 1, Fraction(3, 4)) == 30);
    CHECK(ghostnote::core::programBefore(guitar, 3, {}) == 30);
    CHECK(ghostnote::core::programBefore(guitar, 3, Fraction(1, 4)) == 31);
}

TEST_CASE("Mix changes: each is visited every time its measure is played, in play order",
          "[core][mix changes]") {
    Song song = guitarAndDrums();
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).repeatTimes = 2;
    song.setMixChanges(0, {pan(1, {}, 0.5), volume(1, Fraction(1, 2), 0.3), pan(3, {}, -1)});
    const std::vector<std::size_t> order = song.playOrder();
    REQUIRE(order == std::vector<std::size_t>{0, 1, 0, 1, 2, 3});

    std::vector<std::pair<std::size_t, double>> visited;
    ghostnote::core::forEachPlayed(song.track(0), order, [&](std::size_t k, const MixChange& c) {
        visited.emplace_back(k, c.value);
    });
    CHECK(visited == std::vector<std::pair<std::size_t, double>>{
                         {1, 0.5}, {1, 0.3}, {3, 0.5}, {3, 0.3}, {5, -1.0}});

    std::size_t none = 0;
    ghostnote::core::forEachPlayed(song.track(1), order,
                                   [&](std::size_t, const MixChange&) { ++none; });
    CHECK(none == 0);
}

TEST_CASE("Mix changes: two versions are compared on their sound changes alone",
          "[core][mix changes]") {
    const std::vector<MixChange> was{volume(0, Fraction(1, 4), 0.5), program(1, {}, 29),
                                     program(3, {}, 30)};
    std::vector<MixChange> is = was;
    is[0].value = 0.25; // a volume: no sound changed
    CHECK(ghostnote::core::sameSoundChanges(was, is));
    CHECK(ghostnote::core::soundChangeMeasures(was, is).empty());

    is = {volume(0, Fraction(1, 4), 0.5), program(1, {}, 31), program(2, {}, 30)};
    CHECK_FALSE(ghostnote::core::sameSoundChanges(was, is));
    // Measure 1 to another program, measure 2 added, measure 3 taken away.
    CHECK(ghostnote::core::soundChangeMeasures(was, is) == std::vector<std::size_t>{1, 2, 3});
    CHECK(ghostnote::core::soundChangeMeasures({}, was) == std::vector<std::size_t>{1, 3});
}

TEST_CASE("Mix changes settled: the last at a place counts, then one that repeats the value in "
          "force is none",
          "[core][mix changes]") {
    const Song song = guitarAndDrums();
    const double start = song.track(0).mix().volume;
    const std::vector<MixChange> read{
        volume(1, {}, 0.5),
        volume(1, {}, start),        // the last at this place, and the value in force: none
        volume(2, {}, 0.5),          // then 0.5 is new again
        pan(2, Fraction(1, 4), 0.0), // the pan in force
        volume(3, {}, 0.5),          // the volume in force
    };
    const SettledMix settled = ghostnote::core::settleMixChanges(song, 0, read);
    CHECK(settled.changes == std::vector{volume(2, {}, 0.5)});
    CHECK(settled.mix == song.track(0).mix());
    CHECK(settled.droppedSounds.empty());
}

TEST_CASE("Mix changes settled: one at the very start is the track's own", "[core][mix changes]") {
    const Song song = guitarAndDrums();
    const int instrument = song.track(0).instrument().midiProgram;
    const SettledMix settled = ghostnote::core::settleMixChanges(
        song, 0,
        std::vector{pan(0, {}, 0.5), program(0, {}, 30), volume(0, {}, 0.6),
                    program(0, Fraction(1, 4), 30), program(1, {}, instrument)});
    CHECK(settled.mix.pan == 0.5);
    CHECK(settled.mix.volume == 0.6);
    CHECK(settled.program == 30);
    // A program at the second beat keeps the start's: none. Back to the
    // instrument's preset program is a change.
    CHECK(settled.changes == std::vector{program(1, {}, instrument)});

    // A gradual one sets the start and moves on from there.
    const SettledMix gradual = ghostnote::core::settleMixChanges(
        song, 0, std::vector{volume(0, {}, 0.2, true), volume(1, {}, 0.9)});
    CHECK(gradual.mix.volume == 0.2);
    CHECK(gradual.changes == std::vector{volume(0, {}, 0.2, true), volume(1, {}, 0.9)});
}

TEST_CASE("Mix changes settled: where a gradual change arrives is kept, and Guitar Pro keeps its "
          "repeated levels",
          "[core][mix changes]") {
    const Song song = guitarAndDrums();
    const double start = song.track(0).mix().volume;
    // A swell starting from the value in force and arriving back at it.
    const std::vector<MixChange> read{volume(1, {}, start, true), volume(2, {}, 1.0, true),
                                      volume(3, {}, start), volume(3, Fraction(1, 2), start)};
    const SettledMix settled = ghostnote::core::settleMixChanges(song, 0, read);
    CHECK(settled.changes ==
          std::vector{volume(1, {}, start, true), volume(2, {}, 1.0, true), volume(3, {}, start)});

    const SettledMix kept =
        ghostnote::core::settleMixChanges(song, 0, read, MixSettling{.keepRepeatedLevels = true});
    CHECK(kept.changes == read);
    // Programs are never kept when they repeat.
    const SettledMix programs = ghostnote::core::settleMixChanges(
        song, 0, std::vector{program(1, {}, 40), program(2, {}, 40)},
        MixSettling{.keepRepeatedLevels = true});
    CHECK(programs.changes == std::vector{program(1, {}, 40)});
}

TEST_CASE("Mix changes settled: outside the song's measures they change nothing",
          "[core][mix changes]") {
    const Song song = guitarAndDrums();
    const SettledMix settled = ghostnote::core::settleMixChanges(
        song, 0,
        std::vector{volume(4, {}, 0.5), volume(2, Fraction(3, 4), 0.5),
                    volume(1, Fraction(-1, 4), 0.5), volume(1, Fraction(3, 4), 0.4)});
    CHECK(settled.changes == std::vector{volume(1, Fraction(3, 4), 0.4)}); // measure 2 is 3/4
    CHECK_THROWS_AS(ghostnote::core::settleMixChanges(song, 2, {}), std::out_of_range);
}

TEST_CASE("Mix changes settled: a drum track plays its kit, and says so only where a change would "
          "have played another program",
          "[core][mix changes]") {
    const Song song = guitarAndDrums();
    const int kit = song.track(1).instrument().midiProgram;
    const SettledMix settled = ghostnote::core::settleMixChanges(
        song, 1,
        std::vector{program(0, {}, 5), program(1, {}, 25), program(2, {}, kit), program(3, {}, 26),
                    program(3, Fraction(1, 4), 27), volume(3, {}, 0.5)});
    CHECK(settled.program == kit);
    CHECK(settled.changes == std::vector{volume(3, {}, 0.5)});
    CHECK(settled.droppedSounds == std::vector<std::size_t>{1, 3, 3});
}

namespace {

MixChange send(MixParameter which, std::size_t measure, Fraction offset, double value,
               bool gradual = false) {
    return {.measure = measure,
            .offset = offset,
            .parameter = which,
            .value = value,
            .gradual = gradual};
}

} // namespace

TEST_CASE("Send changes: a track's sends move during the song as volume and pan do (ADR-0456)",
          "[core][mix changes][sends]") {
    Song song = guitarAndDrums();
    song.track(0).setSends({.reverb = 0.5, .delay = 0.25});
    song.setMixChanges(0, {send(MixParameter::ReverbSend, 1, Fraction(1, 4), 1.0, true),
                           send(MixParameter::ReverbSend, 3, {}, 0.0),
                           send(MixParameter::DelaySend, 2, {}, 0.75)});
    const Track& guitar = song.track(0);
    CHECK(ghostnote::core::hasSendChanges(guitar));
    CHECK_FALSE(ghostnote::core::hasLevelChanges(guitar)); // no lane of the fader's
    CHECK(ghostnote::core::hasChanges(guitar, MixParameter::DelaySend));
    CHECK_FALSE(ghostnote::core::hasSendChanges(song.track(1)));
    CHECK(ghostnote::core::startValue(guitar, MixParameter::ReverbSend) == 0.5);
    CHECK(ghostnote::core::startValue(guitar, MixParameter::DelaySend) == 0.25);

    using ghostnote::core::mixValueAt;
    CHECK(mixValueAt(song, 0, MixParameter::ReverbSend, 1, {}) == 0.5);
    CHECK(mixValueAt(song, 0, MixParameter::ReverbSend, 1, Fraction(1, 4)) == 1.0);
    // From 1/4 into measure 1 to the start of measure 3: 3/4 + 3/4 (measure 2
    // is in 3/4); measure 2's start is half-way.
    CHECK_THAT(mixValueAt(song, 0, MixParameter::ReverbSend, 2, {}), WithinAbs(0.5, 1e-12));
    CHECK(mixValueAt(song, 0, MixParameter::ReverbSend, 3, {}) == 0.0);
    CHECK(mixValueAt(song, 0, MixParameter::DelaySend, 1, {}) == 0.25);
    CHECK(mixValueAt(song, 0, MixParameter::DelaySend, 2, {}) == 0.75);
}

TEST_CASE("Send changes: a send is from 0 to 1, a program is none of them",
          "[core][mix changes][sends]") {
    Song song = guitarAndDrums();
    CHECK_THROWS_AS(song.setMixChanges(0, {send(MixParameter::ReverbSend, 0, {}, 1.5)}),
                    std::invalid_argument);
    CHECK_THROWS_AS(song.setMixChanges(0, {send(MixParameter::DelaySend, 0, {}, -0.1)}),
                    std::invalid_argument);
    CHECK_THROWS_AS(song.setMixChanges(0, {send(MixParameter::DelaySend, 0, {}, std::nan(""))}),
                    std::invalid_argument);
    // Two changes of one send at one place are one too many; two sends are not.
    CHECK_THROWS_AS(song.setMixChanges(0, {send(MixParameter::ReverbSend, 0, {}, 0.5),
                                           send(MixParameter::ReverbSend, 0, {}, 0.6)}),
                    std::invalid_argument);
    CHECK_NOTHROW(song.setMixChanges(0, {send(MixParameter::ReverbSend, 0, {}, 0.5),
                                         send(MixParameter::DelaySend, 0, {}, 0.6)}));
}

TEST_CASE("Send changes settled: the very start is the track's send, a repeat is none",
          "[core][mix changes][sends]") {
    Song song = guitarAndDrums();
    song.track(0).setSends({.reverb = 0.25});
    const SettledMix settled = ghostnote::core::settleMixChanges(
        song, 0,
        std::vector{send(MixParameter::ReverbSend, 0, {}, 0.5),  // the start: its send
                    send(MixParameter::ReverbSend, 1, {}, 0.5),  // what is in force
                    send(MixParameter::ReverbSend, 2, {}, 0.75), // a change
                    send(MixParameter::DelaySend, 0, {}, 0.4),
                    send(MixParameter::DelaySend, 3, {}, 0.4, true)}, // gradual stays
        MixSettling{.keepRepeatedLevels = true}); // Guitar Pro keeps repeated levels, not sends
    CHECK(settled.sends == ghostnote::core::TrackSends{.reverb = 0.5, .delay = 0.4});
    CHECK(settled.changes == std::vector{send(MixParameter::ReverbSend, 2, {}, 0.75),
                                         send(MixParameter::DelaySend, 3, {}, 0.4, true)});
    // The start mix is the volume and pan alone.
    CHECK(settled.mix == song.track(0).mix());
}
