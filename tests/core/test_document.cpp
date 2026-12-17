// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/measure.hpp>

#include "../common/portable_random.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::BendCurve;
using ghostnote::core::BendPoint;
using ghostnote::core::CommandGroup;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Fraction;
using ghostnote::core::Grace;
using ghostnote::core::InsertMeasures;
using ghostnote::core::InsertTrack;
using ghostnote::core::KeyMode;
using ghostnote::core::KeySignature;
using ghostnote::core::Measure;
using ghostnote::core::MeasureHeader;
using ghostnote::core::NoteValue;
using ghostnote::core::RemoveMeasures;
using ghostnote::core::RemoveTrack;
using ghostnote::core::ReplaceMeasure;
using ghostnote::core::ReplaceSong;
using ghostnote::core::SetMeasureHeader;
using ghostnote::core::SetSongInfo;
using ghostnote::core::SetStartTempo;
using ghostnote::core::SetTrackMix;
using ghostnote::core::SetTrackName;
using ghostnote::core::SetTrackProgram;
using ghostnote::core::Song;
using ghostnote::core::SongInfo;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;

namespace {

Track guitar() {
    return Track::fromPreset(*findInstrumentPreset("electric-guitar"));
}

// A measure with one whole note on the given fret of the low E string.
Measure wholeNote(const Song& song, std::size_t track, int fret) {
    Measure measure;
    measure.voices[0].beats.push_back(
        Beat{.duration = Duration(NoteValue::Whole),
             .notes = {song.track(track).staff(0).frettedNote(6, fret)}});
    return measure;
}

// Two guitar tracks, four measures, a different note in every measure.
Song smallSong() {
    Song song;
    song.addTrack(guitar());
    song.addTrack(guitar());
    song.appendMeasures(4);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            song.track(t).staff(0).measure(m) = wholeNote(song, t, static_cast<int>(m + (t * 5)));
        }
    }
    song.measureHeader(2).timeSignature = TimeSignature(3, 4);
    return song;
}

} // namespace

TEST_CASE("A document applies commands and undoes and redoes them", "[core][document]") {
    Document doc;
    CHECK_FALSE(doc.canUndo());
    CHECK_FALSE(doc.canRedo());

    doc.execute(std::make_unique<InsertTrack>(0, guitar()));
    doc.execute(std::make_unique<InsertMeasures>(0, 4));
    CHECK(doc.song().trackCount() == 1);
    CHECK(doc.song().measureCount() == 4);
    CHECK(doc.undoCount() == 2);
    CHECK(doc.undoName() == "Insert measures");

    doc.undo();
    CHECK(doc.song().measureCount() == 0);
    CHECK(doc.redoName() == "Insert measures");
    CHECK(doc.undoName() == "Add track");

    doc.redo();
    CHECK(doc.song().measureCount() == 4);
    CHECK(doc.redoCount() == 0);
    CHECK(doc.redoName().empty());

    doc.undo();
    doc.undo();
    CHECK(doc.song() == Song{});
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.redoCount() == 2);
}

TEST_CASE("A new command discards what could be redone", "[core][document]") {
    Document doc(smallSong());
    doc.execute(std::make_unique<RemoveMeasures>(0, 1));
    doc.undo();
    REQUIRE(doc.canRedo());
    doc.execute(std::make_unique<InsertMeasures>(4, 2));
    CHECK_FALSE(doc.canRedo());
    CHECK(doc.song().measureCount() == 6);
}

TEST_CASE("Undo restores removed content exactly", "[core][document]") {
    const Song original = smallSong();
    Document doc(original);

    doc.execute(std::make_unique<RemoveMeasures>(1, 2)); // includes the 3/4 measure
    CHECK(doc.song().measureCount() == 2);
    doc.execute(std::make_unique<RemoveTrack>(0));
    CHECK(doc.song().trackCount() == 1);
    CHECK(doc.undoName() == "Remove track");

    doc.undo();
    doc.undo();
    CHECK(doc.song() == original);
    doc.redo();
    doc.redo();
    CHECK(doc.song().trackCount() == 1);
    CHECK(doc.song().track(0).staff(0).measure(1) == original.track(1).staff(0).measure(3));
}

TEST_CASE("Replacing the whole song is one step, the song before held for undo",
          "[core][document]") {
    Document doc(smallSong());
    const Song original = doc.song();
    Song other;
    other.addTrack(guitar());
    other.appendMeasures(2);
    const Song read = other;
    doc.execute(std::make_unique<ReplaceSong>(std::move(other), "Reading options"));
    CHECK(doc.song() == read);
    CHECK(doc.undoName() == "Reading options");
    // The history holds the song it replaced, measured as the bytes it takes.
    CHECK(doc.historyBytes() >= ghostnote::core::approximateBytes(original.track(0)));

    doc.undo();
    CHECK(doc.song() == original);
    doc.redo();
    CHECK(doc.song() == read);
}

TEST_CASE("Undo gives back the very measures a copy of the song shares", "[core][document]") {
    Document doc(smallSong());
    const Song snapshot = doc.song(); // shares every measure, as the app's copy does
    const auto shared = [&doc, &snapshot](std::size_t t, std::size_t m) {
        return doc.song().track(t).staff(0).sharedMeasure(m).shares(
            snapshot.track(t).staff(0).sharedMeasure(m));
    };

    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 1, wholeNote(snapshot, 0, 9)));
    CHECK_FALSE(shared(0, 1));
    CHECK(shared(0, 0));
    doc.undo();
    CHECK(shared(0, 1));

    doc.execute(std::make_unique<RemoveMeasures>(1, 2));
    doc.undo();
    for (std::size_t t = 0; t < snapshot.trackCount(); ++t) {
        for (std::size_t m = 0; m < snapshot.measureCount(); ++m) {
            CHECK(shared(t, m));
        }
    }
    CHECK(doc.song() == snapshot);
}

TEST_CASE("The history lets its oldest steps go once they hold more than its bytes",
          "[core][document]") {
    // Each removal of an empty measure keeps the same few bytes.
    Document probe(smallSong());
    probe.execute(std::make_unique<InsertMeasures>(0, 30));
    CHECK(probe.historyBytes() == 0); // an insertion holds no measures
    probe.execute(std::make_unique<RemoveMeasures>(0, 1));
    const std::size_t step = probe.historyBytes();
    REQUIRE(step > 0);

    const std::size_t budget = (2 * step) + (step / 2);
    Document doc(smallSong(), Document::kDefaultUndoLimit, budget);
    CHECK(doc.undoBytes() == budget);
    doc.execute(std::make_unique<InsertMeasures>(0, 30));
    const Song before = doc.song();
    for (int i = 0; i < 6; ++i) {
        doc.execute(std::make_unique<RemoveMeasures>(0, 1));
    }
    CHECK(doc.undoCount() == 2); // two steps fit, the third would not
    CHECK(doc.historyBytes() == 2 * step);
    doc.undo();
    doc.undo();
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.song().measureCount() == before.measureCount() - 4);
    CHECK(doc.historyBytes() == 0); // undone removals hold nothing
}

TEST_CASE("The newest step is kept however much it holds", "[core][document]") {
    Document doc(smallSong(), Document::kDefaultUndoLimit, 1);
    const Song before = doc.song();
    doc.execute(std::make_unique<RemoveTrack>(0));
    doc.execute(std::make_unique<RemoveMeasures>(0, 1));
    CHECK(doc.undoCount() == 1);
    CHECK(doc.historyBytes() > 1);
    doc.undo();
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.song().measureCount() == before.measureCount());
}

TEST_CASE("Undo and redo carry a step's bytes along, and an edit drops the redo steps' bytes",
          "[core][document]") {
    Document doc(smallSong());
    const std::size_t track = ghostnote::core::approximateBytes(doc.song().track(0));
    doc.execute(std::make_unique<RemoveTrack>(0)); // holds the track
    CHECK(doc.historyBytes() == track);
    doc.undo(); // the song holds it again
    CHECK(doc.historyBytes() == 0);
    doc.redo();
    CHECK(doc.historyBytes() == track);

    doc.execute(std::make_unique<InsertTrack>(0, guitar()));
    CHECK(doc.historyBytes() == track); // the song holds the new track
    const std::size_t added = ghostnote::core::approximateBytes(doc.song().track(0));
    doc.undo(); // the step keeps it to redo
    CHECK(doc.historyBytes() == track + added);
    doc.execute(std::make_unique<SetStartTempo>(Tempo(90.0)));
    CHECK(doc.historyBytes() == track);
}

TEST_CASE("A measure's approximate bytes grow with what it holds", "[core][document]") {
    const Song song = smallSong();
    const Measure empty;
    const Measure note = wholeNote(song, 0, 5);
    CHECK(ghostnote::core::approximateBytes(empty) == sizeof(Measure));
    CHECK(ghostnote::core::approximateBytes(note) > ghostnote::core::approximateBytes(empty));
    Measure more = note;
    Beat lyric = more.voices[0].beats[0];
    more.voices[0].beats.push_back(lyric);
    CHECK(ghostnote::core::approximateBytes(more) > ghostnote::core::approximateBytes(note));
    CHECK(ghostnote::core::approximateBytes(song.track(0)) >
          song.measureCount() * ghostnote::core::approximateBytes(empty));
}

TEST_CASE("A measure's approximate bytes count the points of its bend and whammy curves",
          "[core][document]") {
    using ghostnote::core::approximateBytes;
    const Song song = smallSong();
    const Measure plain = wholeNote(song, 0, 5);
    const BendCurve curve = BendCurve::bendRelease(200);
    REQUIRE(curve.points().size() > 1);
    const std::size_t points = curve.points().capacity() * sizeof(BendPoint);

    // A curve without points holds nothing beyond the note or beat it is in.
    Measure none = plain;
    none.voices[0].beats[0].notes[0].effects.bend = BendCurve{};
    none.voices[0].beats[0].effects.whammyBar = BendCurve{};
    CHECK(approximateBytes(none) == approximateBytes(plain));

    Measure bent = plain;
    bent.voices[0].beats[0].notes[0].effects.bend = curve;
    CHECK(approximateBytes(bent) == approximateBytes(plain) + points);

    Measure dived = plain;
    dived.voices[0].beats[0].effects.whammyBar = curve;
    CHECK(approximateBytes(dived) == approximateBytes(plain) + points);

    // The bend of a grace note counts as the bend of any other.
    Measure graced = plain;
    graced.voices[0].beats[0].graces.push_back(
        Grace{.duration = Duration(NoteValue::Eighth),
              .notes = {song.track(0).staff(0).frettedNote(6, 3)}});
    Measure gracedBent = graced;
    gracedBent.voices[0].beats[0].graces[0].notes[0].effects.bend = curve;
    CHECK(approximateBytes(gracedBent) == approximateBytes(graced) + points);

    // Each curve counts: two bent notes and a dive hold three.
    Measure all = bent;
    Beat& beat = all.voices[0].beats[0];
    beat.notes.push_back(beat.notes[0]);
    beat.effects.whammyBar = curve;
    Measure allPlain = all;
    Beat& plainBeat = allPlain.voices[0].beats[0];
    plainBeat.notes[0].effects.bend = BendCurve{};
    plainBeat.notes[1].effects.bend = BendCurve{};
    plainBeat.effects.whammyBar = BendCurve{};
    CHECK(approximateBytes(all) == approximateBytes(allPlain) + (3 * points));
}

TEST_CASE("The history counts the curves of the measures a step holds", "[core][document]") {
    Song song = smallSong();
    const std::size_t plain = ghostnote::core::approximateBytes(song.track(0).staff(0).measure(1));
    const BendCurve curve = BendCurve::bendRelease(200);
    song.track(0).staff(0).measure(1).voices[0].beats[0].notes[0].effects.bend = curve;
    const std::size_t bent = ghostnote::core::approximateBytes(song.track(0).staff(0).measure(1));
    REQUIRE(bent == plain + (curve.points().capacity() * sizeof(BendPoint)));

    Document doc(song);
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 1, Measure{})); // holds the bent measure
    CHECK(doc.historyBytes() == bent);
}

TEST_CASE("A track plays another General MIDI program as one undo step", "[core][document]") {
    Song song = smallSong();
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    Document doc(std::move(song));
    const int clean = doc.song().track(1).instrument().midiProgram;
    REQUIRE(clean == 27);

    doc.execute(std::make_unique<SetTrackProgram>(1, 30));
    CHECK(doc.song().track(1).instrument().midiProgram == 30);
    CHECK(doc.song().track(0).instrument().midiProgram == clean);
    CHECK(doc.undoName() == "Change sound");
    // Only what plays changes: the pages stay as they are.
    CHECK(doc.lastChanges() == ghostnote::core::Changes{.notation = false, .sound = true});
    // The rest of the instrument and the notes stay.
    CHECK(doc.song().track(1).instrument().kind == ghostnote::core::InstrumentKind::Fretted);
    CHECK(doc.song().track(1).staff(0).measure(0) == smallSong().track(1).staff(0).measure(0));

    // Out of range, a missing track, and a drum track, which plays the kit
    // whatever its program: refused and not recorded.
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetTrackProgram>(1, 128)), std::invalid_argument);
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetTrackProgram>(1, -1)), std::invalid_argument);
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetTrackProgram>(9, 0)), std::out_of_range);
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetTrackProgram>(2, 1)), std::invalid_argument);
    CHECK(doc.undoCount() == 1);
    CHECK(doc.song().track(1).instrument().midiProgram == 30);

    doc.undo();
    CHECK(doc.song().track(1).instrument().midiProgram == clean);
    doc.redo();
    CHECK(doc.song().track(1).instrument().midiProgram == 30);
}

TEST_CASE("Content, header, info and tempo edits are undoable", "[core][document]") {
    const Song original = smallSong();
    Document doc(original);

    doc.execute(std::make_unique<ReplaceMeasure>(1, 0, 3, Measure{}));
    CHECK(doc.song().track(1).staff(0).measure(3).isEmpty());

    MeasureHeader header = doc.song().measureHeader(0);
    header.keySignature = KeySignature(-3, KeyMode::Major);
    doc.execute(std::make_unique<SetMeasureHeader>(0, header));
    CHECK(doc.song().measureHeader(0).keySignature.fifths() == -3);

    doc.execute(std::make_unique<SetSongInfo>(SongInfo{.title = "Etude"}));
    CHECK(doc.song().info().title == "Etude");

    doc.execute(std::make_unique<SetStartTempo>(Tempo(90)));
    CHECK(doc.song().startTempo().bpm() == 90);
    CHECK(doc.undoName() == "Change tempo");

    doc.execute(std::make_unique<SetTrackMix>(1, TrackMix{.volume = 0.5, .pan = 0.25}));
    CHECK(doc.song().track(1).mix() == TrackMix{.volume = 0.5, .pan = 0.25});
    CHECK(doc.undoName() == "Change mix");
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetTrackMix>(2, TrackMix{})), std::out_of_range);
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetTrackMix>(0, TrackMix{.volume = 2.0})),
                    std::invalid_argument);
    CHECK(doc.undoName() == "Change mix"); // refused commands are not recorded

    const std::string named = doc.song().track(1).name();
    doc.execute(std::make_unique<SetTrackName>(1, "Lead guitar"));
    CHECK(doc.song().track(1).name() == "Lead guitar");
    CHECK(doc.song().track(0).name() == original.track(0).name());
    CHECK(doc.undoName() == "Rename track");
    doc.execute(std::make_unique<SetTrackName>(1, "")); // a track may have no name
    CHECK(doc.song().track(1).name().empty());
    doc.undo();
    doc.undo();
    CHECK(doc.song().track(1).name() == named);
    doc.redo();
    CHECK(doc.song().track(1).name() == "Lead guitar");
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetTrackName>(2, "Nobody")), std::out_of_range);

    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == original);
}

TEST_CASE("Header edits are named for what they change", "[core][document]") {
    Document doc(smallSong());
    const auto edit = [&doc](auto change) {
        MeasureHeader header = doc.song().measureHeader(1);
        change(header);
        doc.execute(std::make_unique<SetMeasureHeader>(1, header));
        return doc.undoName();
    };
    CHECK(edit([](MeasureHeader& h) { h.repeatStart = true; }) == "Change repeats");
    CHECK(edit([](MeasureHeader& h) { h.repeatTimes = 3; }) == "Change repeats");
    CHECK(edit([](MeasureHeader& h) { h.alternateEndings = 0b011; }) == "Change repeats");
    CHECK(edit([](MeasureHeader& h) { h.segno = true; }) == "Change navigation marks");
    CHECK(edit([](MeasureHeader& h) { h.doubleBar = true; }) == "Change barline");
    CHECK(edit([](MeasureHeader& h) { h.keySignature = KeySignature(2, KeyMode::Major); }) ==
          "Change key signature");
    // Repeats and something else at once: a general name.
    CHECK(edit([](MeasureHeader& h) {
              h.repeatTimes = 0;
              h.coda = true;
          }) == "Change measure header");
}

TEST_CASE("The triplet feel changes from a measure until the next change",
          "[core][document][feel]") {
    // ADR-0104, as the signatures change.
    using ghostnote::core::TripletFeel;
    Song song = smallSong();
    song.measureHeader(2).tripletFeel = TripletFeel::Sixteenth;
    Document doc(song);
    doc.execute(ghostnote::core::changeTripletFeel(doc.song(), 0, TripletFeel::Eighth));
    const auto feels = [&doc] {
        std::vector<TripletFeel> all;
        for (std::size_t m = 0; m < doc.song().measureCount(); ++m) {
            all.push_back(doc.song().measureHeader(m).tripletFeel);
        }
        return all;
    };
    CHECK(feels() == std::vector{TripletFeel::Eighth, TripletFeel::Eighth, TripletFeel::Sixteenth,
                                 TripletFeel::None});
    CHECK(doc.undoCount() == 1);
    CHECK(doc.undoName() == "Change triplet feel");
    CHECK(ghostnote::core::changeTripletFeel(doc.song(), 1, TripletFeel::Eighth) == nullptr);
    CHECK_THROWS_AS(ghostnote::core::changeTripletFeel(doc.song(), 4, TripletFeel::None),
                    std::out_of_range);
    doc.undo();
    CHECK(doc.song() == song);
}

TEST_CASE("A group is one undo step", "[core][document]") {
    const Song original = smallSong();
    Document doc(original);

    std::vector<std::unique_ptr<ghostnote::core::Command>> steps;
    steps.push_back(std::make_unique<InsertMeasures>(4, 1));
    steps.push_back(std::make_unique<ReplaceMeasure>(0, 0, 4, wholeNote(original, 0, 7)));
    doc.execute(std::make_unique<CommandGroup>("Add a measure with a note", std::move(steps)));

    CHECK(doc.undoCount() == 1);
    CHECK(doc.undoName() == "Add a measure with a note");
    CHECK_FALSE(doc.song().track(0).staff(0).measure(4).isEmpty());
    doc.undo();
    CHECK(doc.song() == original);
}

TEST_CASE("Taking steps hands over only the applied commands, ready to run in order",
          "[core][document]") {
    const Song original = smallSong();
    Document scratch(original);
    scratch.execute(std::make_unique<InsertMeasures>(4, 1));
    scratch.execute(std::make_unique<ReplaceMeasure>(0, 0, 4, wholeNote(original, 0, 7)));
    scratch.execute(std::make_unique<RemoveTrack>(0));
    const Song edited = scratch.song();
    scratch.execute(std::make_unique<InsertTrack>(0, guitar()));
    scratch.undo();
    scratch.markSaved();
    const auto saved = scratch.revision();
    REQUIRE(scratch.canRedo());
    REQUIRE(scratch.historyBytes() > 0);

    auto steps = scratch.takeSteps();
    REQUIRE(steps.size() == 3);
    CHECK(scratch.song() == original);
    CHECK(scratch.historyBytes() == 0);
    CHECK_FALSE(scratch.canUndo());
    CHECK_FALSE(scratch.canRedo());
    CHECK(scratch.revision() == 0);
    CHECK(scratch.isModified());
    CHECK(scratch.takeSteps().empty());
    scratch.execute(std::make_unique<InsertMeasures>(0, 1));
    CHECK(scratch.revision() > saved);

    Document live(original);
    live.execute(std::make_unique<CommandGroup>("New ending", std::move(steps)));
    CHECK(live.song() == edited);
    CHECK(live.undoCount() == 1);
    CHECK(live.lastChanges().measures == ghostnote::core::IndexMove::inserted(4, 1));
    CHECK(live.lastChanges().tracks == ghostnote::core::IndexMove::removed(0, 1));
    live.undo();
    CHECK(live.song() == original);
    live.redo();
    CHECK(live.song() == edited);
}

TEST_CASE("Taking steps refuses a partial history", "[core][document]") {
    Document doc(smallSong(), 1);
    doc.execute(std::make_unique<InsertMeasures>(0, 1));
    doc.execute(std::make_unique<RemoveTrack>(1));
    const Song edited = doc.song();
    const auto bytes = doc.historyBytes();
    CHECK_THROWS_AS((void)doc.takeSteps(), std::logic_error);
    CHECK(doc.song() == edited);
    CHECK(doc.historyBytes() == bytes);
    CHECK(doc.undoCount() == 1);
}

TEST_CASE("Joining keeps the current revision, redo branch and bytes but skips a save between",
          "[core][document]") {
    Document doc(smallSong());
    doc.execute(std::make_unique<InsertMeasures>(0, 1));
    const auto start = doc.revision();
    const Song before = doc.song();
    doc.execute(std::make_unique<RemoveTrack>(0));
    const auto first = doc.revision();
    doc.markSaved();
    doc.execute(std::make_unique<RemoveMeasures>(0, 1));
    const auto second = doc.revision();
    const Song after = doc.song();
    const auto removedBytes = doc.historyBytes();
    doc.execute(std::make_unique<InsertTrack>(0, guitar()));
    const auto third = doc.revision();
    doc.undo();
    const auto bytes = doc.historyBytes();
    const auto last = doc.lastChanges();
    REQUIRE(doc.joinNewest(first, "Shorten"));
    CHECK(doc.song() == after);
    CHECK(doc.lastChanges() == last);
    CHECK(doc.revision() == second);
    CHECK(doc.historyBytes() == bytes);
    CHECK(doc.isModified());
    CHECK(doc.undoCount() == 2);
    CHECK(doc.undoName() == "Shorten");
    doc.undo();
    CHECK(doc.song() == before);
    CHECK(doc.revision() == start);
    CHECK(doc.isModified());
    CHECK(doc.historyBytes() == bytes - removedBytes);
    CHECK(doc.lastChanges().tracks == ghostnote::core::IndexMove::inserted(0, 1));
    CHECK(doc.lastChanges().measures == ghostnote::core::IndexMove::inserted(0, 1));
    doc.redo();
    CHECK(doc.song() == after);
    CHECK(doc.historyBytes() == bytes);
    CHECK(doc.revision() == second);
    doc.redo();
    REQUIRE(doc.revision() == third);
    doc.markSaved();
    REQUIRE(doc.joinNewest(second, "Arrange"));
    CHECK_FALSE(doc.isModified());
    doc.undo();
    CHECK(doc.song() == before);
    CHECK(doc.redoName() == "Arrange");
    doc.redo();
    CHECK_FALSE(doc.isModified());
}

TEST_CASE("Joining cannot absorb an intervening edit or a step lost to the budget",
          "[core][document]") {
    Document doc(smallSong(), 2);
    CHECK_FALSE(doc.joinNewest(0, "Empty"));
    doc.execute(std::make_unique<InsertMeasures>(0, 2));
    const auto first = doc.revision();
    CHECK_FALSE(doc.joinNewest(0, "One"));
    doc.execute(std::make_unique<RemoveTrack>(0));
    const Song player = doc.song();
    doc.execute(std::make_unique<InsertMeasures>(0, 1));
    CHECK_FALSE(doc.joinNewest(first, "Interrupted"));
    CHECK(doc.undoCount() == 2);
    doc.undo();
    CHECK(doc.song() == player);
    CHECK_FALSE(doc.joinNewest(first, "Pruned"));
}

TEST_CASE("A failed reversal midway keeps the song and its history together", "[core][document]") {
    class RefuseOnce final : public ghostnote::core::Command {
    public:
        void apply(Song&) override {}
        void revert(Song&) override {
            if (std::exchange(refuse_, false)) {
                throw std::runtime_error("Cannot undo");
            }
        }
        std::string_view name() const noexcept override { return "Test"; }

    private:
        bool refuse_ = true;
    };

    const Song original = smallSong();
    Document doc(original);
    doc.execute(std::make_unique<RefuseOnce>());
    const auto first = doc.revision();
    doc.execute(std::make_unique<RemoveTrack>(0));
    const Song after = doc.song();
    doc.markSaved();
    const auto bytes = doc.historyBytes();
    SECTION("While handing over steps") {
        CHECK_THROWS_AS((void)doc.takeSteps(), std::runtime_error);
        CHECK(doc.undoCount() == 2);
    }
    SECTION("While undoing a join") {
        REQUIRE(doc.joinNewest(first, "Remove track"));
        CHECK_THROWS_AS(doc.undo(), std::runtime_error);
        CHECK(doc.undoCount() == 1);
    }
    CHECK(doc.song() == after);
    CHECK_FALSE(doc.isModified());
    CHECK_FALSE(doc.canRedo());
    CHECK(doc.historyBytes() == bytes);
    CHECK_FALSE(doc.takeSteps().empty());
    CHECK(doc.song() == original);
}

TEST_CASE("A failing command changes nothing and is not recorded", "[core][document]") {
    const Song original = smallSong();
    Document doc(original);

    CHECK_THROWS_AS(doc.execute(std::make_unique<InsertMeasures>(9, 1)), std::out_of_range);
    CHECK_THROWS_AS(doc.execute(std::make_unique<RemoveTrack>(2)), std::out_of_range);
    CHECK_THROWS_AS(doc.execute(std::make_unique<ReplaceMeasure>(0, 1, 0, Measure{})),
                    std::out_of_range); // a guitar has one staff
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetMeasureHeader>(4, MeasureHeader{})),
                    std::out_of_range);

    // The second step fails after the first one was applied: the group rolls back.
    std::vector<std::unique_ptr<ghostnote::core::Command>> steps;
    steps.push_back(std::make_unique<InsertMeasures>(0, 2));
    steps.push_back(std::make_unique<RemoveMeasures>(5, 4));
    CHECK_THROWS_AS(doc.execute(std::make_unique<CommandGroup>("Broken", std::move(steps))),
                    std::out_of_range);

    CHECK(doc.song() == original);
    CHECK_FALSE(doc.canUndo());
}

TEST_CASE("The history keeps a bounded number of steps", "[core][document]") {
    Document doc(Song{}, 3);
    for (int i = 0; i < 5; ++i) {
        doc.execute(std::make_unique<InsertMeasures>(0, 1));
    }
    CHECK(doc.undoCount() == 3);
    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song().measureCount() == 2); // the two oldest steps cannot be undone
}

TEST_CASE("The modified flag follows the save point", "[core][document]") {
    Document doc(smallSong(), 2);
    CHECK_FALSE(doc.isModified());

    doc.execute(std::make_unique<InsertMeasures>(0, 1));
    CHECK(doc.isModified());
    doc.markSaved();
    CHECK_FALSE(doc.isModified());

    doc.undo();
    CHECK(doc.isModified());
    doc.redo();
    CHECK_FALSE(doc.isModified()); // back at the saved state

    doc.undo();
    doc.execute(std::make_unique<InsertMeasures>(0, 2)); // the saved state is gone
    doc.undo();
    CHECK(doc.isModified());

    doc.redo();
    doc.markSaved();                                     // history: B, saved after B
    doc.execute(std::make_unique<InsertMeasures>(0, 1)); // B C
    doc.execute(std::make_unique<InsertMeasures>(0, 1)); // C D: B dropped
    CHECK(doc.undoCount() == 2);
    doc.undo();
    doc.undo();
    CHECK_FALSE(doc.isModified()); // the saved state is still the oldest one
    doc.redo();
    doc.redo();
    doc.execute(std::make_unique<InsertMeasures>(0, 1)); // D E: now it is out of reach
    doc.undo();
    doc.undo();
    CHECK(doc.isModified());
}

TEST_CASE("A document whose song no file holds is modified until it is saved", "[core][document]") {
    // A song recovered after a crash: its file, if any, holds an older state.
    Document doc(smallSong());
    doc.markUnsaved();
    CHECK(doc.isModified());
    doc.execute(std::make_unique<InsertMeasures>(0, 1));
    doc.undo();
    CHECK(doc.isModified()); // undo cannot return to a state no file holds
    doc.markSaved();
    CHECK_FALSE(doc.isModified());
}

TEST_CASE("A save that ends after more edits marks only the state it wrote", "[core][document]") {
    // The song is written on a worker while editing goes on.
    Document doc(smallSong());
    doc.execute(std::make_unique<InsertMeasures>(0, 1));
    const auto written = doc.revision(); // the save starts with this state
    doc.execute(std::make_unique<InsertMeasures>(0, 1));
    doc.markSaved(written);
    CHECK(doc.isModified()); // the edit made meanwhile is not saved
    doc.undo();
    CHECK_FALSE(doc.isModified()); // back at the state written
    // Another edit as deep in the history is another state.
    doc.execute(std::make_unique<InsertMeasures>(0, 2));
    CHECK(doc.undoCount() == 2);
    CHECK(doc.isModified());
    doc.undo();
    CHECK_FALSE(doc.isModified());
    // Each state has its own revision, through undo and redo.
    const auto before = doc.revision();
    doc.redo();
    CHECK(doc.revision() != before);
    doc.undo();
    CHECK(doc.revision() == before);
}

TEST_CASE("Undoing any sequence of edits restores the original song", "[core][document]") {
    const Song original = smallSong();
    Document doc(original, 10'000);
    std::mt19937 rng(20261123); // fixed seed: reproducible
    const auto pick = [&rng](std::size_t bound) {
        return ghostnote::test::pick(rng, bound + 1);
    };

    for (int step = 0; step < 300; ++step) {
        const Song& song = doc.song();
        switch (pick(5)) {
        case 0:
            doc.execute(std::make_unique<InsertMeasures>(pick(song.measureCount()), 1 + pick(2)));
            break;
        case 1:
            if (song.measureCount() > 1) {
                const std::size_t at = pick(song.measureCount() - 1);
                doc.execute(std::make_unique<RemoveMeasures>(at, 1));
            }
            break;
        case 2:
            if (song.trackCount() < 4) {
                doc.execute(std::make_unique<InsertTrack>(pick(song.trackCount()), guitar()));
            }
            break;
        case 3:
            if (song.trackCount() > 1) {
                doc.execute(std::make_unique<RemoveTrack>(pick(song.trackCount() - 1)));
            }
            break;
        case 4:
            if (song.measureCount() > 0) {
                const std::size_t t = pick(song.trackCount() - 1);
                const std::size_t m = pick(song.measureCount() - 1);
                doc.execute(std::make_unique<ReplaceMeasure>(
                    t, 0, m, wholeNote(song, t, static_cast<int>(pick(12)))));
            }
            break;
        default: {
            if (song.measureCount() > 0) {
                const std::size_t m = pick(song.measureCount() - 1);
                MeasureHeader header = song.measureHeader(m);
                header.timeSignature = TimeSignature(static_cast<int>(2 + pick(5)), 4);
                doc.execute(std::make_unique<SetMeasureHeader>(m, header));
            }
            break;
        }
        }
    }
    const Song edited = doc.song();
    REQUIRE(doc.canUndo());

    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == original);
    while (doc.canRedo()) {
        doc.redo();
    }
    CHECK(doc.song() == edited);
}

TEST_CASE("A time signature change runs until the next change", "[core][document]") {
    // Measures 0-1 are in 4/4, 2-3 in 3/4 (smallSong()).
    const Song original = smallSong();
    Document doc(original);

    doc.execute(ghostnote::core::changeTimeSignature(doc.song(), 0, TimeSignature(6, 8)));
    CHECK(doc.song().measureHeader(0).timeSignature == TimeSignature(6, 8));
    CHECK(doc.song().measureHeader(1).timeSignature == TimeSignature(6, 8));
    CHECK(doc.song().measureHeader(2).timeSignature == TimeSignature(3, 4));
    CHECK(doc.undoCount() == 1);
    CHECK(doc.undoName() == "Change time signature");

    // From the middle of a run: the measures before it keep theirs.
    doc.execute(ghostnote::core::changeTimeSignature(doc.song(), 3, TimeSignature(2, 4)));
    CHECK(doc.song().measureHeader(2).timeSignature == TimeSignature(3, 4));
    CHECK(doc.song().measureHeader(3).timeSignature == TimeSignature(2, 4));

    doc.undo();
    doc.undo();
    CHECK(doc.song() == original);

    // Nothing to change, and a measure the song does not have.
    CHECK(ghostnote::core::changeTimeSignature(original, 2, TimeSignature(3, 4)) == nullptr);
    CHECK_THROWS_AS(ghostnote::core::changeTimeSignature(original, 4, TimeSignature(3, 4)),
                    std::out_of_range);
}

TEST_CASE("A shorter time signature keeps tempo and mix changes inside their measures",
          "[core][document]") {
    // ADR-0042, ADR-0191: what is anchored past a measure's new end moves to
    // the start of the next measure, the last of each kind there; a change
    // already starting that measure wins, and in the last measure it goes.
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    using ghostnote::core::SetMixChanges;
    Song song = smallSong(); // 4/4, 4/4, 3/4, 4/4
    song.measureHeader(1).tempoChanges = {
        TempoChange{.offset = Fraction(1, 2), .tempo = Tempo(100)},
        TempoChange{.offset = Fraction(3, 4), .tempo = Tempo(90), .gradual = true}};
    song.setMixChanges(
        0, {{.measure = 0, .offset = Fraction(7, 8), .value = 0.5},
            {.measure = 1, .offset = Fraction(1, 4), .parameter = MixParameter::Pan, .value = -0.5},
            {.measure = 1, .offset = Fraction(5, 8), .value = 0.75},
            {.measure = 1, .offset = Fraction(3, 4), .value = 0.25, .gradual = true}});
    song.setMixChanges(
        1,
        {{.measure = 2, .offset = Fraction(1, 2), .value = 0.125},
         {.measure = 3, .value = 0.875},
         {.measure = 3, .offset = Fraction(5, 8), .parameter = MixParameter::Pan, .value = 1.0}});
    const Song original = song;
    Document doc(song);

    doc.execute(ghostnote::core::changeTimeSignature(doc.song(), 0, TimeSignature(2, 4)));
    CHECK(doc.undoCount() == 1);
    CHECK(doc.undoName() == "Change time signature");
    const Song& fitted = doc.song();
    CHECK(fitted.measureHeader(1).tempoChanges.empty());
    CHECK(fitted.measureHeader(2).tempoChanges ==
          std::vector<TempoChange>{
              TempoChange{.offset = Fraction(0), .tempo = Tempo(90), .gradual = true}});
    CHECK(
        fitted.track(0).mixChanges() ==
        std::vector<MixChange>{
            {.measure = 1, .value = 0.5},
            {.measure = 1, .offset = Fraction(1, 4), .parameter = MixParameter::Pan, .value = -0.5},
            {.measure = 2, .value = 0.25, .gradual = true}});
    CHECK(fitted.track(1).mixChanges() == original.track(1).mixChanges());

    // Measure 2 alone: its volume change meets the one starting measure 3.
    doc.execute(ghostnote::core::changeTimeSignature(doc.song(), 2, TimeSignature(2, 4)));
    CHECK(doc.song().track(1).mixChanges().size() == 2);
    CHECK(doc.song().track(1).mixChanges()[0] == MixChange{.measure = 3, .value = 0.875});
    CHECK(doc.song().measureHeader(2).tempoChanges.size() == 1); // at 0: still inside
    // The last measure: nothing follows it.
    doc.execute(ghostnote::core::changeTimeSignature(doc.song(), 3, TimeSignature(2, 4)));
    const std::vector<MixChange> last{{.measure = 3, .value = 0.875}};
    CHECK(doc.song().track(1).mixChanges() == last);

    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == original);
    while (doc.canRedo()) {
        doc.redo();
    }
    CHECK(doc.song().track(1).mixChanges() == last);
    // Every change is inside its measure, so the song can be set again as it is.
    for (std::size_t t = 0; t < doc.song().trackCount(); ++t) {
        Song copy = doc.song();
        CHECK_NOTHROW(copy.setMixChanges(t, doc.song().track(t).mixChanges()));
    }
}

TEST_CASE("A tempo change can be made gradual and sudden again", "[core][document]") {
    // ADR-0082: a measure without a change starts one at the tempo in force.
    const Song original = smallSong();
    Document doc(original);
    doc.execute(ghostnote::core::changeTempoGradual(doc.song(), 1, true));
    CHECK(
        doc.song().measureHeader(1).tempoChanges ==
        std::vector<TempoChange>{TempoChange{.offset = {}, .tempo = Tempo(120), .gradual = true}});
    CHECK(doc.undoName() == "Change tempo");
    CHECK(ghostnote::core::changeTempoGradual(doc.song(), 1, true) == nullptr);

    // Another tempo keeps it gradual; it can be sudden again.
    doc.execute(ghostnote::core::changeTempo(doc.song(), 1, 90));
    CHECK(doc.song().measureHeader(1).tempoChanges.front() ==
          TempoChange{.offset = {}, .tempo = Tempo(90), .gradual = true});
    doc.execute(ghostnote::core::changeTempoGradual(doc.song(), 1, false));
    CHECK_FALSE(doc.song().measureHeader(1).tempoChanges.front().gradual);
    CHECK(doc.song().tempoAt(1) == Tempo(90));
    CHECK(ghostnote::core::changeTempoGradual(doc.song(), 2, false) == nullptr);
    doc.undo();
    doc.undo();
    doc.undo();
    CHECK(doc.song() == original);

    CHECK_THROWS_AS(ghostnote::core::changeTempoGradual(original, 0, true), std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::changeTempoGradual(original, 4, true), std::out_of_range);
}

TEST_CASE("A tempo change starts a measure and holds until the next one", "[core][document]") {
    Song original = smallSong();
    // A change halfway through measure 1 is not the one that starts it.
    original.measureHeader(1).tempoChanges.push_back(
        TempoChange{.offset = Fraction(1, 2), .tempo = Tempo(140)});
    Document doc(original);

    doc.execute(ghostnote::core::changeTempo(doc.song(), 1, 90));
    REQUIRE(doc.song().measureHeader(1).tempoChanges.size() == 2);
    CHECK(doc.song().measureHeader(1).tempoChanges.front() ==
          TempoChange{.offset = {}, .tempo = Tempo(90)});
    CHECK(doc.song().tempoAt(1).bpm() == 90.0);
    CHECK(doc.song().tempoAt(1, Fraction(1, 2)).bpm() == 140.0);
    CHECK(doc.song().tempoAt(0).bpm() == 120.0);
    CHECK(doc.undoName() == "Change tempo");

    // Another tempo replaces it, and none takes it away.
    doc.execute(ghostnote::core::changeTempo(doc.song(), 1, 100));
    CHECK(doc.song().measureHeader(1).tempoChanges.size() == 2);
    CHECK(doc.song().tempoAt(1).bpm() == 100.0);
    doc.execute(ghostnote::core::changeTempo(doc.song(), 1, std::nullopt));
    CHECK(doc.song().measureHeader(1) == original.measureHeader(1));
    CHECK(doc.undoCount() == 3);
    doc.undo();
    doc.undo();
    doc.undo();
    CHECK(doc.song() == original);

    // Nothing to change: no tempo to take away, or the same one again.
    CHECK(ghostnote::core::changeTempo(original, 2, std::nullopt) == nullptr);
    doc.execute(ghostnote::core::changeTempo(doc.song(), 2, 75));
    CHECK(ghostnote::core::changeTempo(doc.song(), 2, 75) == nullptr);

    // Tempos out of range and measures the song does not have are refused.
    CHECK_THROWS_AS(ghostnote::core::changeTempo(original, 1, 5), std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::changeTempo(original, 4, 90), std::out_of_range);
}

TEST_CASE("A tempo change counts in the beat the song counts in there", "[core][document]") {
    Song original = smallSong();
    const Duration dottedQuarter(NoteValue::Quarter, 1);
    original.setStartTempo(Tempo(60, dottedQuarter));
    Document doc(original);
    doc.execute(ghostnote::core::changeTempo(doc.song(), 3, 80));
    CHECK(doc.song().tempoAt(3) == Tempo(80, dottedQuarter));
}

TEST_CASE("The first measure's tempo is the song's, in the beat it counts in", "[core][document]") {
    // ADR-0042: the song's own tempo starts the first measure; the app's
    // measure popup and the CLI's tempo steps set it through this edit.
    Song original = smallSong();
    const Duration dottedQuarter(NoteValue::Quarter, 1);
    original.setStartTempo(Tempo(60, dottedQuarter));
    Document doc(original);
    doc.execute(ghostnote::core::changeTempo(doc.song(), 0, 80));
    CHECK(doc.song().startTempo() == Tempo(80, dottedQuarter));
    CHECK(doc.song().measureHeader(0) == original.measureHeader(0));
    CHECK(doc.undoName() == "Change tempo");
    // The same again, or none: the first measure always has a tempo.
    CHECK(ghostnote::core::changeTempo(doc.song(), 0, 80) == nullptr);
    CHECK(ghostnote::core::changeTempo(doc.song(), 0, std::nullopt) == nullptr);
    CHECK_THROWS_AS(ghostnote::core::changeTempo(doc.song(), 0, 5), std::invalid_argument);

    // A change written at the very start, as Guitar Pro files have, is what
    // the first measure plays: that is the one changed, or taken away.
    Song imported = original;
    imported.measureHeader(0).tempoChanges = {TempoChange{.offset = {}, .tempo = Tempo(90)}};
    Document other(imported);
    other.execute(ghostnote::core::changeTempo(other.song(), 0, 100));
    CHECK(other.song().tempoAt(0) == Tempo(100));
    CHECK(other.song().startTempo() == imported.startTempo());
    // Naming a beat unit updates that offset-0 change rather than startTempo(),
    // even when the new tempo equals startTempo(), and returns null on a no-op.
    other.execute(ghostnote::core::changeTempo(other.song(), 0, 120, dottedQuarter));
    CHECK(other.song().tempoAt(0) == Tempo(120, dottedQuarter));
    CHECK(other.song().startTempo() == imported.startTempo());
    CHECK(ghostnote::core::changeTempo(other.song(), 0, 120, dottedQuarter) == nullptr);
    other.execute(ghostnote::core::changeTempo(other.song(), 0, 60, dottedQuarter));
    CHECK(other.song().tempoAt(0) == Tempo(60, dottedQuarter));
    other.undo();
    CHECK(other.song().tempoAt(0) == Tempo(120, dottedQuarter));
    other.execute(ghostnote::core::changeTempo(other.song(), 0, std::nullopt));
    CHECK(other.song().tempoAt(0) == imported.startTempo());

    // Naming a beat unit when measure 0 has no offset-0 change updates startTempo().
    doc.execute(ghostnote::core::changeTempo(doc.song(), 0, 95, Duration(NoteValue::Quarter)));
    CHECK(doc.song().startTempo() == Tempo(95, Duration(NoteValue::Quarter)));
    CHECK(ghostnote::core::changeTempo(doc.song(), 0, 95, Duration(NoteValue::Quarter)) == nullptr);

    // Before the song has a measure, the first measure's tempo is the song's.
    Document empty{Song{}};
    empty.execute(ghostnote::core::changeTempo(empty.song(), 0, 90));
    CHECK(empty.song().startTempo() == Tempo(90));
    CHECK(empty.song().tempoAt(0) == Tempo(90));
    CHECK_THROWS_AS(ghostnote::core::changeTempo(Song{}, 1, 90), std::out_of_range);
}

TEST_CASE("A key signature change runs until the next change", "[core][document]") {
    Song original = smallSong();
    original.measureHeader(3).keySignature = KeySignature(-1, KeyMode::Minor);
    Document doc(original);

    doc.execute(
        ghostnote::core::changeKeySignature(doc.song(), 1, KeySignature(2, KeyMode::Major)));
    CHECK(doc.song().measureHeader(0).keySignature == KeySignature());
    CHECK(doc.song().measureHeader(1).keySignature == KeySignature(2, KeyMode::Major));
    CHECK(doc.song().measureHeader(2).keySignature == KeySignature(2, KeyMode::Major));
    CHECK(doc.song().measureHeader(3).keySignature == KeySignature(-1, KeyMode::Minor));
    CHECK(doc.undoName() == "Change key signature");
    // The time signatures are left alone.
    CHECK(doc.song().measureHeader(2).timeSignature == TimeSignature(3, 4));

    doc.undo();
    CHECK(doc.song() == original);
    CHECK(ghostnote::core::changeKeySignature(original, 0, KeySignature()) == nullptr);
}

TEST_CASE("Each line of the credits is set on its own as one undo step", "[core][document]") {
    using ghostnote::core::Credit;
    Song original = smallSong();
    original.info().title = "Etude";
    Document doc(original);

    doc.execute(ghostnote::core::changeCredit(doc.song(), Credit::Album, "Studies"));
    doc.execute(ghostnote::core::changeCredit(doc.song(), Credit::Words, "A. Poet"));
    doc.execute(
        ghostnote::core::changeCredit(doc.song(), Credit::Notes, "Play it slowly.\nThen faster."));
    const SongInfo& info = doc.song().info();
    CHECK(info.title == "Etude");
    CHECK(info.album == "Studies");
    CHECK(info.words == "A. Poet");
    CHECK(info.notes == "Play it slowly.\nThen faster.");
    CHECK(ghostnote::core::creditOf(info, Credit::Words) == "A. Poet");
    CHECK(ghostnote::core::creditOf(info, Credit::Copyright).empty());
    CHECK(doc.undoName() == "Edit song info");
    CHECK(doc.undoCount() == 3);

    // A credit that reads the text already needs no edit; an empty one clears it.
    CHECK(ghostnote::core::changeCredit(doc.song(), Credit::Album, "Studies") == nullptr);
    doc.execute(ghostnote::core::changeCredit(doc.song(), Credit::Title, ""));
    CHECK(doc.song().info().title.empty());

    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == original);
}

TEST_CASE("A section is named at the measure it starts and only there", "[core][document]") {
    Song original = smallSong();
    Document doc(original);

    doc.execute(ghostnote::core::changeSection(doc.song(), 0, "Intro"));
    doc.execute(ghostnote::core::changeSection(doc.song(), 2, "Chorus"));
    CHECK(doc.song().measureHeader(0).section == "Intro");
    CHECK(doc.song().measureHeader(1).section.empty());
    CHECK(doc.song().measureHeader(2).section == "Chorus");
    CHECK(doc.undoName() == "Change section");
    // Signatures and tempo are left alone, and a new measure starts no section.
    CHECK(doc.song().measureHeader(2).timeSignature == original.measureHeader(2).timeSignature);
    CHECK(doc.song().measureHeader(0).continuation().section.empty());

    // The name it has already needs no edit; an empty name takes it off.
    CHECK(ghostnote::core::changeSection(doc.song(), 2, "Chorus") == nullptr);
    doc.execute(ghostnote::core::changeSection(doc.song(), 0, ""));
    CHECK(doc.song().measureHeader(0).section.empty());

    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == original);
    CHECK_THROWS_AS(ghostnote::core::changeSection(original, 4, "Outro"), std::out_of_range);
}

TEST_CASE("Edits say whether they change what the pages show and what plays", "[core][document]") {
    using ghostnote::core::Changes;
    const Song original = smallSong();
    Document doc(original);
    const auto last = [&doc] {
        return doc.lastChanges();
    };

    doc.execute(std::make_unique<SetSongInfo>(SongInfo{.title = "Etude"}));
    CHECK(last() == Changes{.notation = true, .sound = false});
    doc.execute(std::make_unique<SetTrackMix>(1, TrackMix{.volume = 0.5}));
    CHECK(last() == Changes{.notation = false, .sound = false});

    // Text written above a beat does not sound; a fret does.
    Measure written = doc.song().track(0).staff(0).measure(1);
    written.voices[0].beats[0].text = ghostnote::core::SharedOptional<std::string>("riff");
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 1, written));
    CHECK(last() == Changes{.notation = true, .sound = false});
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 1, wholeNote(doc.song(), 0, 9)));
    CHECK(last() == Changes{});

    // A section's name does not sound; a tempo change does.
    MeasureHeader named = doc.song().measureHeader(0);
    named.section = "Intro";
    doc.execute(std::make_unique<SetMeasureHeader>(0, named));
    CHECK(last() == Changes{.notation = true, .sound = false});
    MeasureHeader faster = doc.song().measureHeader(1);
    faster.tempoChanges = {TempoChange{.tempo = Tempo(140)}};
    doc.execute(std::make_unique<SetMeasureHeader>(1, faster));
    CHECK(last() == Changes{});

    // A group changes what any of its edits changes.
    std::vector<std::unique_ptr<ghostnote::core::Command>> quiet;
    quiet.push_back(std::make_unique<SetTrackMix>(0, TrackMix{.volume = 0.25}));
    quiet.push_back(std::make_unique<SetSongInfo>(SongInfo{.title = "Study"}));
    doc.execute(std::make_unique<CommandGroup>("Quiet", std::move(quiet)));
    CHECK(last() == Changes{.notation = true, .sound = false});

    // Undo and redo change what the edit changed.
    doc.undo();
    CHECK(last() == Changes{.notation = true, .sound = false});
    doc.undo();
    CHECK(last() == Changes{});
    doc.redo();
    CHECK(last() == Changes{});
    // Anything else, or nothing done yet, may change everything.
    CHECK(Document(original).lastChanges() == Changes{});
    doc.execute(std::make_unique<InsertMeasures>(0, 1));
    CHECK(last() == Changes{.measures = ghostnote::core::IndexMove::inserted(0, 1)});

    // Volume and pan during the song are not drawn; a sound change is
    // (ADR-0208), and so is taking it away, undone or redone.
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    using ghostnote::core::SetMixChanges;
    const MixChange volume{.measure = 1, .value = 0.5};
    const MixChange sound{.measure = 2, .parameter = MixParameter::Program, .value = 29};
    doc.execute(std::make_unique<SetMixChanges>(0, std::vector{volume}));
    CHECK(last() == Changes{.notation = false, .sound = true});
    doc.execute(std::make_unique<SetMixChanges>(0, std::vector{volume, sound}));
    CHECK(last() == Changes{});
    doc.undo();
    CHECK(last() == Changes{});
    doc.redo();
    CHECK(last() == Changes{});
    doc.execute(std::make_unique<SetMixChanges>(0, std::vector{sound}));
    CHECK(last() == Changes{.notation = false, .sound = true});
    doc.execute(std::make_unique<SetMixChanges>(0, std::vector<MixChange>{}));
    CHECK(last() == Changes{});
}

TEST_CASE("An index follows the tracks or measures a move inserts or removes", "[core][document]") {
    using ghostnote::core::IndexMove;
    const IndexMove inserted = IndexMove::inserted(2, 3);
    CHECK(inserted.follow(1) == 1);
    CHECK(inserted.follow(2) == 5);
    CHECK(inserted.follow(4) == 7);

    const IndexMove removed = IndexMove::removed(2, 3);
    CHECK(removed.follow(1) == 1);
    CHECK(removed.follow(2) == std::nullopt);
    CHECK(removed.follow(4) == std::nullopt);
    CHECK(removed.follow(5) == 2);
    // One removed lands where the removed ones were: on the one after them.
    CHECK(removed.followOrNext(3) == 2);
    CHECK(removed.followOrNext(6) == 3);

    // Undoing one move is the other, and an index goes back where it was.
    CHECK(inserted.undone() == IndexMove::removed(2, 3));
    CHECK(removed.undone() == inserted);
    for (std::size_t i = 0; i < 8; ++i) {
        CHECK(inserted.undone().follow(*inserted.follow(i)) == i);
    }

    // An index whose own was removed lands on the next one, and undoing the
    // removal puts it back on its own; one that only moved goes back past.
    bool landed = false;
    CHECK(removed.followOrNext(3, landed) == 2);
    CHECK(landed);
    CHECK(IndexMove{}.followOrNext(2, landed) == 2);
    CHECK(landed); // an edit that moves nothing keeps what it remembers
    CHECK(removed.undone().followOrNext(2, landed) == 2);
    CHECK_FALSE(landed);
    CHECK(removed.followOrNext(5, landed) == 2);
    CHECK_FALSE(landed);
    CHECK(removed.undone().followOrNext(2, landed) == 5);

    // Nothing moved, or not known how: every index stays.
    CHECK(IndexMove{}.follow(4) == 4);
    CHECK(IndexMove::unknown().follow(4) == 4);
    CHECK(IndexMove::unknown().undone() == IndexMove::unknown());

    // One move then none is that move; two moves are not known as one.
    CHECK(IndexMove{}.then(removed) == removed);
    CHECK(removed.then(IndexMove{}) == removed);
    CHECK(inserted.then(removed) == IndexMove::unknown());
}

TEST_CASE("Edits say how they moved the tracks and measures, and undo moves them back",
          "[core][document]") {
    using ghostnote::core::Changes;
    using ghostnote::core::IndexMove;
    Document doc(smallSong());

    doc.execute(std::make_unique<RemoveTrack>(0));
    CHECK(doc.lastChanges().tracks == IndexMove::removed(0, 1));
    CHECK(doc.lastChanges().measures == IndexMove{});
    doc.undo();
    CHECK(doc.lastChanges().tracks == IndexMove::inserted(0, 1));
    doc.redo();
    CHECK(doc.lastChanges().tracks == IndexMove::removed(0, 1));

    doc.execute(std::make_unique<InsertTrack>(1, guitar()));
    CHECK(doc.lastChanges().tracks == IndexMove::inserted(1, 1));

    doc.execute(std::make_unique<RemoveMeasures>(1, 2));
    CHECK(doc.lastChanges().measures == IndexMove::removed(1, 2));
    CHECK(doc.lastChanges().tracks == IndexMove{});
    doc.undo();
    CHECK(doc.lastChanges().measures == IndexMove::inserted(1, 2));

    // An edit of what tracks and measures hold moves nothing.
    doc.execute(std::make_unique<SetTrackMix>(0, TrackMix{.volume = 0.5}));
    CHECK(doc.lastChanges().tracks == IndexMove{});
    CHECK(doc.lastChanges().measures == IndexMove{});

    // A group moves what its one structural edit moves.
    std::vector<std::unique_ptr<ghostnote::core::Command>> grown;
    grown.push_back(std::make_unique<InsertMeasures>(0, 2));
    grown.push_back(std::make_unique<SetSongInfo>(SongInfo{.title = "Grown"}));
    doc.execute(std::make_unique<CommandGroup>("Grow", std::move(grown)));
    CHECK(doc.lastChanges().measures == IndexMove::inserted(0, 2));
    doc.undo();
    CHECK(doc.lastChanges().measures == IndexMove::removed(0, 2));

    // Another song in its place: how anything moved is not known.
    doc.execute(std::make_unique<ReplaceSong>(smallSong(), "Reading options"));
    CHECK(doc.lastChanges().tracks == IndexMove::unknown());
    CHECK(doc.lastChanges().measures == IndexMove::unknown());
}

TEST_CASE("An edit that moves tracks or measures without saying so moves them in no known way",
          "[core][document]") {
    using ghostnote::core::IndexMove;
    // A command that adds a track and a measure but keeps the default changes().
    class Grow final : public ghostnote::core::Command {
    public:
        void apply(Song& song) override {
            song.addTrack(guitar());
            song.appendMeasures(1);
        }
        void revert(Song& song) override {
            song.removeMeasures(song.measureCount() - 1);
            song.removeTrack(song.trackCount() - 1);
        }
        [[nodiscard]] std::string_view name() const noexcept override { return "Grow"; }
    };
    Document doc(smallSong());
    doc.execute(std::make_unique<Grow>());
    CHECK(doc.lastChanges().tracks == IndexMove::unknown());
    CHECK(doc.lastChanges().measures == IndexMove::unknown());
    doc.undo();
    CHECK(doc.lastChanges().tracks == IndexMove::unknown());
    doc.redo();
    CHECK(doc.lastChanges().measures == IndexMove::unknown());
}

TEST_CASE("Mix changes are one undoable edit and come back with removed measures",
          "[core][document]") {
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    using ghostnote::core::SetMixChanges;
    Document doc(smallSong());
    const Song original = doc.song();
    const std::vector<MixChange> changes{
        {.measure = 1, .parameter = MixParameter::Volume, .value = 0.5, .gradual = true},
        {.measure = 3, .parameter = MixParameter::Pan, .value = -1.0}};
    doc.execute(std::make_unique<SetMixChanges>(1, changes));
    CHECK(doc.song().track(1).mixChanges() == changes);
    CHECK(doc.song().track(0).mixChanges().empty());
    CHECK(doc.undoName() == "Change mix changes");
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetMixChanges>(
                        0, std::vector<MixChange>{{.measure = 9, .value = 0.5}})),
                    std::invalid_argument);
    CHECK(doc.undoName() == "Change mix changes"); // refused commands are not recorded

    doc.execute(std::make_unique<RemoveMeasures>(1, 2));
    REQUIRE(doc.song().track(1).mixChanges().size() == 1);
    CHECK(doc.song().track(1).mixChanges()[0].measure == 1); // the pan change, moved back
    doc.undo();
    CHECK(doc.song().track(1).mixChanges() == changes);
    doc.undo();
    CHECK(doc.song() == original);
    doc.redo();
    CHECK(doc.song().track(1).mixChanges() == changes);
}

TEST_CASE("A mix change is set, changed or taken away at its place", "[core][document]") {
    using ghostnote::core::changeMix;
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    Document doc(smallSong());
    const Song original = doc.song();
    const Fraction half(1, 2);

    CHECK(changeMix(doc.song(), 0, 1, half, MixParameter::Volume, std::nullopt) == nullptr);
    doc.execute(changeMix(doc.song(), 0, 1, half, MixParameter::Volume, 0.5, true));
    doc.execute(changeMix(doc.song(), 0, 1, half, MixParameter::Pan, -1.0));
    doc.execute(changeMix(doc.song(), 0, 0, Fraction(0), MixParameter::Volume, 0.25));
    CHECK(doc.undoName() == "Change mix changes");
    CHECK(doc.song().track(0).mixChanges() ==
          std::vector<MixChange>{
              {.measure = 0, .value = 0.25},
              {.measure = 1, .offset = half, .value = 0.5, .gradual = true},
              {.measure = 1, .offset = half, .parameter = MixParameter::Pan, .value = -1.0}});

    // The same again changes nothing; another value or kind replaces it.
    CHECK(changeMix(doc.song(), 0, 1, half, MixParameter::Volume, 0.5, true) == nullptr);
    doc.execute(changeMix(doc.song(), 0, 1, half, MixParameter::Volume, 0.5, false));
    CHECK_FALSE(doc.song().track(0).mixChanges()[1].gradual);
    // Taking one away leaves the other parameter's change at the place.
    doc.execute(changeMix(doc.song(), 0, 1, half, MixParameter::Volume, std::nullopt, true));
    CHECK(doc.song().track(0).mixChanges().size() == 2);
    CHECK(doc.song().track(0).mixChanges()[1].parameter == MixParameter::Pan);

    // A place outside the song is refused when the edit runs.
    CHECK_THROWS_AS(doc.execute(changeMix(doc.song(), 0, 9, half, MixParameter::Pan, 0.0)),
                    std::invalid_argument);
    CHECK_THROWS_AS((void)changeMix(doc.song(), 5, 0, half, MixParameter::Pan, 0.0),
                    std::out_of_range);
    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == original);
}

TEST_CASE("Checked track name, program and mix edits validate before comparing and skip no-ops",
          "[core][document]") {
    using ghostnote::core::Changes;
    using ghostnote::core::changeTrackMix;
    using ghostnote::core::changeTrackName;
    using ghostnote::core::changeTrackProgram;
    Song song = smallSong();
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    const Song original = song;
    Document doc(song);

    // Track name: no-op returns null; empty clears; missing track throws.
    CHECK(changeTrackName(doc.song(), 1, doc.song().track(1).name()) == nullptr);
    doc.execute(changeTrackName(doc.song(), 1, "Lead guitar"));
    CHECK(doc.song().track(1).name() == "Lead guitar");
    CHECK(doc.undoName() == "Rename track");
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
    doc.execute(changeTrackName(doc.song(), 1, ""));
    CHECK(doc.song().track(1).name().empty());
    CHECK_THROWS_AS((void)changeTrackName(doc.song(), 9, "Nobody"), std::out_of_range);

    // Track program: bounds and percussion are checked before equality.
    const int clean = doc.song().track(1).instrument().midiProgram;
    CHECK(changeTrackProgram(doc.song(), 1, clean) == nullptr);
    doc.execute(changeTrackProgram(doc.song(), 1, 29));
    CHECK(doc.song().track(1).instrument().midiProgram == 29);
    CHECK(doc.undoName() == "Change sound");
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    CHECK(changeTrackProgram(doc.song(), 1, 29) == nullptr);
    CHECK_THROWS_AS((void)changeTrackProgram(doc.song(), 9, 0), std::out_of_range);
    CHECK_THROWS_AS((void)changeTrackProgram(doc.song(), 1, -1), std::invalid_argument);
    CHECK_THROWS_AS((void)changeTrackProgram(doc.song(), 1, 128), std::invalid_argument);
    const int drumProgram = doc.song().track(2).instrument().midiProgram;
    CHECK_THROWS_AS((void)changeTrackProgram(doc.song(), 2, drumProgram), std::invalid_argument);
    CHECK_THROWS_AS((void)changeTrackProgram(doc.song(), 2, 128), std::invalid_argument);

    // Track mix: volume and pan (including NaN) are checked before equality.
    const TrackMix initialMix = doc.song().track(0).mix();
    CHECK(changeTrackMix(doc.song(), 0, initialMix) == nullptr);
    const TrackMix quiet{.volume = 0.5, .pan = -0.25, .mute = false, .solo = true};
    doc.execute(changeTrackMix(doc.song(), 0, quiet));
    CHECK(doc.song().track(0).mix() == quiet);
    CHECK(doc.undoName() == "Change mix");
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = false});
    CHECK(changeTrackMix(doc.song(), 0, quiet) == nullptr);
    CHECK_THROWS_AS((void)changeTrackMix(doc.song(), 9, initialMix), std::out_of_range);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const TrackMix& bad :
         {TrackMix{.volume = -0.1}, TrackMix{.volume = 1.1}, TrackMix{.volume = nan},
          TrackMix{.pan = -1.1}, TrackMix{.pan = 1.1}, TrackMix{.pan = nan}}) {
        CHECK_THROWS_AS((void)changeTrackMix(doc.song(), 0, bad), std::invalid_argument);
    }

    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == original);
    while (doc.canRedo()) {
        doc.redo();
    }
    CHECK(doc.song().track(1).name().empty());
    CHECK(doc.song().track(1).instrument().midiProgram == 29);
    CHECK(doc.song().track(0).mix() == quiet);
}

TEST_CASE("Checked measure and track structure edits check bounds and skip zero counts",
          "[core][document]") {
    using ghostnote::core::Break;
    using ghostnote::core::changeBreaks;
    using ghostnote::core::changeMix;
    using ghostnote::core::insertMeasures;
    using ghostnote::core::insertTrack;
    using ghostnote::core::LayoutScope;
    using ghostnote::core::MixParameter;
    using ghostnote::core::removeMeasures;
    using ghostnote::core::removeTrack;
    const Song original = smallSong();
    Document doc(original);

    // Zero-count measure edits check the range first and return null when valid.
    CHECK(insertMeasures(doc.song(), 0, 0) == nullptr);
    CHECK(insertMeasures(doc.song(), doc.song().measureCount(), 0) == nullptr);
    CHECK_THROWS_AS((void)insertMeasures(doc.song(), doc.song().measureCount() + 1, 0),
                    std::out_of_range);
    CHECK_THROWS_AS((void)insertMeasures(doc.song(), 0, std::numeric_limits<std::size_t>::max()),
                    std::length_error);

    CHECK(removeMeasures(doc.song(), 0, 0) == nullptr);
    CHECK(removeMeasures(doc.song(), doc.song().measureCount(), 0) == nullptr);
    CHECK_THROWS_AS((void)removeMeasures(doc.song(), doc.song().measureCount() + 1, 0),
                    std::out_of_range);
    CHECK_THROWS_AS((void)removeMeasures(doc.song(), doc.song().measureCount(), 1),
                    std::out_of_range);
    CHECK_THROWS_AS((void)removeMeasures(doc.song(), 1, std::numeric_limits<std::size_t>::max()),
                    std::out_of_range);

    // Apply, undo and redo insert/remove measures and insert/remove tracks.
    doc.execute(insertMeasures(doc.song(), 2));
    CHECK(doc.song().measureCount() == 5);
    CHECK(doc.undoName() == "Insert measures");
    doc.execute(removeMeasures(doc.song(), 1, 2));
    CHECK(doc.song().measureCount() == 3);
    CHECK(doc.undoName() == "Remove measures");

    Track empty = guitar();
    doc.execute(insertTrack(doc.song(), 1, std::move(empty)));
    CHECK(doc.song().trackCount() == 3);
    CHECK(doc.song().track(1).staff(0).measureCount() == 3);
    CHECK(doc.undoName() == "Add track");
    doc.execute(removeTrack(doc.song(), 1));
    CHECK(doc.song().trackCount() == 2);
    CHECK(doc.undoName() == "Remove track");

    // Invariants rejected before constructing commands.
    CHECK_THROWS_AS((void)insertTrack(doc.song(), doc.song().trackCount() + 1, guitar()),
                    std::out_of_range);
    CHECK_THROWS_AS((void)removeTrack(doc.song(), doc.song().trackCount()), std::out_of_range);

    // Wrong measure count on a staff.
    CHECK_THROWS_AS((void)insertTrack(doc.song(), 0, original.track(0)), std::invalid_argument);

    // Wrong measure layout count on a track.
    Song withLayout = smallSong();
    const std::pair<std::size_t, Break> oneBreak{0, Break::System};
    Document layoutDoc(withLayout);
    layoutDoc.execute(
        changeBreaks(layoutDoc.song(), LayoutScope::ofTrack(0), std::span(&oneBreak, 1)));
    CHECK_THROWS_AS((void)insertTrack(doc.song(), 0, layoutDoc.song().track(0)),
                    std::invalid_argument);

    // Mix change past the target song's measures.
    Song withMix = smallSong();
    withMix.removeMeasures(3, 1); // 3 measures, matching `doc.song()`
    Document mixDoc(withMix);
    mixDoc.execute(changeMix(mixDoc.song(), 0, 2, Fraction{}, MixParameter::Volume, 0.5));
    doc.execute(removeMeasures(doc.song(), 2, 1)); // now 2 measures
    CHECK_THROWS_AS((void)insertTrack(doc.song(), 0, mixDoc.song().track(0)),
                    std::invalid_argument);

    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == original);
    while (doc.canRedo()) {
        doc.redo();
    }
    CHECK(doc.song().measureCount() == 2);
    CHECK(doc.song().trackCount() == 2);
}

TEST_CASE("ReplaceMeasure respects known SoundChange hints across execute, undo, and redo",
          "[core][document]") {
    using ghostnote::core::Changes;
    using ghostnote::core::LayoutParts;
    using ghostnote::core::LayoutScope;
    using ghostnote::core::resetLayout;
    using ghostnote::core::SharedValue;
    using ghostnote::core::edit_names::kEditMeasure;

    const Song original = smallSong();

    SECTION("Unknown compares on first apply and preserves the result across undo and redo") {
        Document doc(original);
        Measure textOnly = doc.song().track(0).staff(0).measure(0);
        textOnly.voices[0].beats[0].text = ghostnote::core::SharedOptional<std::string>("verse");
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, SharedValue<Measure>(textOnly),
                                                     std::string(kEditMeasure),
                                                     ReplaceMeasure::SoundChange::Unknown));
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
        doc.undo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
        doc.redo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});

        doc.execute(std::make_unique<ReplaceMeasure>(
            0, 0, 0, SharedValue<Measure>(wholeNote(doc.song(), 0, 7)), std::string(kEditMeasure),
            ReplaceMeasure::SoundChange::Unknown));
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
        doc.undo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
        doc.redo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
    }

    SECTION("Changed skips beat comparison and reports sound change on execute, undo, and redo") {
        Document doc(original);
        // Same sounding notes, differing only in text, so Unknown would report sound = false.
        Measure textOnly = doc.song().track(0).staff(0).measure(0);
        textOnly.voices[0].beats[0].text = ghostnote::core::SharedOptional<std::string>("hint");
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, std::move(textOnly),
                                                     std::string(kEditMeasure),
                                                     ReplaceMeasure::SoundChange::Changed));
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
        doc.undo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
        doc.redo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
    }

    SECTION("Unchanged skips beat comparison and reports no sound change across redo") {
        Document doc(original);
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, wholeNote(doc.song(), 0, 7),
                                                     std::string(kEditMeasure),
                                                     ReplaceMeasure::SoundChange::Unchanged));
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
        doc.undo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
        doc.redo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
    }

    SECTION("Out-of-range ReplaceMeasure throws before mutating regardless of SoundChange") {
        Document doc(original);
        CHECK_THROWS_AS(doc.execute(std::make_unique<ReplaceMeasure>(
                            0, 0, 99, Measure{}, std::string(kEditMeasure),
                            ReplaceMeasure::SoundChange::Changed)),
                        std::out_of_range);
        CHECK(doc.song() == original);
        CHECK_FALSE(doc.canUndo());
    }

    SECTION("resetLayout clearing beat room reports no sound change across execute, undo, redo") {
        Song roomy = original;
        roomy.track(0).staff(0).measure(0).voices[0].beats[0].room = 2;
        Document doc(roomy);
        doc.execute(resetLayout(doc.song(), LayoutScope::ofTrack(0), 0, 1,
                                LayoutParts{.room = true, .spacing = false, .breaks = false}));
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
        doc.undo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
        doc.redo();
        CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
    }
}
