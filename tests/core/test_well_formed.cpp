// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure_batch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/utf8.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

/// A guitar track and a piano track over two measures of 4/4, a note in the
/// guitar's first measure: well formed.
Song guitarAndPiano() {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    Beat beat{.duration = Duration(NoteValue::Whole)};
    beat.notes = {song.track(0).staff(0).frettedNote(6, 3)};
    song.track(0).staff(0).measure(0).voices[0].beats = {std::move(beat)};
    return song;
}

/// The guitar's first note, to break.
Note& firstNote(Song& song) {
    return song.track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
}

/// What malformation() says, "" for a well-formed song.
std::string fault(const Song& song) {
    return malformation(song).value_or("");
}

} // namespace

TEST_CASE("Well formed: a new song and a song of notes are", "[core][well-formed]") {
    CHECK(fault(Song{}) == "");
    CHECK(fault(guitarAndPiano()) == "");
}

TEST_CASE("Well formed: values hold their ranges, stated once", "[core][well-formed]") {
    STATIC_REQUIRE(Tempo::inRange(Tempo::kMinBpm));
    STATIC_REQUIRE(Tempo::inRange(Tempo::kMaxBpm));
    STATIC_REQUIRE_FALSE(Tempo::inRange(Tempo::kMaxBpm + 1.0));
    STATIC_REQUIRE(Trill::inRange(0));
    STATIC_REQUIRE(Trill::inRange(-Trill::kMaxSemitones));
    STATIC_REQUIRE_FALSE(Trill::inRange(Trill::kMaxSemitones + 1));
    STATIC_REQUIRE(Beat::roomInRange(Beat::kMinRoom));
    STATIC_REQUIRE_FALSE(Beat::roomInRange(Beat::kMaxRoom + 1));
    CHECK_FALSE(Tempo::inRange(std::numeric_limits<double>::quiet_NaN()));

    Song song = guitarAndPiano();
    SECTION("a trill below the note is one") {
        firstNote(song).effects.trill = Trill{.semitones = -Trill::kMaxSemitones};
        CHECK(fault(song) == "");
    }
    SECTION("a trill past an octave is not") {
        firstNote(song).effects.trill =
            Trill{.semitones = static_cast<std::int8_t>(-Trill::kMaxSemitones - 1)};
        CHECK(fault(song) == "track 1 staff 1 measure 1 trill semitones -13 out of range");
    }
    SECTION("room") {
        song.track(0).staff(0).measure(0).voices[0].beats[0].room = Beat::kMaxRoom + 1;
        CHECK(fault(song) == "track 1 staff 1 measure 1 room 41 is out of range");
    }
    SECTION("fret") {
        firstNote(song).position->fret = Tuning::kMaxFret + 1;
        CHECK(fault(song) == std::format("track 1 staff 1 measure 1 uses fret {} outside 0..{}",
                                         Tuning::kMaxFret + 1, Tuning::kMaxFret));
    }
    SECTION("velocity") {
        firstNote(song).effects.velocity = {.mode = VelocityMode::Value, .value = 0};
        CHECK(fault(song) == "track 1 staff 1 measure 1 note velocity (value, 0) out of range");
    }
    SECTION("played timing") {
        firstNote(song).effects.timing = {.startOffset = 7681};
        CHECK(fault(song).starts_with("track 1 staff 1 measure 1 note timing (7681, "));
    }
    SECTION("repeat count") {
        song.measureHeader(1).repeatTimes = 1;
        CHECK(fault(song) == "measure 2 invalid repeatTimes 1");
    }
}

TEST_CASE("Well formed: changes sit inside their measure, in order", "[core][well-formed]") {
    Song song = guitarAndPiano();
    auto& changes = song.measureHeader(1).tempoChanges;
    SECTION("before the measure") {
        changes.push_back({.offset = Fraction(-1, 4), .tempo = Tempo(90)});
        CHECK(fault(song) == "measure 2 offset -1/4 is outside [0, 1)");
    }
    SECTION("at its end") {
        changes.push_back({.offset = Fraction(1), .tempo = Tempo(90)});
        CHECK(fault(song) == "measure 2 offset 1 is outside [0, 1)");
    }
    SECTION("finer than a song holds") {
        changes.push_back({.offset = Fraction(1, kMaxOffsetDenominator * 2), .tempo = Tempo(90)});
        CHECK(fault(song) == "measure 2 offset denominator 8388608 exceeds 4194304");
    }
    SECTION("out of order") {
        changes.push_back({.offset = Fraction(1, 2), .tempo = Tempo(90)});
        changes.push_back({.offset = Fraction(1, 4), .tempo = Tempo(100)});
        CHECK(fault(song) == "measure 2 tempo changes are not strictly ascending");
    }
    SECTION("in order") {
        changes.push_back({.offset = Fraction(1, 4), .tempo = Tempo(90)});
        changes.push_back({.offset = Fraction(1, 2), .tempo = Tempo(100), .gradual = true});
        CHECK(fault(song) == "");
    }
}

TEST_CASE("Well formed: every text is valid UTF-8", "[core][well-formed]") {
    const std::string bad = "caf\xC3"; // a sequence cut short
    CHECK_FALSE(isValidUtf8(bad));
    CHECK(isValidUtf8("caf\xC3\xA9"));
    CHECK_FALSE(isValidUtf8("\xED\xA0\x80")); // a UTF-16 surrogate
    CHECK(utf8SequenceLength("\xF0\x9F\x8E\xB8", 0) == 4);

    Song song = guitarAndPiano();
    SECTION("a credit") {
        song.info().title = bad;
        CHECK(fault(song) == "title is not valid UTF-8");
    }
    SECTION("a track's name") {
        song.track(1).setName(bad);
        CHECK(fault(song) == "track 2 is not valid UTF-8");
    }
    SECTION("a section") {
        song.measureHeader(1).section = bad;
        CHECK(fault(song) == "measure 2 is not valid UTF-8");
    }
    SECTION("a beat's text") {
        song.track(0).staff(0).measure(0).voices[0].beats[0].text =
            SharedOptional<std::string>(bad);
        CHECK(fault(song) == "track 1 staff 1 measure 1 is not valid UTF-8");
    }
}

TEST_CASE("Well formed: the parts of the song agree", "[core][well-formed]") {
    Song song = guitarAndPiano();
    SECTION("a measure's tuning has the staff's strings") {
        song.track(0).staff(0).measure(1).tuning =
            SharedOptional<Tuning>(*Tuning::parse("E1 A1 D2 G2"));
        CHECK(fault(song) == "track 1 staff 1 measure 2 retunes to 4 strings when staff has 6");
    }
    SECTION("a staff without strings takes no tuning") {
        song.track(1).staff(0).measure(0).tuning =
            SharedOptional<Tuning>(*Tuning::parse("E1 A1 D2 G2"));
        CHECK(fault(song) == "track 2 staff 1 measure 1 sets a tuning on a staff without strings");
    }
    SECTION("a note on a string the staff does not have") {
        firstNote(song).position->string = 7;
        CHECK(fault(song) == "track 1 staff 1 measure 1 uses string 7 when the staff allows 1..6");
    }
}

TEST_CASE("Well formed: what an edit makes opens again", "[core][well-formed]") {
    Document doc(guitarAndPiano());
    const Caret at{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .string = 6};
    doc.execute(setTrill(doc.song(), at, Trill{.semitones = -2}).command);
    doc.execute(setRoom(doc.song(), at, Beat::kMaxRoom).command);
    CHECK(fault(doc.song()) == "");
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.trill ==
          Trill{.semitones = -2});
}

TEST_CASE("Well formed: an edit past a limit is refused, so the song still saves",
          "[core][well-formed]") {
    const InstrumentPreset* piano = findInstrumentPreset("piano");
    REQUIRE(piano != nullptr);

    SECTION("one track too many") {
        Song song;
        song.appendMeasures(1);
        for (std::size_t t = 0; t < kMaxSongTracks; ++t) {
            song.addTrack(Track::fromPreset(*piano));
        }
        REQUIRE(fault(song) == "");
        CHECK_FALSE(hasRoomForTrack(song, 1));
        CHECK_THROWS_AS((void)insertTrack(song, song.trackCount(), Track::fromPreset(*piano)),
                        std::length_error);
    }
    SECTION("measures over all the staves") {
        // Ten pianos of two staves: 20 staves, so 25000 measures at most.
        Song song;
        for (int t = 0; t < 10; ++t) {
            song.addTrack(Track::fromPreset(*piano));
        }
        const std::size_t most = kMaxSongMeasureSlots / 20;
        song.appendMeasures(most);
        CHECK(fault(song) == "");
        CHECK(hasRoomForMeasures(song, 0));
        CHECK_FALSE(hasRoomForMeasures(song, 1));
        CHECK_THROWS_AS((void)insertMeasures(song, 0, 1), std::length_error);
        CHECK_FALSE(hasRoomForTrack(song, 1));
        const MeasureClip clip = copyMeasures(song, 0, 1, 0, 1);
        CHECK_THROWS_AS((void)makePaste(song, clip, 0, 0, PasteMode::Insert), std::length_error);
        CHECK(makePaste(song, clip, 0, 0, PasteMode::Replace) != nullptr);
        CHECK(previewDuplicateLastMeasure(song, 1, kMaxFileMeasures).status ==
              MeasureBatchStatus::ExceedsMeasureLimit);
    }
}
