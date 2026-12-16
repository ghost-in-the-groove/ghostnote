// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's written tempo walked once (ADR-0388): its seconds agree with the
// song's own (Song::secondsAt()) through gradual changes, meter changes and
// fermatas, and a speed scales them.
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo_map.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Fermata;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::TempoMap;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;

namespace {

// Five measures at quarter = 60: an accelerando from the first to 120 at the
// third, a step to 80 in the fourth, a measure of 3/4 and a held whole note
// (a fermata) in the last.
Song rampsAndHolds() {
    Song song;
    song.setStartTempo(Tempo(60.0));
    song.addTrack(Track("Keys", Instrument{.name = "Keys"}, {Staff{}}));
    song.appendMeasures(5);
    song.measureHeader(0).tempoChanges.push_back(
        TempoChange{.offset = Fraction(0), .tempo = Tempo(60.0), .gradual = true});
    song.measureHeader(2).tempoChanges.push_back(
        TempoChange{.offset = Fraction(0), .tempo = Tempo(120.0), .gradual = true});
    song.measureHeader(3).tempoChanges.push_back(
        TempoChange{.offset = Fraction(1, 4), .tempo = Tempo(80.0), .gradual = false});
    song.measureHeader(3).timeSignature = TimeSignature(3, 4);
    song.measureHeader(4).timeSignature = TimeSignature(3, 4);
    Beat held{.duration = Duration(NoteValue::Half), .notes = {Note{.pitch = Pitch::fromMidi(60)}}};
    held.effects.fermata = Fermata::Normal;
    song.track(0).staff(0).measure(4).voices[0].beats.push_back(held);
    return song;
}

} // namespace

TEST_CASE("Tempo map: the measures start where the song says they do", "[core][tempo]") {
    const Song song = rampsAndHolds();
    const TempoMap map(song);
    const std::vector<double> starts = map.measureStarts(song);
    REQUIRE(starts.size() == song.measureCount() + 1);
    for (std::size_t m = 0; m <= song.measureCount(); ++m) {
        INFO("measure " << m);
        CHECK_THAT(starts[m], WithinAbs(song.secondsAt(m), 1e-9));
    }
    // The ramp makes the first measures shorter than four seconds; the hold
    // makes the last longer than its written 3/4 at quarter = 80.
    CHECK(starts[2] - starts[1] < 4.0);
    CHECK(starts[5] - starts[4] > 3.0 * 60.0 / 80.0);
}

TEST_CASE("Tempo map: an offset into a measure, through a change and a hold", "[core][tempo]") {
    const Song song = rampsAndHolds();
    const TempoMap map(song);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        for (const Fraction offset :
             {Fraction(0), Fraction(1, 8), Fraction(1, 4), Fraction(5, 8)}) {
            if (offset >= song.measureHeader(m).timeSignature.measureLength()) {
                continue;
            }
            INFO("measure " << m << ", offset " << offset.toDouble());
            CHECK_THAT(song.secondsAt(m) + map.secondsInto(m, offset.toDouble()),
                       WithinAbs(song.secondsAt(m, offset), 1e-9));
        }
    }
}

TEST_CASE("Tempo map: a speed scales every second", "[core][tempo]") {
    const Song song = rampsAndHolds();
    const std::vector<double> written = TempoMap(song).measureStarts(song);
    const std::vector<double> slow = TempoMap(song, 0.5).measureStarts(song);
    REQUIRE(slow.size() == written.size());
    for (std::size_t m = 0; m < written.size(); ++m) {
        CHECK_THAT(slow[m], WithinAbs(2.0 * written[m], 1e-9));
    }
}

TEST_CASE("Tempo map: the measures played one after another, repeats unrolled", "[core][tempo]") {
    Song song = rampsAndHolds();
    song.measureHeader(1).repeatStart = true;
    song.measureHeader(2).repeatTimes = 2; // plays 0, 1, 2, 1, 2, 3, 4
    const TempoMap map(song);
    const std::vector<double> written = map.measureStarts(song);
    const std::vector<std::size_t> order = song.playOrder();
    REQUIRE(order == std::vector<std::size_t>{0, 1, 2, 1, 2, 3, 4});

    std::vector<std::size_t> visited;
    double before = 0.0;
    const double end =
        map.forEachPlayedMeasure(song, order, [&](std::size_t m, double start, double stop) {
            CHECK_THAT(start, WithinAbs(before, 1e-12));
            CHECK_THAT(stop - start, WithinAbs(written[m + 1] - written[m], 1e-9));
            visited.push_back(m);
            before = stop;
        });
    CHECK(visited == order);
    CHECK_THAT(end, WithinAbs(before, 1e-12));
    CHECK_THAT(end, WithinAbs(written.back() + (written[3] - written[1]), 1e-9));
}

TEST_CASE("Tempo map: wholesInto() undoes secondsInto() through ramps, steps and holds",
          "[core][tempo]") {
    const Song song = rampsAndHolds();
    const TempoMap map(song);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const double length = song.measureHeader(m).timeSignature.measureLength().toDouble();
        // From the start to well past the end of the measure, where the last
        // tempo goes on.
        for (int step = 0; step <= 40; ++step) {
            const double offset = length * 1.5 * step / 40.0;
            INFO("measure " << m << " offset " << offset);
            CHECK_THAT(map.wholesInto(m, map.secondsInto(m, offset)), WithinAbs(offset, 1e-9));
        }
    }
}
