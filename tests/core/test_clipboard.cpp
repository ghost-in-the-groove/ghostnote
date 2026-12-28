// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::copyMeasures;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::FretPosition;
using ghostnote::core::InstrumentKind;
using ghostnote::core::KeySignature;
using ghostnote::core::makePaste;
using ghostnote::core::Measure;
using ghostnote::core::MeasureClip;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::PasteMode;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;

namespace {

Track preset(const char* id) {
    return Track::fromPreset(*findInstrumentPreset(id));
}

Measure wholeNote(Note note) {
    Measure measure;
    measure.voices[0].beats.push_back(
        Beat{.duration = Duration(NoteValue::Whole), .notes = {std::move(note)}});
    return measure;
}

// Track 0: a guitar with E2 open, then G2 on the low string; track 1: a drop D
// guitar; track 2: a flute with C5 in its second measure; track 3: drums with
// a bass drum. Four measures, the second in G major.
Song band() {
    Song song;
    song.addTrack(preset("electric-guitar"));
    const Track guitar = preset("electric-guitar");
    song.addTrack(Track("Drop D", guitar.instrument(),
                        {Staff(Clef::Treble8vb, Tuning::preset("guitar-drop-d"))}));
    song.addTrack(preset("flute"));
    song.addTrack(preset("drum-kit"));
    song.appendMeasures(4);
    song.track(0).staff(0).measure(0) = wholeNote(song.track(0).staff(0).frettedNote(6, 0));
    song.track(0).staff(0).measure(1) = wholeNote(song.track(0).staff(0).frettedNote(6, 3));
    song.track(2).staff(0).measure(1) = wholeNote(Note{.pitch = Pitch::parse("C5").value()});
    song.track(3).staff(0).measure(0) = wholeNote(Note{.pitch = Pitch::fromMidi(36)});
    song.measureHeader(1).keySignature = KeySignature::parse("G major").value();
    return song;
}

std::optional<FretPosition> positionIn(const Song& song, std::size_t track, std::size_t measure) {
    return song.track(track).staff(0).measure(measure).voices[0].beats.at(0).notes.at(0).position;
}

FretPosition at(int string, int fret) {
    return {.string = static_cast<std::int8_t>(string), .fret = static_cast<std::int8_t>(fret)};
}

} // namespace

TEST_CASE("Copied measures keep their content, headers and tunings", "[core][clipboard]") {
    const Song song = band();
    const MeasureClip clip = copyMeasures(song, 0, 2, 0, 1);
    REQUIRE(clip.measureCount() == 2);
    REQUIRE(clip.tracks.size() == 1);
    CHECK(clip.headers[1].keySignature == KeySignature::parse("G major").value());
    CHECK(clip.tracks[0].kind == InstrumentKind::Fretted);
    REQUIRE(clip.tracks[0].staves.size() == 1);
    CHECK(clip.tracks[0].staves[0].tuning == Tuning::standardGuitar());
    // Shared with the song, not copied (ADR-0160).
    REQUIRE(clip.tracks[0].staves[0].measures.size() == 2);
    CHECK(clip.tracks[0].staves[0].measures[0].shares(song.track(0).staff(0).sharedMeasure(0)));
    CHECK(clip.tracks[0].staves[0].measures[1].shares(song.track(0).staff(0).sharedMeasure(1)));

    CHECK(copyMeasures(song, 1, 3).tracks.size() == 4); // every track
    CHECK(copyMeasures(song, 1, 3, 2).tracks.size() == 2);

    SECTION("only what the song has") {
        CHECK_THROWS_AS(copyMeasures(song, 3, 2), std::out_of_range);
        CHECK_THROWS_AS(copyMeasures(song, 0, 0), std::out_of_range);
        CHECK_THROWS_AS(copyMeasures(song, 0, 1, 4), std::out_of_range);
        CHECK_THROWS_AS(copyMeasures(song, 0, 1, 1, 4), std::out_of_range);
    }
}

TEST_CASE("Pasting over measures is one undo step", "[core][clipboard]") {
    const Song song = band();
    Document doc{Song(song)};
    doc.execute(makePaste(doc.song(), copyMeasures(song, 0, 2, 0, 1), 2));

    CHECK(doc.song().track(0).staff(0).measure(2) == song.track(0).staff(0).measure(0));
    CHECK(doc.song().track(0).staff(0).measure(3) == song.track(0).staff(0).measure(1));
    CHECK(doc.song().measureHeader(3) == song.measureHeader(3)); // the headers stay
    CHECK(doc.song().track(2).staff(0).measure(3) == song.track(2).staff(0).measure(3));
    CHECK(doc.undoName() == "Paste");
    CHECK(doc.undoCount() == 1);

    doc.undo();
    CHECK(doc.song() == song);
}

TEST_CASE("Pasting past the end appends measures", "[core][clipboard]") {
    const Song song = band();
    Document doc{Song(song)};
    doc.execute(makePaste(doc.song(), copyMeasures(song, 0, 2, 0, 1), 3));

    REQUIRE(doc.song().measureCount() == 5);
    CHECK(doc.song().track(0).staff(0).measure(3) == song.track(0).staff(0).measure(0));
    CHECK(doc.song().track(0).staff(0).measure(4) == song.track(0).staff(0).measure(1));
    CHECK(doc.song().track(2).staff(0).measure(4).isEmpty());

    doc.undo();
    CHECK(doc.song() == song);
}

TEST_CASE("Pasting into new measures brings their headers", "[core][clipboard]") {
    const Song song = band();
    Document doc{Song(song)};
    doc.execute(makePaste(doc.song(), copyMeasures(song, 0, 2, 0, 1), 1, 0, PasteMode::Insert));

    REQUIRE(doc.song().measureCount() == 6);
    CHECK(doc.song().track(0).staff(0).measure(1) == song.track(0).staff(0).measure(0));
    CHECK(doc.song().track(0).staff(0).measure(2) == song.track(0).staff(0).measure(1));
    CHECK(doc.song().track(0).staff(0).measure(3) == song.track(0).staff(0).measure(1));
    CHECK(doc.song().measureHeader(1) == song.measureHeader(0));
    CHECK(doc.song().measureHeader(2) == song.measureHeader(1));
    CHECK(doc.song().track(2).staff(0).measure(1).isEmpty()); // other tracks: rests to fill
    CHECK(doc.song().track(2).staff(0).measure(3) == song.track(2).staff(0).measure(1));

    doc.undo();
    CHECK(doc.song() == song);
}

TEST_CASE("Pasting new measures inside an ending keeps it one", "[core][clipboard]") {
    // |: 1 | 2 (1.) | 3 (1.) :| 4 (2.)
    Song song = band();
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).alternateEndings = 1;
    song.measureHeader(2).alternateEndings = 1;
    song.measureHeader(2).repeatTimes = 2;
    song.measureHeader(3).alternateEndings = 2;
    const MeasureClip plain = copyMeasures(band(), 0, 1, 0, 1);
    Document doc{Song(song)};
    doc.execute(makePaste(doc.song(), plain, 2, 0, PasteMode::Insert));
    CHECK(doc.song().playOrder() == std::vector<std::size_t>{0, 1, 2, 3, 0, 4});
    doc.undo();
    CHECK(doc.song() == song);

    // Measures copied with repeats of their own keep those.
    const MeasureClip repeated = copyMeasures(song, 0, 3, 0, 1);
    doc.execute(makePaste(doc.song(), repeated, 2, 0, PasteMode::Insert));
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(doc.song().measureHeader(2 + i) == song.measureHeader(i));
    }
}

TEST_CASE("Pasted frets follow the target staff", "[core][clipboard]") {
    const Song song = band();
    const MeasureClip clip = copyMeasures(song, 0, 2, 0, 1);

    SECTION("another tuning places the notes again") {
        // Drop D: E2 is fret 2 on the low string, G2 fret 5.
        Document doc{Song(song)};
        doc.execute(makePaste(doc.song(), clip, 0, 1));
        CHECK(positionIn(doc.song(), 1, 0) == at(6, 2));
        CHECK(positionIn(doc.song(), 1, 1) == at(6, 5));
    }
    SECTION("no tuning, no positions") {
        Document doc{Song(song)};
        doc.execute(makePaste(doc.song(), clip, 0, 2));
        CHECK(positionIn(doc.song(), 2, 0) == std::nullopt);
        CHECK(doc.song().track(2).staff(0).measure(0).voices[0].beats[0].notes[0].pitch ==
              Pitch::parse("E2").value());
    }
    SECTION("a note no string of the target can play") {
        Song small;
        small.addTrack(preset("electric-guitar"));
        small.addTrack(preset("ukulele"));
        small.appendMeasures(1);
        small.track(0).staff(0).measure(0) = wholeNote(small.track(0).staff(0).frettedNote(6, 0));
        CHECK_THROWS_AS(makePaste(small, copyMeasures(small, 0, 1, 0, 1), 0, 1),
                        std::invalid_argument);
    }
}

TEST_CASE("Pasting music of no strings finds some for it", "[core][clipboard]") {
    // Piano: C4 E4 G4 C5 as a chord, its C5 held over the barline; then C2.
    Song song;
    song.addTrack(preset("piano"));
    song.addTrack(preset("electric-guitar"));
    song.appendMeasures(3);
    const auto played = [](const char* pitch) {
        return Note{.pitch = *Pitch::parse(pitch)};
    };
    Measure chord = wholeNote(played("C4"));
    for (const char* pitch : {"E4", "G4", "C5"}) {
        chord.voices[0].beats[0].notes.push_back(played(pitch));
    }
    Measure held = wholeNote(played("E5"));
    held.voices[0].beats[0].notes.push_back(played("C5"));
    held.voices[0].beats[0].notes[1].effects.tiedFromPrevious = true;
    song.track(0).staff(0).measure(0) = chord;
    song.track(0).staff(0).measure(1) = held;
    song.track(0).staff(0).measure(2) = wholeNote(played("C2"));

    Document doc{Song(song)};
    doc.execute(makePaste(doc.song(), copyMeasures(song, 0, 2, 0, 1), 0, 1));
    const auto places = [&](std::size_t measure) {
        std::vector<std::optional<FretPosition>> found;
        for (const Note& note :
             doc.song().track(1).staff(0).measure(measure).voices[0].beats[0].notes) {
            found.push_back(note.position);
        }
        return found;
    };
    CHECK(places(0) ==
          std::vector<std::optional<FretPosition>>{at(4, 10), at(3, 9), at(2, 8), at(1, 8)});
    // The C5 goes on where it is held, so the E5 goes under it.
    CHECK(places(1) == std::vector<std::optional<FretPosition>>{at(2, 17), at(1, 8)});
    CHECK(doc.song()
              .track(1)
              .staff(0)
              .measure(1)
              .voices[0]
              .beats[0]
              .notes[1]
              .effects.tiedFromPrevious);

    CHECK_THROWS_AS(makePaste(song, copyMeasures(song, 2, 1, 0, 1), 0, 1),
                    ghostnote::core::UnplayableNote);
}

TEST_CASE("Pasting goes only where it fits", "[core][clipboard]") {
    const Song song = band();

    SECTION("drums stay drums, pitches stay pitches") {
        CHECK_THROWS_AS(makePaste(song, copyMeasures(song, 0, 1, 3, 1), 0, 0),
                        std::invalid_argument);
        CHECK_THROWS_AS(makePaste(song, copyMeasures(song, 0, 1, 0, 1), 0, 3),
                        std::invalid_argument);
    }
    SECTION("every copied track needs a track to go to") {
        CHECK_THROWS_AS(makePaste(song, copyMeasures(song, 0, 1), 0, 1), std::out_of_range);
    }
    SECTION("at a measure the song has, or its end") {
        CHECK_THROWS_AS(makePaste(song, copyMeasures(song, 0, 1, 0, 1), 5), std::out_of_range);
        CHECK_THROWS_AS(makePaste(song, MeasureClip{}, 0), std::out_of_range);
    }
    SECTION("a staff the target lacks is left behind") {
        Song keys;
        keys.addTrack(preset("piano"));
        keys.addTrack(preset("flute"));
        keys.appendMeasures(1);
        keys.track(0).staff(0).measure(0) = wholeNote(Note{.pitch = Pitch::parse("E5").value()});
        keys.track(0).staff(1).measure(0) = wholeNote(Note{.pitch = Pitch::parse("C3").value()});
        Document doc{Song(keys)};
        doc.execute(makePaste(doc.song(), copyMeasures(keys, 0, 1, 0, 1), 0, 1));
        CHECK(doc.song().track(1).staff(0).measure(0) == keys.track(0).staff(0).measure(0));
    }
}

TEST_CASE("Pasting into another song shares the measures whose frets stay", "[core][clipboard]") {
    const Song song = band();
    const MeasureClip clip = copyMeasures(song, 0, 2); // every track
    Document doc{band()};                              // another song
    doc.execute(makePaste(doc.song(), clip, 2));

    const auto shared = [&](std::size_t track, std::size_t measure) {
        return doc.song()
            .track(track)
            .staff(0)
            .sharedMeasure(2 + measure)
            .shares(song.track(track).staff(0).sharedMeasure(measure));
    };
    // The same tuning, no tuning without frets, and drums: shared.
    CHECK(shared(0, 0));
    CHECK(shared(0, 1));
    CHECK(shared(1, 0));
    CHECK(shared(2, 1));
    CHECK(shared(3, 0));

    SECTION("frets placed again or taken off make measures of their own") {
        Document placed{band()};
        placed.execute(makePaste(placed.song(), copyMeasures(song, 0, 1, 0, 1), 0, 1));
        CHECK_FALSE(placed.song().track(1).staff(0).sharedMeasure(0).shares(
            song.track(0).staff(0).sharedMeasure(0)));
        CHECK(positionIn(placed.song(), 1, 0) == at(6, 2));
        placed.execute(makePaste(placed.song(), copyMeasures(song, 0, 1, 0, 1), 0, 2));
        CHECK(positionIn(placed.song(), 2, 0) == std::nullopt);
        CHECK(positionIn(song, 0, 0) == at(6, 0)); // the copy kept its frets
    }
}

TEST_CASE("Pasting onto fewer strings keeps a tie on the string of its attack",
          "[core][clipboard]") {
    Song song;
    song.addTrack(preset("electric-guitar"));
    song.addTrack(preset("electric-bass"));
    song.appendMeasures(1);
    Staff& guitar = song.track(0).staff(0);
    const Note low = guitar.frettedNote(6, 0);
    Note tied = low;
    tied.effects.tiedFromPrevious = true;
    guitar.measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Half), .notes = {guitar.frettedNote(4, 0), low}},
        Beat{.duration = Duration(NoteValue::Half), .notes = {tied}},
    };

    Document doc{song};
    doc.execute(makePaste(doc.song(), copyMeasures(song, 0, 1, 0, 1), 0, 1));

    const auto& beats = doc.song().track(1).staff(0).measure(0).voices[0].beats;
    const auto attack = std::ranges::find(beats.at(0).notes, low.pitch, &Note::pitch);
    REQUIRE(attack != beats.at(0).notes.end());
    CHECK(attack->position == at(3, 7));
    CHECK(beats.at(1).notes.at(0).position == at(3, 7));
    CHECK(beats.at(1).notes.at(0).effects.tiedFromPrevious);
    using ghostnote::core::Issue;
    using ghostnote::core::IssueKind;
    const auto issues = ghostnote::core::validate(doc.song());
    CHECK(std::ranges::find(issues, IssueKind::TieWithoutPrevious, &Issue::kind) == issues.end());
}

TEST_CASE("Paste: a clef change takes the octave of the staff it lands on", "[core][clipboard]") {
    Song song;
    song.addTrack(preset("piano"));
    song.addTrack(preset("electric-guitar"));
    song.addTrack(preset("flute"));
    song.appendMeasures(2);
    song.track(0).staff(0).measure(1).clef = Clef::Bass;
    Document doc(song);

    doc.execute(makePaste(doc.song(), copyMeasures(song, 1, 1, 0, 1), 1, 1));
    CHECK(doc.song().track(1).staff(0).measure(1).clef == Clef::Bass8vb);
    // And back: a staff without an octave writes the plain clef.
    doc.execute(makePaste(doc.song(), copyMeasures(doc.song(), 1, 1, 1, 1), 1, 2));
    CHECK(doc.song().track(2).staff(0).measure(1).clef == Clef::Bass);
}
