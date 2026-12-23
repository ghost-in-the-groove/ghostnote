// SPDX-License-Identifier: AGPL-3.0-or-later
// Verify ADR-0111 change flags for ReplaceMeasure, piano roll edits, and
// CommandGroup: playback-only velocity/timing edits must leave notation false
// across do, undo, and redo, while written edits still mark notation true.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kHalf(NoteValue::Half);
const Duration kQuarter(NoteValue::Quarter);
const Duration kEighth(NoteValue::Eighth);

Song tiedGuitarSong() {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = song.track(0).staff(0);
    Note attack = staff.frettedNote(3, 2); // A3 on string 3
    attack.effects.bend = BendCurve::bend(100);
    Note tied = attack;
    tied.effects.tiedFromPrevious = true;

    staff.measure(0).voices[0].beats = {
        Beat{.duration = kQuarter, .notes = {attack}},
        Beat{.duration = kQuarter, .notes = {tied}},
        Beat{.duration = kHalf, .notes = {attack}},
    };
    staff.measure(1).voices[0].beats = {
        Beat{.duration = kQuarter, .notes = {tied}},
        Beat{.duration = kEighth, .notes = {staff.frettedNote(2, 1)}},
        Beat{.duration = kEighth},
        Beat{.duration = kHalf},
    };
    return song;
}

const Note& noteAt(const Song& song, std::size_t measure, std::size_t beat, std::size_t note = 0) {
    return song.track(0).staff(0).measure(measure).voices[0].beats.at(beat).notes.at(note);
}

} // namespace

TEST_CASE("Roll edit changes: setRollNoteVelocity skips notation on do, undo, and redo",
          "[core][piano_roll][changes]") {
    Document doc(tiedGuitarSong());
    const Song original = doc.song();
    const NoteVelocity loud{.mode = VelocityMode::Value, .value = 112};

    // Edit via the tied continuation in measure 1 to exercise a cross-measure tie chain
    // (CommandGroup of two ReplaceMeasure steps).
    Entry entry = setRollNoteVelocity(
        doc.song(),
        RollNoteRef{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 0, .note = 0}, loud);
    REQUIRE(entry.command != nullptr);
    doc.execute(std::move(entry.command));

    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    CHECK(noteAt(doc.song(), 0, 2).effects.velocity == loud);
    CHECK(noteAt(doc.song(), 1, 0).effects.velocity == loud);
    CHECK(noteAt(doc.song(), 0, 0).effects.velocity == NoteVelocity{});

    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    CHECK(doc.song() == original);

    doc.redo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    CHECK(noteAt(doc.song(), 0, 2).effects.velocity == loud);
    CHECK(noteAt(doc.song(), 1, 0).effects.velocity == loud);

    // Single-measure chain also keeps notation false.
    Entry single = setRollNoteVelocity(
        doc.song(),
        RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .note = 0},
        NoteVelocity{.mode = VelocityMode::Offset, .value = -18});
    REQUIRE(single.command != nullptr);
    doc.execute(std::move(single.command));
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    CHECK(noteAt(doc.song(), 0, 0).effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Offset, .value = -18});
    CHECK(noteAt(doc.song(), 0, 1).effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Offset, .value = -18});

    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    doc.redo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
}

TEST_CASE("Roll edit changes: setRollNoteTiming and caret timing/velocity skip notation",
          "[core][piano_roll][changes]") {
    Document doc(tiedGuitarSong());
    const Song original = doc.song();
    const NoteTiming shifted{.startOffset = -35, .playedLength = 420};

    Entry timingEntry = setRollNoteTiming(
        doc.song(),
        RollNoteRef{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 0, .note = 0},
        shifted);
    REQUIRE(timingEntry.command != nullptr);
    doc.execute(std::move(timingEntry.command));

    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    CHECK(noteAt(doc.song(), 0, 2).effects.timing == shifted);
    CHECK(noteAt(doc.song(), 1, 0).effects.timing == NoteTiming{});

    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    CHECK(doc.song() == original);

    doc.redo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    CHECK(noteAt(doc.song(), 0, 2).effects.timing == shifted);

    // So do the same edits at the caret.
    const Caret caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .string = 3};
    Entry caretVel =
        setNoteVelocity(doc.song(), caret, NoteVelocity{.mode = VelocityMode::Value, .value = 95});
    REQUIRE(caretVel.command != nullptr);
    doc.execute(std::move(caretVel.command));
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});

    Entry caretTime =
        setNoteTiming(doc.song(), caret, NoteTiming{.startOffset = 20, .playedLength = 0});
    REQUIRE(caretTime.command != nullptr);
    doc.execute(std::move(caretTime.command));
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});

    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    doc.redo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
}

TEST_CASE("Roll edit changes: quantizePlayedStarts and humanizeRollNotes skip notation",
          "[core][piano_roll][changes]") {
    Song song = tiedGuitarSong();
    // Give the attack in measure 0 beat 0 a non-zero offset so quantize has work to do.
    song.track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.timing.startOffset = 45;

    Document doc(song);
    const std::array refs{
        RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .note = 0},
        RollNoteRef{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 1, .note = 0},
    };

    Entry quantized = quantizePlayedStarts(
        doc.song(), refs, QuantizeOptions{.grid = Fraction(1, 8), .strength = 1.0});
    REQUIRE(quantized.command != nullptr);
    doc.execute(std::move(quantized.command));
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    doc.redo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});

    Entry humanized = humanizeRollNotes(
        doc.song(), refs,
        HumanizeOptions{.amount = 1.0, .maxTimingTicks = 30, .maxVelocityDelta = 20, .seed = 7});
    REQUIRE(humanized.command != nullptr);
    doc.execute(std::move(humanized.command));
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    doc.redo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
}

TEST_CASE("Roll edit changes: written roll edits still mark notation true",
          "[core][piano_roll][changes]") {
    Document doc(tiedGuitarSong());
    const RollNoteRef m1Note{
        .track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 1, .note = 0};

    Entry moved = moveRollNote(doc.song(), m1Note, 1, Fraction(1, 2), 62);
    REQUIRE(moved.command != nullptr);
    doc.execute(std::move(moved.command));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});

    Entry resized = resizeRollNote(doc.song(), m1Note, kQuarter);
    REQUIRE(resized.command != nullptr);
    doc.execute(std::move(resized.command));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});

    Entry added = addRollNote(
        doc.song(),
        RollPlace{.track = 0, .staff = 0, .measure = 1, .voice = 0, .offset = Fraction(3, 4)}, 64,
        kQuarter);
    REQUIRE(added.command != nullptr);
    doc.execute(std::move(added.command));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});

    const Caret caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .string = 3};
    Entry shifted = shiftNoteString(doc.song(), caret, 1);
    REQUIRE(shifted.command != nullptr);
    doc.execute(std::move(shifted.command));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
}

TEST_CASE("ReplaceMeasure: Unknown layoutChange detects playback-only vs notation edits",
          "[core][commands][changes]") {
    Song base = tiedGuitarSong();
    base.track(0).staff(0).measure(0).voices[0].beats[0].graces = {
        Grace{.duration = kEighth, .notes = {base.track(0).staff(0).frettedNote(3, 0)}}};
    Document doc(base);

    // Velocity/timing changes (including on grace notes) with Unknown layoutChange.
    Measure playbackOnly = doc.song().track(0).staff(0).measure(0);
    playbackOnly.voices[0].beats[0].notes[0].effects.velocity =
        NoteVelocity{.mode = VelocityMode::Value, .value = 88};
    playbackOnly.voices[0].beats[0].notes[0].effects.timing =
        NoteTiming{.startOffset = -12, .playedLength = 240};
    playbackOnly.voices[0].beats[0].graces[0].notes[0].effects.velocity =
        NoteVelocity{.mode = VelocityMode::Offset, .value = -10};

    auto cmd = std::make_unique<ReplaceMeasure>(0, 0, 0, playbackOnly, "Change note velocity");
    const std::size_t expectedBytes = cmd->heldBytes();
    doc.execute(std::move(cmd));
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    CHECK(doc.historyBytes() == expectedBytes);
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    doc.redo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});

    // Written dynamic changes notation (and sound).
    Measure withDynamic = doc.song().track(0).staff(0).measure(0);
    withDynamic.voices[0].beats[0].notes[0].effects.dynamic = Dynamic::FF;
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, withDynamic));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});

    // Non-sounding annotation + velocity changes both notation and sound.
    Measure withTextAndVelocity = doc.song().track(0).staff(0).measure(0);
    withTextAndVelocity.voices[0].beats[0].text = SharedOptional(std::string("palm mute"));
    withTextAndVelocity.voices[0].beats[0].notes[0].effects.velocity =
        NoteVelocity{.mode = VelocityMode::Value, .value = 70};
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, withTextAndVelocity));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});

    // Out-of-range ReplaceMeasure throws before mutating anything.
    ReplaceMeasure bad(0, 0, 99, playbackOnly);
    Song untouched = doc.song();
    CHECK_THROWS_AS(bad.apply(untouched), std::out_of_range);
    CHECK(untouched == doc.song());
}

TEST_CASE("CommandGroup: combines LayoutChange::Unchanged and mixed ReplaceMeasure changes",
          "[core][commands][changes]") {
    Document doc(tiedGuitarSong());

    Measure m0Vel = doc.song().track(0).staff(0).measure(0);
    m0Vel.voices[0].beats[0].notes[0].effects.velocity =
        NoteVelocity{.mode = VelocityMode::Value, .value = 100};
    Measure m1Time = doc.song().track(0).staff(0).measure(1);
    m1Time.voices[0].beats[1].notes[0].effects.timing = NoteTiming{.startOffset = 25};

    std::vector<std::unique_ptr<Command>> playbackGroup;
    playbackGroup.push_back(std::make_unique<ReplaceMeasure>(
        0, 0, 0, m0Vel, "Vel", ReplaceMeasure::SoundChange::Changed,
        ReplaceMeasure::LayoutChange::Unchanged));
    playbackGroup.push_back(std::make_unique<ReplaceMeasure>(
        0, 0, 1, m1Time, "Time", ReplaceMeasure::SoundChange::Changed,
        ReplaceMeasure::LayoutChange::Unchanged));

    doc.execute(std::make_unique<CommandGroup>("Playback batch", std::move(playbackGroup)));
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});
    doc.redo();
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = true});

    // Mixed group: one playback-only ReplaceMeasure + one notation-changing ReplaceMeasure.
    Measure m0Same = doc.song().track(0).staff(0).measure(0);
    m0Same.voices[0].beats[0].notes[0].effects.velocity = NoteVelocity{};
    Measure m1Pitch = doc.song().track(0).staff(0).measure(1);
    m1Pitch.voices[0].beats[1].notes[0].position = FretPosition{.string = 2, .fret = 3};
    m1Pitch.voices[0].beats[1].notes[0].pitch = Pitch::fromMidi(62);

    std::vector<std::unique_ptr<Command>> mixedGroup;
    mixedGroup.push_back(std::make_unique<ReplaceMeasure>(0, 0, 0, m0Same, "Vel",
                                                          ReplaceMeasure::SoundChange::Changed,
                                                          ReplaceMeasure::LayoutChange::Unchanged));
    mixedGroup.push_back(std::make_unique<ReplaceMeasure>(0, 0, 1, m1Pitch, "Pitch"));

    doc.execute(std::make_unique<CommandGroup>("Mixed batch", std::move(mixedGroup)));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});
}

TEST_CASE("Roll edit changes: a sticking is drawn and does not sound", "[core][changes]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    Measure content = song.track(0).staff(0).measure(0);
    content.voices[0].beats = {Beat{.duration = Duration(NoteValue::Whole),
                                    .notes = {Note{.pitch = Pitch::fromMidi(38)}}}};
    song.track(0).staff(0).measure(0) = content;
    Document doc(std::move(song));

    content.voices[0].beats[0].notes[0].effects.sticking = Sticking::Left;
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, content, "Edit"));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
}
