// SPDX-License-Identifier: AGPL-3.0-or-later
// Tie chains: which note a tie continues and which continues it, the one rule
// that validation, playback and the edits read (ADR-0394).
#include <ghostnote/core/chord_write.hpp>
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure_batch.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/retune.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kQuarter(NoteValue::Quarter);
const Duration kHalf(NoteValue::Half);
const Duration kWhole(NoteValue::Whole);

Note note(const char* pitch, bool tied = false) {
    Note result{.pitch = Pitch::parse(pitch).value()};
    result.effects.tiedFromPrevious = tied;
    return result;
}

Note tiedOn(Note from) {
    from.effects.tiedFromPrevious = true;
    return from;
}

// An instrument from its preset, 4/4, over `measures` empty measures.
Song song(const char* preset, std::size_t measures) {
    Song result;
    result.appendMeasures(measures);
    result.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    return result;
}

// A4 on the first string of a guitar, loud and held over `measures` measures
// in voices 1 and 2, as one whole note in each.
Song heldOnGuitar(std::size_t measures) {
    Song held = song("electric-guitar", measures);
    Staff& staff = held.track(0).staff(0);
    const Note plain = staff.frettedNote(1, 5);
    Note loud = plain;
    loud.effects.dynamic = Dynamic::FF;
    for (std::size_t m = 0; m < measures; ++m) {
        const Beat beat{.duration = kWhole, .notes = {m == 0 ? loud : tiedOn(plain)}};
        staff.measure(m).voices[0].beats = {beat};
        staff.measure(m).voices[1].beats = {beat};
    }
    return held;
}

// The measures of `song`'s first staff whose first note is tied on, in `voice`.
std::vector<std::size_t> tiedMeasures(const Song& song, std::size_t voice = 0) {
    std::vector<std::size_t> found;
    const Staff& staff = song.track(0).staff(0);
    for (std::size_t m = 0; m < staff.measureCount(); ++m) {
        const std::vector<Beat>& beats = staff.measure(m).voices.at(voice).beats;
        if (!beats.empty() && !beats[0].notes.empty() &&
            beats[0].notes[0].effects.tiedFromPrevious) {
            found.push_back(m);
        }
    }
    return found;
}

std::vector<Beat>& beatsOf(Song& song, std::size_t measure, std::size_t voice = 0) {
    return song.track(0).staff(0).measure(measure).voices.at(voice).beats;
}

TieChains chainsOf(const Song& song, TieReading reading = TieReading::Written) {
    return TieChains(song, song.track(0).staff(0), 0, reading);
}

constexpr TiePlace place(std::size_t measure, std::size_t beat, std::size_t note = 0) {
    return TiePlace{.measure = measure, .beat = beat, .note = note};
}

bool hasOrphanTie(const Song& song) {
    return std::ranges::any_of(validate(song), [](const Issue& issue) {
        return issue.kind == IssueKind::TieWithoutPrevious;
    });
}

// Playback joins exactly the chains read as they sound: every note it strikes
// heads a chain, and sounds as long as the chain is written (no grace notes
// here to shorten it).
void checkPlaybackJoinsTheChains(const Song& song) {
    for (const SoundingNote& sounding : soundingNotes(song)) {
        const Staff& staff = song.track(sounding.track).staff(sounding.staff);
        const TieChains chains(song, staff, sounding.voice, TieReading::Sounding);
        const TiePlace at = place(sounding.measure, sounding.beat, sounding.note);
        CHECK_FALSE(chains.previous(at).has_value());
        CHECK(chains.lengthFrom(at) == sounding.length);
    }
}

} // namespace

TEST_CASE("Tie chain: a tie continues the same key, on the same string", "[core][tie-chain]") {
    CHECK(continuesTie(note("C4"), note("C4")));
    CHECK(continuesTie(note("B#3"), note("C4"))); // the key, not the spelling
    CHECK_FALSE(continuesTie(note("C4"), note("D4")));

    const Song guitar = song("electric-guitar", 1);
    const Staff& staff = guitar.track(0).staff(0);
    const Note onB = staff.frettedNote(2, 1); // C4 on the B string
    const Note onG = staff.frettedNote(3, 5); // C4 on the G string
    REQUIRE(onB.pitch.midiNumber() == onG.pitch.midiNumber());
    CHECK(continuesTie(onB, onB));
    CHECK_FALSE(continuesTie(onB, onG));
    CHECK(continuesTie(onB, note("C4"))); // a note with no string takes either
    CHECK(continuesTie(note("C4"), onG));

    // The first note of the beat before that it continues.
    const Beat before{.duration = kQuarter, .notes = {note("E4"), onG, onB}};
    CHECK(tiedNoteIn(before, onB) == std::size_t{2});
    CHECK(tiedNoteIn(before, note("C4")) == std::size_t{1});
    CHECK_FALSE(tiedNoteIn(before, note("G4")).has_value());
}

TEST_CASE("Tie chain: a tie crosses the barline only after a voice that fills its measure",
          "[core][tie-chain]") {
    Song held = song("flute", 3);
    beatsOf(held, 1) = {Beat{.duration = kWhole, .notes = {note("C5", true)}}};

    SECTION("a full measure before: the tie continues its last note") {
        beatsOf(held, 0) = {Beat{.duration = kWhole, .notes = {note("C5")}}};
        CHECK(chainsOf(held).previous(place(1, 0)) == place(0, 0));
        CHECK(chainsOf(held).next(place(0, 0)) == place(1, 0));
        CHECK(chainsOf(held).beatBefore(1, 0) == &beatsOf(held, 0).back());
        CHECK_FALSE(hasOrphanTie(held));
    }
    SECTION("a short measure before: the note is struck again") {
        beatsOf(held, 0) = {Beat{.duration = kHalf, .notes = {note("C5")}}};
        CHECK_FALSE(chainsOf(held).previous(place(1, 0)).has_value());
        CHECK_FALSE(chainsOf(held).next(place(0, 0)).has_value());
        CHECK(chainsOf(held).beatBefore(1, 0) == nullptr);
        CHECK(hasOrphanTie(held));
    }
    SECTION("an overfull measure before") {
        beatsOf(held, 0) = {Beat{.duration = kWhole, .notes = {note("D5")}},
                            Beat{.duration = kQuarter, .notes = {note("C5")}}};
        CHECK_FALSE(chainsOf(held).previous(place(1, 0)).has_value());
    }
    SECTION("a measure rest between") {
        beatsOf(held, 0) = {Beat{.duration = kWhole, .notes = {note("C5")}}};
        beatsOf(held, 2) = std::exchange(beatsOf(held, 1), {});
        CHECK_FALSE(chainsOf(held).previous(place(2, 0)).has_value());
        CHECK(chainsOf(held).beatAfter(0, 0) == nullptr);
    }
    checkPlaybackJoinsTheChains(held);
}

TEST_CASE("Tie chain: its head, the notes tied on and how long it is written",
          "[core][tie-chain]") {
    Song held = song("piano", 3);
    // C4 and E4 struck on the last beat of measure 1; C4 held through measure
    // 2 and into measure 3, where G4 joins it; C4 struck again after.
    beatsOf(held, 0) = {Beat{.duration = kHalf}, Beat{.duration = kQuarter},
                        Beat{.duration = kQuarter, .notes = {note("C4"), note("E4")}}};
    beatsOf(held, 1) = {Beat{.duration = kWhole, .notes = {note("C4", true)}}};
    beatsOf(held, 2) = {Beat{.duration = kQuarter, .notes = {note("G4"), note("C4", true)}},
                        Beat{.duration = kQuarter, .notes = {note("C4")}}, Beat{.duration = kHalf}};
    const TieChains chains = chainsOf(held);

    CHECK(chains.head(place(2, 0, 1)) == place(0, 2, 0));
    CHECK(chains.head(place(0, 2, 0)) == place(0, 2, 0));
    CHECK(chains.from(place(0, 2, 0)) ==
          std::vector<TiePlace>{place(0, 2, 0), place(1, 0, 0), place(2, 0, 1)});
    CHECK(chains.from(place(1, 0, 0)) == std::vector<TiePlace>{place(1, 0, 0), place(2, 0, 1)});
    CHECK(chains.lengthFrom(place(0, 2, 0)) == Fraction(3, 2));
    CHECK(chains.lengthFrom(place(2, 0, 1)) == Fraction(1, 4));
    // E4 and G4 are chains of one note; nothing ties into C4 struck again.
    CHECK(chains.from(place(0, 2, 1)) == std::vector<TiePlace>{place(0, 2, 1)});
    CHECK(chains.head(place(2, 0, 0)) == place(2, 0, 0));
    CHECK_FALSE(chains.next(place(2, 0, 1)).has_value());
    // No note: no chain.
    CHECK(chains.noteAt(place(0, 0)) == nullptr);
    CHECK(chains.from(place(0, 0)).empty());
    CHECK(chains.lengthFrom(place(9, 0)) == Fraction(0));
    checkPlaybackJoinsTheChains(held);
}

TEST_CASE("Tie chain: a tie to another key continues nothing", "[core][tie-chain]") {
    Song held = song("piano", 1);
    beatsOf(held, 0) = {Beat{.duration = kHalf, .notes = {note("C4")}},
                        Beat{.duration = kHalf, .notes = {note("D4", true)}}};
    CHECK_FALSE(chainsOf(held).previous(place(0, 1)).has_value());
    CHECK(hasOrphanTie(held));
    CHECK(soundingNotes(held).size() == 2); // struck again
    checkPlaybackJoinsTheChains(held);
}

TEST_CASE("Tie chain: a measure repeat ends a written chain and holds a sounding one",
          "[core][tie-chain]") {
    // C5 held for a measure, repeated, then tied on from the repeat.
    Song held = song("flute", 3);
    beatsOf(held, 0) = {Beat{.duration = kWhole, .notes = {note("C5")}}};
    held.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;
    beatsOf(held, 2) = {Beat{.duration = kWhole, .notes = {note("C5", true)}}};

    const TieChains written = chainsOf(held);
    CHECK(written.noteAt(place(1, 0)) == nullptr);
    CHECK_FALSE(written.previous(place(2, 0)).has_value());
    CHECK(written.head(place(2, 0)) == place(2, 0));

    const TieChains sounding = chainsOf(held, TieReading::Sounding);
    CHECK(sounding.noteAt(place(1, 0)) == &beatsOf(held, 0).front().notes.front());
    CHECK(sounding.previous(place(2, 0)) == place(1, 0));
    CHECK(sounding.head(place(2, 0)) == place(1, 0));
    CHECK(sounding.lengthFrom(place(1, 0)) == Fraction(2));
    checkPlaybackJoinsTheChains(held);
}

TEST_CASE("Tie chain: validation accepts a tie that playback joins after a measure repeat",
          "[core][tie-chain][validation]") {
    Song held = song("flute", 3);
    beatsOf(held, 0) = {Beat{.duration = kWhole, .notes = {note("C5")}}};
    held.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;
    beatsOf(held, 2) = {Beat{.duration = kWhole, .notes = {note("C5", true)}}};

    const std::vector<SoundingNote> notes = soundingNotes(held);
    REQUIRE(notes.size() == 2); // measure 1, then the repeat held into measure 3
    CHECK(notes[1].length == Fraction(2));
    CHECK_FALSE(hasOrphanTie(held));
}

TEST_CASE("Tie chain: moving a note to another string stops where playback strikes it again",
          "[core][tie-chain][string]") {
    // E3 on the A string, alone in a short measure, then tied on: playback
    // strikes it again, so moving the second leaves the first where it is.
    Song guitar = song("electric-guitar", 2);
    const Note e3 = guitar.track(0).staff(0).frettedNote(5, 7);
    beatsOf(guitar, 0) = {Beat{.duration = kQuarter, .notes = {e3}}};
    beatsOf(guitar, 1) = {Beat{.duration = kWhole, .notes = {tiedOn(e3)}}};
    REQUIRE(soundingNotes(guitar).size() == 2);
    const Caret caret{.measure = 1, .beat = 0, .string = 5};

    const auto stringsAfter = [&guitar](Entry entry) {
        Document doc{Song(guitar)};
        REQUIRE(entry.command != nullptr);
        doc.execute(std::move(entry.command));
        const Staff& staff = doc.song().track(0).staff(0);
        return std::array<int, 2>{staff.measure(0).voices[0].beats[0].notes[0].position->string,
                                  staff.measure(1).voices[0].beats[0].notes[0].position->string};
    };
    CHECK(stringsAfter(moveToString(guitar, caret, CaretMove::StringDown)) ==
          std::array<int, 2>{5, 6});
    CHECK(stringsAfter(shiftNoteString(guitar, caret, 1)) == std::array<int, 2>{5, 6});
}

TEST_CASE("Tie chain: a dynamic follows a tie only where playback joins it",
          "[core][tie-chain][dynamics]") {
    // C5 struck, a measure rest, C5 written tied: playback strikes it again,
    // so it keeps the dynamic it was written with.
    Song held = song("flute", 4);
    beatsOf(held, 0) = {Beat{.duration = kWhole, .notes = {note("C5")}}};
    beatsOf(held, 2) = {Beat{.duration = kWhole, .notes = {note("C5", true)}}};
    Note soft = note("D5");
    soft.effects.dynamic = Dynamic::P;
    beatsOf(held, 3) = {Beat{.duration = kWhole, .notes = {soft}}};

    Entry entry = setDynamic(held, Caret{}, Dynamic::F);
    REQUIRE(entry.command != nullptr);
    Document doc{Song(held)};
    doc.execute(std::move(entry.command));
    const Staff& staff = doc.song().track(0).staff(0);
    CHECK(staff.measure(0).voices[0].beats[0].notes[0].effects.dynamic == Dynamic::F);
    CHECK(staff.measure(2).voices[0].beats[0].notes[0].effects.dynamic == Dynamic::MF);
}

TEST_CASE("Tie chain: measures and chords put into a held note, or taken out of it, leave no "
          "note tied to nothing",
          "[core][tie-chain]") {
    // C5, loud, held over four measures, the last one followed by D5.
    Song held = song("piano", 4);
    Note loud = note("C5");
    loud.effects.dynamic = Dynamic::FF;
    beatsOf(held, 0) = {Beat{.duration = kWhole, .notes = {loud}}};
    beatsOf(held, 1) = {Beat{.duration = kHalf, .notes = {note("C5", true)}},
                        Beat{.duration = kHalf, .notes = {note("C5", true)}}};
    beatsOf(held, 2) = {Beat{.duration = kWhole, .notes = {note("C5", true)}}};
    beatsOf(held, 3) = {Beat{.duration = kHalf, .notes = {note("C5", true)}},
                        Beat{.duration = kHalf, .notes = {note("D5")}}};
    REQUIRE_FALSE(hasOrphanTie(held));
    Document doc{Song(held)};
    const auto run = [&](std::unique_ptr<Command> edit) {
        REQUIRE(edit != nullptr);
        doc.execute(std::move(edit));
        CHECK_FALSE(hasOrphanTie(doc.song()));
    };
    const auto at = [&](std::size_t measure, std::size_t beat = 0) {
        return doc.song().track(0).staff(0).measure(measure).voices[0].beats.at(beat).notes[0];
    };
    const auto undone = [&] {
        doc.undo();
        return doc.song() == held;
    };

    SECTION("empty measures before a note held on: it is struck, as loud") {
        run(insertMeasures(doc.song(), 2, 3));
        CHECK(doc.undoName() == "Insert measures");
        CHECK(at(5) == loud);
        CHECK(at(6).effects.tiedFromPrevious);
        CHECK(undone());
        run(insertMeasures(doc.song(), 4, 1)); // at the end nothing is held
        CHECK(undone());
    }
    SECTION("the measure a held note starts in taken out: the next one is struck") {
        run(removeMeasures(doc.song(), 0, 1));
        CHECK(doc.undoName() == "Remove measures");
        CHECK(at(0) == loud);
        CHECK(at(0, 1).effects.tiedFromPrevious);
        CHECK(undone());
    }
    SECTION("one in the middle taken out: the note is held over what is left") {
        run(removeMeasures(doc.song(), 1, 2));
        CHECK(at(1).effects.tiedFromPrevious);
        CHECK(undone());
    }
    SECTION("a copy of the measures starts by striking it, unless it lands after the note") {
        const MeasureClip clip = copyMeasures(doc.song(), 1, 1);
        run(makePaste(doc.song(), clip, 0, 0, PasteMode::Insert));
        CHECK_FALSE(at(0).effects.tiedFromPrevious);
        CHECK(at(0, 1).effects.tiedFromPrevious);
        CHECK(at(1) == loud);
        CHECK(undone());
        run(makePaste(doc.song(), clip, 3, 0, PasteMode::Insert));
        CHECK(at(3).effects.tiedFromPrevious);
        CHECK(at(4).effects.tiedFromPrevious);
        CHECK(undone());
        // Written over the last measure, after the D5 of another copy.
        run(makePaste(doc.song(), copyMeasures(doc.song(), 3, 1), 1, 0, PasteMode::Replace));
        CHECK(at(1).effects.tiedFromPrevious);
        CHECK(at(2) == loud);
        CHECK(undone());
    }
    SECTION("measures repeated: each copy strikes it when the one before ends on another") {
        MeasureBatchPlan plan = planRepeatSelectionMeasures(doc.song(), 3, 3, 2);
        run(std::move(plan.command));
        CHECK(at(3).effects.tiedFromPrevious);
        CHECK(at(4) == loud);
        CHECK(at(5) == loud);
        CHECK(undone());
        // One in the middle ends on the note it was held to: it goes on.
        plan = planRepeatSelectionMeasures(doc.song(), 1, 1, 2);
        run(std::move(plan.command));
        CHECK(doc.song().measureCount() == 6);
        for (std::size_t measure = 1; measure < 6; ++measure) {
            CHECK(at(measure).effects.tiedFromPrevious);
        }
        CHECK(undone());
    }
    SECTION("after a measure repeat: held from the music it repeats") {
        Measure sign;
        sign.repeat = MeasureRepeat::One;
        run(std::make_unique<ReplaceMeasure>(0, 0, 1, sign));
        held = doc.song();
        run(insertMeasures(doc.song(), 2, 1));
        CHECK(at(3) == loud);
        CHECK(undone());
        run(makePaste(doc.song(), copyMeasures(doc.song(), 2, 1), 2, 0, PasteMode::Replace));
        CHECK(at(2).effects.tiedFromPrevious);
        CHECK(doc.song() == held);
    }
    SECTION("before a measure repeat: what is held from the music it repeats is struck") {
        Measure sign;
        sign.repeat = MeasureRepeat::One;
        run(std::make_unique<ReplaceMeasure>(0, 0, 1, sign));
        held = doc.song();
        run(insertMeasures(doc.song(), 1, 1)); // the sign repeats an empty measure now
        CHECK(at(3) == loud);
        CHECK(undone());
        run(removeMeasures(doc.song(), 0, 1)); // and now nothing
        CHECK(at(1) == loud);
        CHECK(undone());
        // Another note over the music repeated.
        Measure other;
        other.voices[0].beats = {Beat{.duration = kWhole, .notes = {note("E5")}}};
        Song from = held;
        from.track(0).staff(0).measure(0) = other;
        run(makePaste(doc.song(), copyMeasures(from, 0, 1), 0, 0, PasteMode::Replace));
        CHECK(at(2) == loud);
        CHECK(undone());
        // A copy that starts with the sign, after a measure that ends on D5.
        doc.execute(makePaste(doc.song(), copyMeasures(doc.song(), 1, 2), 4, 0, PasteMode::Insert));
        CHECK_FALSE(at(5).effects.tiedFromPrevious);
        CHECK(undone());
    }
    SECTION("a note put between: the rest of it is struck, unless it goes on from the note") {
        const Caret middle{.measure = 1, .beat = 1};
        const auto insert = [&](Step step) {
            doc.execute(enterPitch(doc.song(), middle, step, kQuarter, PitchMode::Replace,
                                   TypingMode::Insert)
                            .command);
        };
        insert(Step::E);
        CHECK(at(1, 2) == loud);
        CHECK(undone());
        insert(Step::C);
        CHECK_FALSE(at(1, 1).effects.tiedFromPrevious);
        CHECK(at(1, 2).effects.tiedFromPrevious);
        CHECK(undone());
    }
    SECTION("a chord written in its place or before it: the rest of it is struck") {
        ChordWriteRequest chord{
            .duration = kHalf, .pitches = {Pitch::parse("E4").value(), Pitch::parse("G4").value()}};
        const Caret head{.measure = 1, .beat = 1};
        ChordWriteResult over = writeChordNotes(doc.song(), head, chord);
        REQUIRE(over.preview.valid);
        run(std::move(over.entry.command));
        CHECK(at(2) == loud);
        CHECK(at(3).effects.tiedFromPrevious);
        CHECK(undone());
        chord.placement = ChordWritePlacement::Insert;
        chord.allowMeasureOverflow = true;
        ChordWriteResult before = writeChordNotes(doc.song(), head, chord);
        REQUIRE(before.preview.valid);
        doc.execute(std::move(before.entry.command));
        CHECK(at(1, 2) == loud);
        CHECK(undone());
    }
}

TEST_CASE("Tie chain: transposing part of a held note strikes what it cuts",
          "[core][tie-chain][transpose]") {
    using Measures = std::vector<std::size_t>;
    Song held = heldOnGuitar(4);
    const auto after = [&held](std::size_t first, std::size_t count, int semitones = 2) {
        Document doc{Song(held)};
        doc.execute(
            makeTranspose(doc.song(), {.semitones = semitones, .first = first, .count = count}));
        Song moved = doc.song();
        CHECK_FALSE(hasOrphanTie(moved));
        CHECK(tiedMeasures(moved, 0) == tiedMeasures(moved, 1));
        doc.undo();
        CHECK(doc.undoCount() == 0);
        CHECK(doc.song() == held);
        return moved;
    };
    const Song middle = after(1, 1);
    CHECK(tiedMeasures(middle) == Measures{3});
    CHECK(middle.track(0).staff(0).measure(1).voices[1].beats[0].notes[0].effects.dynamic ==
          Dynamic::FF);
    CHECK(tiedMeasures(after(0, 1)) == Measures{2, 3});
    CHECK(tiedMeasures(after(2, 2)) == Measures{1, 3});
    CHECK(tiedMeasures(after(0, 4)) == Measures{1, 2, 3});

    // Over a measure repeat after the measures moved, and at their start.
    Measure sign;
    sign.repeat = MeasureRepeat::One;
    held.track(0).staff(0).measure(1) = sign;
    CHECK(tiedMeasures(after(0, 1)) == Measures{3});
    CHECK(tiedMeasures(after(1, 3)) == Measures{3});

    // A harmonic held to a fret without a node is a plain note there.
    held = heldOnGuitar(2);
    Note& twelfth = beatsOf(held, 0)[0].notes[0];
    twelfth = held.track(0).staff(0).frettedNote(1, 12);
    twelfth.effects.harmonic = {.kind = HarmonicKind::Natural, .fretTenths = 120};
    beatsOf(held, 1)[0].notes[0] = tiedOn(held.track(0).staff(0).frettedNote(1, 12));
    const Song moved = after(1, 1, 1);
    const Note& struck = moved.track(0).staff(0).measure(1).voices[0].beats[0].notes[0];
    CHECK(struck.position->fret == 13);
    CHECK(struck.effects.harmonic == Harmonic{});

    // Inside the passage, where another note has the string the first one goes to.
    held = song("electric-guitar", 2);
    const Staff& staff = std::as_const(held).track(0).staff(0);
    const Note g3 = staff.frettedNote(3, 0);
    Note loud = g3;
    loud.effects.dynamic = Dynamic::FF;
    const std::vector<Note> chord{tiedOn(g3), staff.frettedNote(4, 4)};
    for (std::size_t v = 0; v < 2; ++v) {
        beatsOf(held, 0, v) = {Beat{.duration = kHalf, .notes = {loud}},
                               Beat{.duration = kHalf, .notes = chord}};
        beatsOf(held, 1, v) = {Beat{.duration = kWhole, .notes = chord}};
    }
    REQUIRE_FALSE(hasOrphanTie(held));
    const Song inside = after(0, 2, -2);
    const Note& parted = inside.track(0).staff(0).measure(0).voices[0].beats[1].notes[0];
    CHECK(parted.position == FretPosition{.string = 5, .fret = 8});
    CHECK(parted.effects.dynamic == Dynamic::FF);
    CHECK(tiedMeasures(inside) == Measures{1}); // it stays on that string
    // And over a barline.
    for (std::size_t v = 0; v < 2; ++v) {
        beatsOf(held, 0, v) = {Beat{.duration = kWhole, .notes = {loud}}};
    }
    CHECK(tiedMeasures(after(0, 2, -2)).empty());
}

TEST_CASE("Tie chain: retuning part of a held note strikes what it cuts",
          "[core][tie-chain][retune]") {
    using Measures = std::vector<std::size_t>;
    const Tuning lower = Tuning::preset("guitar-half-step-down").value();
    Song held = heldOnGuitar(5);
    const auto checked = [&held](std::unique_ptr<Command> edit) {
        REQUIRE(edit != nullptr);
        Document doc{Song(held)};
        doc.execute(std::move(edit));
        Song after = doc.song();
        CHECK_FALSE(hasOrphanTie(after));
        CHECK(tiedMeasures(after, 0) == tiedMeasures(after, 1));
        doc.undo();
        CHECK(doc.undoCount() == 0);
        CHECK(doc.song() == held);
        return tiedMeasures(after);
    };
    // The strings change from the third measure on, the frets stay.
    CHECK(checked(makeTuningChange(held, {.measure = 2, .tuning = lower, .keep = Retune::Frets})) ==
          Measures{1, 3, 4});
    CHECK(checked(makeTuningChange(held, {.measure = 2, .tuning = lower})) == Measures{1, 2, 3, 4});

    // And from there up to the next change, or from the start up to it.
    held.track(0).staff(0).measure(3).tuning = SharedOptional<Tuning>(Tuning::standardGuitar());
    REQUIRE_FALSE(hasOrphanTie(held));
    CHECK(checked(makeTuningChange(held, {.measure = 1, .tuning = lower, .keep = Retune::Frets})) ==
          Measures{2, 4});
    CHECK(checked(makeRetune(held, {.tuning = lower, .keep = Retune::Frets})) == Measures{1, 2, 4});

    // Keeping the pitches cuts one that has to go to another string.
    Song raised = song("electric-guitar", 2);
    const Note open = raised.track(0).staff(0).frettedNote(2, 0);
    beatsOf(raised, 0) = {Beat{.duration = kWhole, .notes = {open}}};
    beatsOf(raised, 1) = {Beat{.duration = kWhole, .notes = {tiedOn(open)}}};
    held = raised;
    const Tuning higher = Tuning::parse("E2 A2 D3 G3 C4 E4").value();
    CHECK(checked(makeTuningChange(held, {.measure = 1, .tuning = higher})).empty());

    // Also inside a measure, where another note has the string the first one goes to.
    const Staff& staff = std::as_const(held).track(0).staff(0);
    const Note g3 = staff.frettedNote(3, 0);
    const std::vector<Beat> parted{
        Beat{.duration = kHalf, .notes = {g3}},
        Beat{.duration = kHalf, .notes = {tiedOn(g3), staff.frettedNote(4, 4)}}};
    beatsOf(held, 0) = parted;
    beatsOf(held, 1) = parted;
    REQUIRE_FALSE(hasOrphanTie(held));
    const Tuning third = Tuning::parse("E2 A2 D3 A3 B3 E4").value();
    CHECK(checked(makeTuningChange(held, {.measure = 1, .tuning = third})).empty());
    CHECK(checked(makeRetune(held, {.tuning = third})).empty());
}

TEST_CASE("Tie chain: a measure written over a held note strikes what comes after it",
          "[core][tie-chain][write]") {
    using Measures = std::vector<std::size_t>;
    Song held = heldOnGuitar(4);
    const Staff& staff = std::as_const(held).track(0).staff(0);
    const auto after = [&held](std::size_t measure, Measure content) {
        Document doc{Song(held)};
        doc.execute(replaceWrittenMeasure(doc.song(), 0, 0, measure, std::move(content)));
        Song written = doc.song();
        doc.undo();
        CHECK(doc.undoCount() == 0);
        CHECK(doc.song() == held);
        return written;
    };
    Measure other;
    other.voices[0].beats = {Beat{.duration = kWhole, .notes = {staff.frettedNote(1, 7)}}};
    other.voices[1].beats = other.voices[0].beats;
    const Song first = after(0, other);
    CHECK_FALSE(hasOrphanTie(first));
    CHECK(tiedMeasures(first) == Measures{2, 3});
    CHECK(tiedMeasures(first, 1) == Measures{2, 3});

    // A tie written is kept, even one with nothing to go on from.
    Measure tied = other;
    tied.voices[0].beats[0].notes[0].effects.tiedFromPrevious = true;
    CHECK(tiedMeasures(after(1, tied)) == Measures{1, 3});

    // The same music again cuts nothing.
    Measure same = staff.measure(1);
    same.voices[2].beats = {Beat{.duration = kWhole}};
    CHECK(tiedMeasures(after(1, same)) == Measures{1, 2, 3});

    // Over a measure repeat.
    Measure sign;
    sign.repeat = MeasureRepeat::One;
    held.track(0).staff(0).measure(1) = sign;
    CHECK(tiedMeasures(after(0, other)) == Measures{3});

    // A tuning written before a held note parts it from the one tied to it,
    // where another note has the string the first one goes to.
    held = song("electric-guitar", 2);
    const Staff& strings = std::as_const(held).track(0).staff(0);
    const Note g3 = strings.frettedNote(3, 0);
    beatsOf(held, 1) = {Beat{.duration = kHalf, .notes = {g3}},
                        Beat{.duration = kHalf, .notes = {tiedOn(g3), strings.frettedNote(4, 4)}}};
    REQUIRE_FALSE(hasOrphanTie(held));
    Measure tuned;
    tuned.tuning = SharedOptional<Tuning>(Tuning::parse("E2 A2 D3 A3 B3 E4").value());
    CHECK_FALSE(hasOrphanTie(after(0, tuned)));
}

TEST_CASE("Tie chain: clearing a voice strikes what was held from it",
          "[core][tie-chain][voices]") {
    using Measures = std::vector<std::size_t>;
    // Voice 1 holds A4, voice 2 B4.
    Song held = heldOnGuitar(4);
    const Note b4 = held.track(0).staff(0).frettedNote(1, 7);
    for (std::size_t m = 0; m < 4; ++m) {
        beatsOf(held, m, 1)[0].notes[0] = m == 0 ? b4 : tiedOn(b4);
    }
    const Caret caret{.measure = 1};
    const auto after = [&held](Entry entry) {
        REQUIRE(entry.command != nullptr);
        Document doc{Song(held)};
        doc.execute(std::move(entry.command));
        Song edited = doc.song();
        CHECK_FALSE(hasOrphanTie(edited));
        doc.undo();
        CHECK(doc.undoCount() == 0);
        CHECK(doc.song() == held);
        return edited;
    };
    const Song cleared = after(clearVoice(held, caret));
    CHECK(tiedMeasures(cleared, 0) == Measures{3});
    CHECK(tiedMeasures(cleared, 1) == Measures{1, 2, 3});

    // Over a measure repeat, to the note held from the voice repeated.
    Measure sign;
    sign.repeat = MeasureRepeat::One;
    held.track(0).staff(0).measure(2) = sign;
    CHECK(tiedMeasures(after(clearVoice(held, caret)), 0).empty());
}

TEST_CASE("Tie chain: voices swapped or moved a measure at a time keep their ties",
          "[core][tie-chain][voices]") {
    using Measures = std::vector<std::size_t>;
    // Voice 1 holds A4, voice 2 B4.
    Song held = heldOnGuitar(3);
    const Note b4 = held.track(0).staff(0).frettedNote(1, 7);
    for (std::size_t m = 0; m < 3; ++m) {
        beatsOf(held, m, 1)[0].notes[0] = m == 0 ? b4 : tiedOn(b4);
    }
    Document doc{Song(held)};
    const auto throughTheSong = [&doc](std::size_t from, std::size_t to, bool swap) {
        for (std::size_t m = 0; m < 3; ++m) {
            const Caret caret{.measure = m};
            Entry entry = swap ? swapVoices(doc.song(), caret, from, to)
                               : moveVoice(doc.song(), caret, from, to);
            REQUIRE(entry.command != nullptr);
            doc.execute(std::move(entry.command));
        }
        CHECK_FALSE(hasOrphanTie(doc.song()));
        CHECK(tiedMeasures(doc.song(), to) == Measures{1, 2});
        CHECK(tiedMeasures(doc.song(), 1) == Measures{1, 2});
    };
    throughTheSong(0, 1, true);
    throughTheSong(0, 1, true);
    CHECK(doc.song() == held); // swapped back
    throughTheSong(0, 2, false);
    CHECK(tiedMeasures(doc.song(), 0).empty());
}

TEST_CASE("Tie chain: a measure repeat over a held note strikes what comes after it",
          "[core][tie-chain][simile]") {
    using Measures = std::vector<std::size_t>;
    // B4, then A4 held over four measures.
    Song held = heldOnGuitar(5);
    const Note b4 = held.track(0).staff(0).frettedNote(1, 7);
    for (std::size_t v = 0; v < 2; ++v) {
        beatsOf(held, 0, v)[0].notes[0] = b4;
        beatsOf(held, 1, v)[0].notes[0].effects.tiedFromPrevious = false;
    }
    const auto after = [&held](std::size_t measure, std::size_t measures) {
        Entry entry = setMeasureRepeat(held, Caret{.measure = measure}, measures);
        REQUIRE(entry.command != nullptr);
        Document doc{Song(held)};
        doc.execute(std::move(entry.command));
        Song edited = doc.song();
        CHECK_FALSE(hasOrphanTie(edited));
        CHECK(tiedMeasures(edited, 0) == tiedMeasures(edited, 1));
        doc.undo();
        CHECK(doc.undoCount() == 0);
        CHECK(doc.song() == held);
        return edited;
    };
    CHECK(tiedMeasures(after(1, 1)) == Measures{3, 4});
    CHECK(tiedMeasures(after(2, 1)) == Measures{3, 4}); // it repeats the note held
    CHECK(tiedMeasures(after(2, 2)) == Measures{4});

    // Before another sign, and in the place of half of a two-measure repeat,
    // whose other half is written out.
    held = after(2, 1);
    CHECK(tiedMeasures(after(1, 1)) == Measures{4});
    held = after(2, 0);
    held = after(2, 2);
    CHECK(tiedMeasures(after(2, 1)) == Measures{4});
}

TEST_CASE("Tie chain: pasting a held note strikes it where it finds another string",
          "[core][tie-chain][clipboard]") {
    Song held = song("electric-guitar", 4);
    const Note b3 = held.track(0).staff(0).frettedNote(2, 0);
    Note loud = b3;
    loud.effects.dynamic = Dynamic::FF;
    beatsOf(held, 0) = {Beat{.duration = kWhole, .notes = {loud}}};
    beatsOf(held, 1) = {Beat{.duration = kWhole, .notes = {tiedOn(b3)}}};
    held.track(0).staff(0).measure(3).tuning =
        SharedOptional<Tuning>(Tuning::parse("E2 A2 D3 G3 C4 E4").value());
    Document doc{Song(held)};
    doc.execute(makePaste(doc.song(), copyMeasures(doc.song(), 0, 2), 2));
    CHECK_FALSE(hasOrphanTie(doc.song()));
    CHECK(tiedMeasures(doc.song()) == std::vector<std::size_t>{1});
    const Note& struck = doc.song().track(0).staff(0).measure(3).voices[0].beats[0].notes[0];
    CHECK(struck.position == FretPosition{.string = 3, .fret = 4});
    CHECK(struck.effects.dynamic == Dynamic::FF); // as the note it was held from
    doc.undo();
    CHECK(doc.song() == held);

    // Also inside a measure, where another note has the string the first one goes to.
    held = song("electric-guitar", 2);
    const Staff& staff = std::as_const(held).track(0).staff(0);
    loud = staff.frettedNote(3, 0);
    const Note tied = tiedOn(loud);
    loud.effects.dynamic = Dynamic::FF;
    beatsOf(held, 0) = {Beat{.duration = kHalf, .notes = {loud}},
                        Beat{.duration = kHalf, .notes = {tied, staff.frettedNote(4, 4)}}};
    held.track(0).staff(0).measure(1).tuning =
        SharedOptional<Tuning>(Tuning::parse("E2 A2 D3 A3 B3 E4").value());
    Document other{Song(held)};
    other.execute(makePaste(other.song(), copyMeasures(other.song(), 0, 1), 1));
    CHECK_FALSE(hasOrphanTie(other.song()));
    const Note& parted = other.song().track(0).staff(0).measure(1).voices[0].beats[1].notes[0];
    CHECK(parted.position == FretPosition{.string = 5, .fret = 10});
    CHECK(parted.effects.dynamic == Dynamic::FF);
    other.undo();
    CHECK(other.song() == held);
}
