// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kQuarter(NoteValue::Quarter);

/// An electric guitar in 4/4 over two measures. The first has a chord (fret 5
/// on string 2, fret 7 on string 3), fret 12 on string 1, then a rest; the
/// second starts with fret 6 on string 3.
Song guitarSong() {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats = {
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(2, 5), staff.frettedNote(3, 7)}},
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(1, 12)}},
        Beat{.duration = kQuarter}};
    staff.measure(1).voices[0].beats = {
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(3, 6)}}};
    return song;
}

/// A song of one track of `preset` whose first beat holds `notes`.
Song oneBeat(const char* preset, std::vector<Note> notes) {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    song.track(0).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = kQuarter, .notes = std::move(notes)}};
    return song;
}

Caret at(std::size_t measure, std::size_t beat, int string = 1) {
    return Caret{.measure = measure, .beat = beat, .string = string};
}

const std::vector<Note>& notesAt(const Song& song, std::size_t measure, std::size_t beat) {
    return song.track(0).staff(0).measure(measure).voices[0].beats.at(beat).notes;
}

const Note& onString(const Song& song, std::size_t measure, std::size_t beat, int string) {
    const auto& notes = notesAt(song, measure, beat);
    const auto found = std::ranges::find_if(notes, [string](const Note& note) {
        return note.position && note.position->string == string;
    });
    REQUIRE(found != notes.end());
    return *found;
}

Caret run(Document& doc, Entry entry) {
    REQUIRE(entry.command != nullptr);
    doc.execute(std::move(entry.command));
    return entry.caret;
}

} // namespace

TEST_CASE("Effects: a toggle on a fretted staff changes the caret's string only",
          "[core][entry][effects]") {
    Document doc(guitarSong());
    const Caret caret = at(0, 0, 3);
    CHECK(run(doc, toggleEffect(doc.song(), caret, NoteEffect::PalmMute)) == caret);
    CHECK(onString(doc.song(), 0, 0, 3).effects.palmMute);
    CHECK_FALSE(onString(doc.song(), 0, 0, 2).effects.palmMute);
    CHECK(doc.undoName() == "Change effect");

    // Again: off.
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::PalmMute));
    CHECK_FALSE(onString(doc.song(), 0, 0, 3).effects.palmMute);

    // A string without a note, a rest and the free slot change nothing.
    CHECK(toggleEffect(doc.song(), at(0, 0, 6), NoteEffect::PalmMute).command == nullptr);
    CHECK(toggleEffect(doc.song(), at(0, 2, 1), NoteEffect::PalmMute).command == nullptr);
    CHECK(toggleEffect(doc.song(), at(0, 3, 1), NoteEffect::PalmMute).command == nullptr);
}

TEST_CASE("Effects: without strings every note of the beat, on when any lacks it",
          "[core][entry][effects]") {
    Note low{.pitch = Pitch::fromMidi(60)};
    Note high{.pitch = Pitch::fromMidi(64)};
    high.effects.staccato = true;
    Document doc(oneBeat("piano", {high, low}));
    run(doc, toggleEffect(doc.song(), at(0, 0), NoteEffect::Staccato));
    for (const Note& note : notesAt(doc.song(), 0, 0)) {
        CHECK(note.effects.staccato);
    }
    run(doc, toggleEffect(doc.song(), at(0, 0), NoteEffect::Staccato));
    for (const Note& note : notesAt(doc.song(), 0, 0)) {
        CHECK_FALSE(note.effects.staccato);
    }
}

TEST_CASE("Effects: each toggle sets the effect's usual form and clears it",
          "[core][entry][effects]") {
    // A note on string 1 before the fret 12, for the hammer-on to come from.
    Song song = guitarSong();
    Staff& staff = song.track(0).staff(0);
    Beat& first = staff.measure(0).voices[0].beats[0];
    first.notes.insert(first.notes.begin(), staff.frettedNote(1, 10));
    Document doc(std::move(song));
    const Caret caret = at(0, 1, 1); // fret 12 on string 1
    const auto effects = [&] {
        return onString(doc.song(), 0, 1, 1).effects;
    };

    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Bend));
    CHECK(effects().bend == BendCurve::bend(200)); // a full-step bend
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Slide));
    CHECK(effects().slideOut == SlideOut::Shift);
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Vibrato));
    CHECK(effects().vibrato == Vibrato::Slight);
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Harmonic));
    CHECK(effects().harmonic == Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 120});
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Accent));
    CHECK(effects().accent == Accent::Accent);
    for (const NoteEffect effect : {NoteEffect::Legato, NoteEffect::DeadNote, NoteEffect::LetRing,
                                    NoteEffect::Ghost, NoteEffect::Staccato, NoteEffect::Tenuto}) {
        run(doc, toggleEffect(doc.song(), caret, effect));
    }
    const NoteEffects on = effects();
    CHECK(on.legatoFromPrevious);
    CHECK(on.deadNote);
    CHECK(on.letRing);
    CHECK(on.ghost);
    CHECK(on.staccato);
    CHECK(on.tenuto); // with the staccato: portato (ADR-0088)

    for (const NoteEffect effect :
         {NoteEffect::Bend, NoteEffect::Slide, NoteEffect::Vibrato, NoteEffect::Harmonic,
          NoteEffect::Accent, NoteEffect::Legato, NoteEffect::DeadNote, NoteEffect::LetRing,
          NoteEffect::Ghost, NoteEffect::Staccato, NoteEffect::Tenuto}) {
        run(doc, toggleEffect(doc.song(), caret, effect));
    }
    CHECK(effects() == NoteEffects{});

    // Any slide off the note counts as a slide, and goes.
    Song slid = guitarSong();
    slid.track(0).staff(0).measure(0).voices[0].beats[1].notes[0].effects.slideOut =
        SlideOut::Downwards;
    Document other(std::move(slid));
    run(other, toggleEffect(other.song(), caret, NoteEffect::Slide));
    CHECK(onString(other.song(), 0, 1, 1).effects.slideOut == SlideOut::None);
}

TEST_CASE("Effects: a staccatissimo takes the place of a staccato, and back",
          "[core][entry][effects]") {
    // ADR-0094.
    Document doc(guitarSong());
    const Caret caret = at(0, 1, 1);
    const auto effects = [&] {
        return noteEffectsAt(doc.song(), caret);
    };
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Staccato));
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Tenuto));
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Staccatissimo));
    CHECK(effects().staccatissimo);
    CHECK_FALSE(effects().staccato);
    CHECK(effects().tenuto);
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Staccato));
    CHECK(effects().staccato);
    CHECK_FALSE(effects().staccatissimo);
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Staccatissimo));
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Staccatissimo));
    CHECK_FALSE(effects().staccato);
    CHECK_FALSE(effects().staccatissimo);
}

TEST_CASE("Effects: a natural harmonic needs strings and a node", "[core][entry][effects]") {
    const Song song = guitarSong();
    // Frets 5 and 7 are near nodes of the string; fret 6 is not.
    CHECK(toggleEffect(song, at(0, 0, 2), NoteEffect::Harmonic).command != nullptr);
    const Entry noNode = toggleEffect(song, at(1, 0, 3), NoteEffect::Harmonic);
    CHECK(noNode.command == nullptr);
    CHECK(noNode.refused == Refusal::NoNaturalHarmonic);
    const Song flute = oneBeat("flute", {Note{.pitch = Pitch::fromMidi(72)}});
    CHECK(toggleEffect(flute, at(0, 0), NoteEffect::Harmonic).refused == Refusal::NeedsStrings);
}

TEST_CASE("Effects: a natural harmonic follows the fret typed over its note",
          "[core][entry][effects]") {
    Document doc(guitarSong());
    const Caret caret = at(0, 1, 1);
    run(doc, toggleEffect(doc.song(), caret, NoteEffect::Harmonic));
    const auto harmonic = [&doc] {
        return onString(doc.song(), 0, 1, 1).effects.harmonic;
    };

    run(doc, enterFret(doc.song(), caret, 7, kQuarter, TypingMode::Overwrite));
    CHECK(harmonic() == Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 70});
    // Fret 6 has no node: the harmonic goes rather than point at another fret.
    run(doc, enterFret(doc.song(), caret, 6, kQuarter, TypingMode::Overwrite));
    CHECK(harmonic() == Harmonic{});
}

TEST_CASE("Effects: a hammer-on needs an earlier note on its string", "[core][entry][effects]") {
    const Song song = guitarSong();
    const Entry first = toggleEffect(song, at(0, 0, 3), NoteEffect::Legato);
    CHECK(first.command == nullptr);
    CHECK(first.refused == Refusal::NoNoteBefore);
    // Fret 6 on string 3 comes after the fret 7 of the first measure.
    CHECK(toggleEffect(song, at(1, 0, 3), NoteEffect::Legato).command != nullptr);
}

TEST_CASE("Effects: techniques of strings go on fretted staves only", "[core][entry][effects]") {
    constexpr std::array kOfStrings{NoteEffect::Legato, NoteEffect::PalmMute, NoteEffect::DeadNote,
                                    NoteEffect::Harmonic};
    for (int e = 0; e <= static_cast<int>(NoteEffect::Staccatissimo); ++e) {
        const auto effect = static_cast<NoteEffect>(e);
        CHECK(needsStrings(effect) == (std::ranges::find(kOfStrings, effect) != kOfStrings.end()));
    }

    // On a piano they do not go on; the others do.
    Note held{.pitch = Pitch::fromMidi(60)};
    held.effects.palmMute = true; // as a file may have it
    Document doc(oneBeat("piano", {held}));
    for (const NoteEffect effect :
         {NoteEffect::Legato, NoteEffect::DeadNote, NoteEffect::Harmonic}) {
        CHECK(toggleEffect(doc.song(), at(0, 0), effect).refused == Refusal::NeedsStrings);
    }
    run(doc, toggleEffect(doc.song(), at(0, 0), NoteEffect::Bend));
    CHECK_FALSE(notesAt(doc.song(), 0, 0).front().effects.bend.isEmpty());
    // One already there can still be taken off.
    run(doc, toggleEffect(doc.song(), at(0, 0), NoteEffect::PalmMute));
    CHECK_FALSE(notesAt(doc.song(), 0, 0).front().effects.palmMute);
    CHECK(toggleEffect(doc.song(), at(0, 0), NoteEffect::PalmMute).refused ==
          Refusal::NeedsStrings);
}

TEST_CASE("Effects: a tie takes the previous note on the string", "[core][entry][effects]") {
    Song song = guitarSong();
    Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats.back() =
        Beat{.duration = Duration(NoteValue::Half), .notes = {staff.frettedNote(3, 7)}};
    Document doc(std::move(song));

    // Fret 6 on string 3 after fret 7 on it, across the barline: tied, at fret 7.
    run(doc, toggleEffect(doc.song(), at(1, 0, 3), NoteEffect::Tie));
    const Note& tied = onString(doc.song(), 1, 0, 3);
    CHECK(tied.effects.tiedFromPrevious);
    CHECK(tied.position->fret == 7);
    CHECK(tied.pitch == staff.frettedNote(3, 7).pitch);
    // Off again keeps the fret it took.
    run(doc, toggleEffect(doc.song(), at(1, 0, 3), NoteEffect::Tie));
    CHECK_FALSE(onString(doc.song(), 1, 0, 3).effects.tiedFromPrevious);

    // Nothing to tie to: the first beat of the song, a string the previous beat
    // leaves silent.
    for (const Caret& first : {at(0, 0, 3), at(0, 1, 1)}) {
        const Entry nothing = toggleEffect(doc.song(), first, NoteEffect::Tie);
        CHECK(nothing.command == nullptr);
        CHECK(nothing.refused == Refusal::NoNoteToTie);
    }
}

TEST_CASE("Effects: tying a note keeps the notes tied on to it", "[core][entry][effects]") {
    // Fret 3 on string 6, then fret 5 held to the end of the second measure.
    const Duration half(NoteValue::Half);
    Song song = guitarSong();
    Staff& staff = song.track(0).staff(0);
    const Note tiedFifth = [&] {
        Note note = staff.frettedNote(6, 5);
        note.effects.tiedFromPrevious = true;
        return note;
    }();
    staff.measure(0).voices[0].beats = {
        Beat{.duration = half, .notes = {staff.frettedNote(6, 3)}},
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(6, 5)}},
        Beat{.duration = kQuarter, .notes = {tiedFifth}}};
    staff.measure(1).voices[0].beats = {Beat{.duration = half, .notes = {tiedFifth}},
                                        Beat{.duration = half, .notes = {tiedFifth}}};
    const int g = staff.frettedNote(6, 3).pitch.midiNumber();

    SECTION("in the measure and over the barline, as one step") {
        staff.measure(1).voices[0].beats[0].notes[0].effects.harmonic =
            harmonicAt(HarmonicKind::Natural, 5).value();
        const Song before = song;
        Document doc(song);
        run(doc, toggleEffect(doc.song(), at(0, 1, 6), NoteEffect::Tie));
        CHECK(validate(doc.song()).empty());
        for (const Caret& held : {at(0, 1), at(0, 2), at(1, 0), at(1, 1)}) {
            const Note& note = onString(doc.song(), held.measure, held.beat, 6);
            CHECK(note.effects.tiedFromPrevious);
            CHECK(note.position->fret == 3);
            CHECK(note.pitch.midiNumber() == g);
        }
        // A natural harmonic is touched at the new fret.
        CHECK(onString(doc.song(), 1, 0, 6).effects.harmonic ==
              harmonicAt(HarmonicKind::Natural, 3).value_or(Harmonic{}));
        doc.undo();
        CHECK(doc.song() == before);
    }
    SECTION("at the fret another tuning gives them") {
        staff.measure(1).tuning = SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));
        for (Beat& beat : staff.measure(1).voices[0].beats) {
            beat.notes[0].position->fret = 7;
        }
        Document doc(song);
        run(doc, toggleEffect(doc.song(), at(0, 1, 6), NoteEffect::Tie));
        CHECK(validate(doc.song()).empty());
        CHECK(onString(doc.song(), 0, 2, 6).position->fret == 3);
        CHECK(onString(doc.song(), 1, 0, 6).position->fret == 5);
        CHECK(onString(doc.song(), 1, 1, 6).pitch.midiNumber() == g);
    }
    SECTION("not where the string cannot play it") {
        staff.measure(1).tuning = SharedOptional<Tuning>(*Tuning::parse("A2 A2 D3 G3 B3 E4"));
        for (Beat& beat : staff.measure(1).voices[0].beats) {
            beat.notes[0].position->fret = 0;
        }
        const Entry refused = toggleEffect(song, at(0, 1, 6), NoteEffect::Tie);
        CHECK(refused.command == nullptr);
        CHECK(refused.refused == Refusal::NoString);
    }
}

TEST_CASE("Effects: a tie uses the effective tuning and a beat at the barline",
          "[core][entry][effects][integrity]") {
    Song song = guitarSong();
    Staff& staff = song.track(0).staff(0);
    staff.measure(1).tuning = SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));
    const Duration whole(NoteValue::Whole);
    staff.measure(0).voices[0].beats = {
        Beat{.duration = whole, .notes = {staff.frettedNote(6, 0)}}};
    staff.measure(1).voices[0].beats = {
        Beat{.duration = whole, .notes = {staff.frettedNoteAt(1, 6, 2)}}};
    const Caret caret = at(1, 0, 6);
    SECTION("same pitch under a new tuning") {
        Document doc(song);
        run(doc, toggleEffect(doc.song(), caret, NoteEffect::Tie));
        const Note& tied = onString(doc.song(), 1, 0, 6);
        CHECK(tied.position == FretPosition{.string = 6, .fret = 2});
        CHECK(tied.effects.tiedFromPrevious);
        CHECK(validate(doc.song()).empty());
        doc.undo();
        CHECK(doc.song() == song);
    }
    SECTION("the string cannot play that pitch under the new tuning") {
        staff.measure(1).tuning = SharedOptional<Tuning>(*Tuning::parse("F2 A2 D3 G3 B3 E4"));
        CHECK(toggleEffect(song, caret, NoteEffect::Tie).refused == Refusal::NoString);
    }
    SECTION("the previous beat stops short of the barline") {
        staff.measure(0).voices[0].beats[0].duration = kQuarter;
        CHECK(toggleEffect(song, caret, NoteEffect::Tie).refused == Refusal::NoNoteToTie);
    }
}

TEST_CASE("Effects: a tie without strings takes the previous single note",
          "[core][entry][effects]") {
    Song song = oneBeat("flute", {Note{.pitch = Pitch::fromMidi(72)}});
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(
        Beat{.duration = kQuarter, .notes = {Note{.pitch = Pitch::fromMidi(74)}}});
    Document doc(std::move(song));
    run(doc, toggleEffect(doc.song(), at(0, 1), NoteEffect::Tie));
    const Note& tied = notesAt(doc.song(), 0, 1).front();
    CHECK(tied.effects.tiedFromPrevious);
    CHECK(tied.pitch.midiNumber() == 72);
}

TEST_CASE("Effects: a tie does not replace a chord with copies of one note",
          "[core][entry][effects]") {
    const Note c{.pitch = Pitch::fromMidi(60)};
    const Note e{.pitch = Pitch::fromMidi(64)};
    Song song = oneBeat("piano", {c});
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(
        Beat{.duration = kQuarter, .notes = {c, e}});
    Document doc(song);

    Entry tied = toggleEffect(doc.song(), at(0, 1), NoteEffect::Tie);
    if (tied.command) {
        doc.execute(std::move(tied.command));
    }
    CHECK(doc.song() == song);
    CHECK(tied.refused == Refusal::NoNoteToTie);
    CHECK_FALSE(doc.canUndo());
}

TEST_CASE("Effects: a tie does not replace a drum hit with another drum",
          "[core][entry][effects]") {
    constexpr int kSnare = 38;
    constexpr int kBassDrum = 36;
    const auto pieces = drumPieces();
    const int snareLane =
        static_cast<int>(std::ranges::find(pieces, kSnare, &DrumPiece::key) - pieces.begin()) + 1;
    Song song = oneBeat("drum-kit", {Note{.pitch = Pitch::fromMidi(kBassDrum)}});
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(
        Beat{.duration = kQuarter, .notes = {Note{.pitch = Pitch::fromMidi(kSnare)}}});
    Document doc(song);

    Entry tied = toggleEffect(doc.song(), at(0, 1, snareLane), NoteEffect::Tie);
    if (tied.command) {
        doc.execute(std::move(tied.command));
    }
    CHECK(notesAt(doc.song(), 0, 1).front().pitch.midiNumber() == kSnare);
    CHECK(tied.refused == Refusal::NoNoteToTie);
    CHECK_FALSE(doc.canUndo());
}

TEST_CASE("Effects: on a drum staff the lane's hit only", "[core][entry][effects]") {
    constexpr int kSnare = 38;
    constexpr int kBassDrum = 36;
    Document doc(oneBeat("drum-kit", {Note{.pitch = Pitch::fromMidi(kSnare)},
                                      Note{.pitch = Pitch::fromMidi(kBassDrum)}}));
    const auto pieces = drumPieces();
    const int snareLane =
        static_cast<int>(std::ranges::find(pieces, kSnare, &DrumPiece::key) - pieces.begin()) + 1;
    run(doc, toggleEffect(doc.song(), at(0, 0, snareLane), NoteEffect::Accent));
    for (const Note& note : notesAt(doc.song(), 0, 0)) {
        CHECK((note.effects.accent == Accent::Accent) == (note.pitch.midiNumber() == kSnare));
    }
}

TEST_CASE("Effects: the caret has an effect when all its notes have it", "[core][entry][effects]") {
    Document doc(guitarSong());
    const Caret string3 = at(0, 0, 3);
    CHECK_FALSE(hasEffectAtCaret(doc.song(), string3, NoteEffect::PalmMute));
    run(doc, toggleEffect(doc.song(), string3, NoteEffect::PalmMute));
    CHECK(hasEffectAtCaret(doc.song(), string3, NoteEffect::PalmMute));
    CHECK_FALSE(hasEffectAtCaret(doc.song(), at(0, 0, 2), NoteEffect::PalmMute));
    CHECK_FALSE(hasEffectAtCaret(doc.song(), string3, NoteEffect::LetRing));
    // A rest, a string without a note and the free slot have no effects.
    CHECK_FALSE(hasEffectAtCaret(doc.song(), at(0, 2, 3), NoteEffect::PalmMute));
    CHECK_FALSE(hasEffectAtCaret(doc.song(), at(0, 1, 3), NoteEffect::PalmMute));
    CHECK_FALSE(hasEffectAtCaret(doc.song(), at(1, 1, 3), NoteEffect::PalmMute));

    // Without strings, every note of the beat must have it.
    Document piano(
        oneBeat("piano", {Note{.pitch = Pitch::fromMidi(60)}, Note{.pitch = Pitch::fromMidi(64)}}));
    const Caret caret = at(0, 0);
    run(piano, toggleEffect(piano.song(), caret, NoteEffect::Staccato));
    CHECK(hasEffectAtCaret(piano.song(), caret, NoteEffect::Staccato));
    Song half = piano.song();
    half.track(0).staff(0).measure(0).voices[0].beats[0].notes[1].effects.staccato = false;
    CHECK_FALSE(hasEffectAtCaret(half, caret, NoteEffect::Staccato));
}

TEST_CASE("Effects: a bend of any form on the caret's notes", "[core][entry][effects]") {
    Document doc(guitarSong());
    const Caret caret = at(0, 1, 1); // fret 12 on string 1
    CHECK(bendAtCaret(doc.song(), caret).isEmpty());

    CHECK(run(doc, setBend(doc.song(), caret, BendCurve::bendRelease(100))) == caret);
    CHECK(doc.undoName() == "Change bend");
    CHECK(onString(doc.song(), 0, 1, 1).effects.bend == BendCurve::bendRelease(100));
    CHECK(bendAtCaret(doc.song(), caret) == BendCurve::bendRelease(100));
    CHECK(hasEffectAtCaret(doc.song(), caret, NoteEffect::Bend));

    // The same bend again changes nothing; another replaces it, and none removes it.
    CHECK(setBend(doc.song(), caret, BendCurve::bendRelease(100)).command == nullptr);
    run(doc, setBend(doc.song(), caret, BendCurve::preBend(300)));
    CHECK(bendAtCaret(doc.song(), caret) == BendCurve::preBend(300));
    run(doc, setBend(doc.song(), caret, BendCurve{}));
    CHECK(onString(doc.song(), 0, 1, 1).effects == NoteEffects{});
    doc.undo();
    CHECK(bendAtCaret(doc.song(), caret) == BendCurve::preBend(300));

    // On a fretted staff only the caret's string; nothing on a rest, a string
    // without a note or the free slot.
    run(doc, setBend(doc.song(), at(0, 0, 3), BendCurve::bend(50)));
    CHECK(onString(doc.song(), 0, 0, 3).effects.bend == BendCurve::bend(50));
    CHECK(onString(doc.song(), 0, 0, 2).effects.bend.isEmpty());
    CHECK(bendAtCaret(doc.song(), at(0, 0, 2)).isEmpty());
    for (const Caret& nothing : {at(0, 2, 1), at(0, 1, 3), at(1, 1, 1)}) {
        CHECK(setBend(doc.song(), nothing, BendCurve::bend(200)).command == nullptr);
        CHECK(bendAtCaret(doc.song(), nothing).isEmpty());
    }

    // Without strings, every note of the beat; the caret reads the first's bend.
    Document piano(
        oneBeat("piano", {Note{.pitch = Pitch::fromMidi(60)}, Note{.pitch = Pitch::fromMidi(64)}}));
    run(piano, setBend(piano.song(), at(0, 0), BendCurve::bend(100)));
    for (const Note& note : notesAt(piano.song(), 0, 0)) {
        CHECK(note.effects.bend == BendCurve::bend(100));
    }
    CHECK(bendAtCaret(piano.song(), at(0, 0)) == BendCurve::bend(100));
}

TEST_CASE("Effects: strums, pick strokes and tremolo picking on the caret's beat",
          "[core][entry][effects]") {
    Document doc(guitarSong());
    const Caret chord = at(0, 0, 2); // frets 5 and 7
    CHECK(beatEffectsAt(doc.song(), chord) == BeatEffects{});

    BeatEffects strummed;
    strummed.strum = Strum::Down;
    strummed.tremoloPicking = NoteValue::Sixteenth;
    CHECK(run(doc, setBeatEffects(doc.song(), chord, strummed)) == chord);
    CHECK(doc.undoName() == "Change beat effects");
    const Beat& beat = doc.song().track(0).staff(0).measure(0).voices[0].beats[0];
    CHECK(beat.effects.strum == Strum::Down);
    CHECK(beat.effects.tremoloPicking == NoteValue::Sixteenth);
    CHECK(beatEffectsAt(doc.song(), chord) == strummed);
    // The same caret on another string reads the same beat.
    CHECK(beatEffectsAt(doc.song(), at(0, 0, 6)) == strummed);
    // Its notes keep their own effects.
    CHECK(onString(doc.song(), 0, 0, 2).effects == NoteEffects{});

    // The same effects again change nothing; others replace them.
    CHECK(setBeatEffects(doc.song(), chord, strummed).command == nullptr);
    BeatEffects picked;
    picked.pickStroke = PickStroke::Up;
    run(doc, setBeatEffects(doc.song(), chord, picked));
    CHECK(beatEffectsAt(doc.song(), chord) == picked);
    doc.undo();
    CHECK(beatEffectsAt(doc.song(), chord) == strummed);

    // A rest and the free slot have no notes to strike.
    for (const Caret& nothing : {at(0, 2, 1), at(1, 1, 1)}) {
        CHECK(setBeatEffects(doc.song(), nothing, picked).command == nullptr);
        CHECK(beatEffectsAt(doc.song(), nothing) == BeatEffects{});
    }

    // A rest can be held, slurred over and fall under a hairpin, an octave
    // line or the pedal, nothing else (ADR-0085, ADR-0086, ADR-0089, ADR-0092).
    const Caret rest = at(0, 2, 1);
    BeatEffects held = picked;
    held.fermata = Fermata::Long;
    held.hairpin = Hairpin::Diminuendo;
    held.slur = true;
    held.ottava = Ottava::Alta;
    held.pedal = Pedal::Change;
    run(doc, setBeatEffects(doc.song(), rest, held));
    BeatEffects onRest;
    onRest.fermata = Fermata::Long;
    onRest.hairpin = Hairpin::Diminuendo;
    onRest.slur = true;
    onRest.ottava = Ottava::Alta;
    onRest.pedal = Pedal::Change;
    CHECK(beatEffectsAt(doc.song(), rest) == onRest);
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats[2].effects == onRest);
    CHECK(setBeatEffects(doc.song(), rest, onRest).command == nullptr);
    CHECK(setBeatEffects(doc.song(), at(1, 1, 1), held).command == nullptr); // the free slot
}

TEST_CASE("Effects: a trill to the next step of the key, each note of a chord its own",
          "[core][entry][effects]") {
    // ADR-0090: in D major E trills with F#, two semitones up, C# with D, one.
    Song song =
        oneBeat("piano", {Note{.pitch = *Pitch::parse("E4")}, Note{.pitch = *Pitch::parse("C#5")}});
    song.measureHeader(0).keySignature = KeySignature(2, KeyMode::Major);
    Document doc(std::move(song));
    run(doc, setTrillToNextStep(doc.song(), at(0, 0), NoteValue::Sixteenth));
    CHECK(doc.undoName() == "Change trill");
    CHECK(notesAt(doc.song(), 0, 0)[0].effects.trill ==
          Trill{.semitones = 2, .speed = NoteValue::Sixteenth});
    CHECK(notesAt(doc.song(), 0, 0)[1].effects.trill ==
          Trill{.semitones = 1, .speed = NoteValue::Sixteenth});
    CHECK(setTrillToNextStep(doc.song(), at(0, 0), NoteValue::Sixteenth).command == nullptr);

    // On a fretted staff the caret's string only: fret 5 on string 2 is E4.
    Document guitar(guitarSong());
    run(guitar, setTrillToNextStep(guitar.song(), at(0, 0, 2), NoteValue::ThirtySecond));
    CHECK(onString(guitar.song(), 0, 0, 2).effects.trill.semitones == 1); // to F in C major
    CHECK(!onString(guitar.song(), 0, 0, 3).effects.trill.isTrill());
    // A rest has none to trill.
    CHECK(setTrillToNextStep(guitar.song(), at(0, 2), NoteValue::ThirtySecond).command == nullptr);
}

TEST_CASE("Effects: fingers for the notes of a chord from the lowest up, or one for all",
          "[core][entry][effects]") {
    // ADR-0093: C4 E4 G4 written as a chord from the top, fingered 1 3 5.
    Document doc(
        oneBeat("piano", {Note{.pitch = *Pitch::parse("G4")}, Note{.pitch = *Pitch::parse("C4")},
                          Note{.pitch = *Pitch::parse("E4")}}));
    const std::array chord{Finger::Thumb, Finger::Middle, Finger::Little};
    run(doc, setFingering(doc.song(), at(0, 0), chord));
    CHECK(doc.undoName() == "Change fingering");
    CHECK(notesAt(doc.song(), 0, 0)[0].effects.fingering == Finger::Little); // G4
    CHECK(notesAt(doc.song(), 0, 0)[1].effects.fingering == Finger::Thumb);  // C4
    CHECK(notesAt(doc.song(), 0, 0)[2].effects.fingering == Finger::Middle); // E4
    CHECK(setFingering(doc.song(), at(0, 0), chord).command == nullptr);
    // One finger for all of them; none takes them off.
    const std::array none{Finger::None};
    run(doc, setFingering(doc.song(), at(0, 0), none));
    CHECK(std::ranges::all_of(notesAt(doc.song(), 0, 0), [](const Note& note) {
        return note.effects.fingering == Finger::None;
    }));
    const std::array two{Finger::Index, Finger::Ring};
    CHECK_THROWS_AS(setFingering(doc.song(), at(0, 0), two), std::invalid_argument);
    CHECK_THROWS_AS(setFingering(doc.song(), at(0, 0), std::span<const Finger>{}),
                    std::invalid_argument);
    CHECK(setPluck(doc.song(), at(0, 0), Finger::Index).refused == Refusal::NeedsStrings);

    // On a fretted staff the note on the caret's string, fretted and plucked.
    Document guitar(guitarSong());
    const std::array ring{Finger::Ring};
    run(guitar, setFingering(guitar.song(), at(0, 0, 3), ring));
    run(guitar, setPluck(guitar.song(), at(0, 0, 3), Finger::Middle));
    CHECK(guitar.undoName() == "Change plucking finger");
    CHECK(onString(guitar.song(), 0, 0, 3).effects.fingering == Finger::Ring);
    CHECK(onString(guitar.song(), 0, 0, 3).effects.pluck == Finger::Middle);
    CHECK(onString(guitar.song(), 0, 0, 2).effects == NoteEffects{});
    CHECK(noteEffectsAt(guitar.song(), at(0, 0, 3)).pluck == Finger::Middle);
    // A rest has nothing to finger.
    CHECK(setFingering(guitar.song(), at(0, 2), ring).command == nullptr);
}

TEST_CASE("Effects: slides, harmonics, vibrato and accents of any kind on the caret's notes",
          "[core][entry][effects]") {
    Document doc(guitarSong());
    const Caret caret = at(0, 1, 1); // fret 12 on string 1
    CHECK(noteEffectsAt(doc.song(), caret) == NoteEffects{});

    // Slides in and out, each kept when the other changes.
    CHECK(run(doc, setSlides(doc.song(), caret, SlideIn::FromBelow, SlideOut::None)) == caret);
    CHECK(doc.undoName() == "Change slide");
    run(doc, setSlides(doc.song(), caret, SlideIn::FromBelow, SlideOut::Downwards));
    CHECK(onString(doc.song(), 0, 1, 1).effects.slideIn == SlideIn::FromBelow);
    CHECK(onString(doc.song(), 0, 1, 1).effects.slideOut == SlideOut::Downwards);
    CHECK(hasEffectAtCaret(doc.song(), caret, NoteEffect::Slide));
    CHECK(setSlides(doc.song(), caret, SlideIn::FromBelow, SlideOut::Downwards).command == nullptr);

    // Vibrato and accents in either strength.
    run(doc, setVibrato(doc.song(), caret, Vibrato::Wide));
    CHECK(doc.undoName() == "Change vibrato");
    run(doc, setAccent(doc.song(), caret, Accent::Marcato));
    CHECK(doc.undoName() == "Change accent");
    const NoteEffects fx = noteEffectsAt(doc.song(), caret);
    CHECK(fx.vibrato == Vibrato::Wide);
    CHECK(fx.accent == Accent::Marcato);
    CHECK(fx.slideOut == SlideOut::Downwards);
    CHECK(setVibrato(doc.song(), caret, Vibrato::Wide).command == nullptr);
    CHECK(setAccent(doc.song(), caret, Accent::Marcato).command == nullptr);

    // Trills to any note, at any speed (ADR-0090).
    const Trill trill{.semitones = 2, .speed = NoteValue::Sixteenth};
    run(doc, setTrill(doc.song(), caret, trill));
    CHECK(doc.undoName() == "Change trill");
    CHECK(noteEffectsAt(doc.song(), caret).trill == trill);
    CHECK(noteEffectsAt(doc.song(), caret).vibrato == Vibrato::Wide);
    CHECK(setTrill(doc.song(), caret, trill).command == nullptr);
    CHECK(setTrill(doc.song(), caret, Trill{.semitones = 13}).refused == Refusal::TrillTooWide);
    run(doc, setTrill(doc.song(), caret, Trill{}));
    CHECK(!noteEffectsAt(doc.song(), caret).trill.isTrill());

    // Mordents and turns (ADR-0091).
    run(doc, setOrnament(doc.song(), caret, Ornament::InvertedTurn));
    CHECK(doc.undoName() == "Change ornament");
    CHECK(noteEffectsAt(doc.song(), caret).ornament == Ornament::InvertedTurn);
    CHECK(setOrnament(doc.song(), caret, Ornament::InvertedTurn).command == nullptr);
    run(doc, setOrnament(doc.song(), caret, Ornament::None));
    CHECK(noteEffectsAt(doc.song(), caret).ornament == Ornament::None);

    // Harmonics: natural at the note's fret, the others an octave above the
    // fretted note; none removes it.
    run(doc, setHarmonic(doc.song(), caret, HarmonicKind::Natural));
    CHECK(doc.undoName() == "Change harmonic");
    CHECK(noteEffectsAt(doc.song(), caret).harmonic ==
          Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 120});
    for (const HarmonicKind kind : {HarmonicKind::Artificial, HarmonicKind::Pinch,
                                    HarmonicKind::Tapped, HarmonicKind::Semi}) {
        run(doc, setHarmonic(doc.song(), caret, kind));
        CHECK(noteEffectsAt(doc.song(), caret).harmonic ==
              Harmonic{.kind = kind, .fretTenths = 120});
    }
    CHECK(setHarmonic(doc.song(), caret, HarmonicKind::Semi).command == nullptr);
    run(doc, setHarmonic(doc.song(), caret, HarmonicKind::None));
    CHECK(noteEffectsAt(doc.song(), caret).harmonic == Harmonic{});
    // Fret 7 has a natural harmonic and fret 6 none; an artificial one goes anywhere.
    run(doc, setHarmonic(doc.song(), at(0, 0, 3), HarmonicKind::Natural));
    CHECK(onString(doc.song(), 0, 0, 3).effects.harmonic.fretTenths == 70);
    CHECK(onString(doc.song(), 0, 0, 2).effects.harmonic == Harmonic{});
    CHECK(setHarmonic(doc.song(), at(1, 0, 3), HarmonicKind::Natural).refused ==
          Refusal::NoNaturalHarmonic);
    run(doc, setHarmonic(doc.song(), at(1, 0, 3), HarmonicKind::Artificial));
    CHECK(onString(doc.song(), 1, 0, 3).effects.harmonic.kind == HarmonicKind::Artificial);

    // Undo goes back one change at a time.
    doc.undo();
    doc.undo();
    doc.undo();
    CHECK(noteEffectsAt(doc.song(), caret).harmonic ==
          Harmonic{.kind = HarmonicKind::Semi, .fretTenths = 120});

    // Nothing on a rest, a string without a note or the free slot.
    for (const Caret& nothing : {at(0, 2, 1), at(0, 1, 3), at(1, 1, 1)}) {
        CHECK(setVibrato(doc.song(), nothing, Vibrato::Slight).command == nullptr);
        CHECK(setSlides(doc.song(), nothing, SlideIn::FromAbove, SlideOut::Shift).command ==
              nullptr);
        CHECK(noteEffectsAt(doc.song(), nothing) == NoteEffects{});
    }

    // Without strings every note of the beat, and no harmonics.
    Document piano(
        oneBeat("piano", {Note{.pitch = Pitch::fromMidi(60)}, Note{.pitch = Pitch::fromMidi(64)}}));
    run(piano, setAccent(piano.song(), at(0, 0), Accent::Accent));
    for (const Note& note : notesAt(piano.song(), 0, 0)) {
        CHECK(note.effects.accent == Accent::Accent);
    }
    CHECK(setHarmonic(piano.song(), at(0, 0), HarmonicKind::Natural).refused ==
          Refusal::NeedsStrings);
}

TEST_CASE("Effects: a slide in or out changes only that slide of each note",
          "[core][entry][effects]") {
    // The notes of a chord keep their other effects, which may differ
    // (ADR-0058, ADR-0123): the high note's slide out is not copied onto the
    // low one.
    Note low{.pitch = Pitch::fromMidi(60)};
    Note high{.pitch = Pitch::fromMidi(64)};
    high.effects.slideOut = SlideOut::Shift;
    const Song before = oneBeat("piano", {low, high});
    Document doc(before);
    Song expected = before;
    std::vector<Note>& notes = expected.track(0).staff(0).measure(0).voices[0].beats[0].notes;

    run(doc, setSlideIn(doc.song(), at(0, 0), SlideIn::FromBelow));
    CHECK(doc.undoName() == "Change slide");
    notes[0].effects.slideIn = SlideIn::FromBelow;
    notes[1].effects.slideIn = SlideIn::FromBelow;
    CHECK(doc.song() == expected);

    run(doc, setSlideOut(doc.song(), at(0, 0), SlideOut::Legato));
    CHECK(doc.undoName() == "Change slide");
    notes[0].effects.slideOut = SlideOut::Legato;
    notes[1].effects.slideOut = SlideOut::Legato;
    CHECK(doc.song() == expected);

    const Entry same = setSlideIn(doc.song(), at(0, 0), SlideIn::FromBelow);
    CHECK(same.command == nullptr);
    CHECK_FALSE(same.refused);
    doc.undo();
    doc.undo();
    CHECK(doc.song() == before);
}

TEST_CASE("Effects: a beat's effects one at a time, the others kept", "[core][entry][effects]") {
    const Song before = guitarSong();
    Document doc(before);
    const Caret chord = at(0, 0, 2);
    run(doc, setBeatEffect(doc.song(), chord, &BeatEffects::strum, Strum::Down));
    run(doc, setBeatEffect(doc.song(), chord, &BeatEffects::hairpin, Hairpin::Crescendo));
    CHECK(doc.undoName() == "Change beat effects");
    Song expected = before;
    BeatEffects& effects = expected.track(0).staff(0).measure(0).voices[0].beats[0].effects;
    effects.strum = Strum::Down;
    effects.hairpin = Hairpin::Crescendo;
    CHECK(doc.song() == expected);
    CHECK(setBeatEffect(doc.song(), chord, &BeatEffects::strum, Strum::Down).command == nullptr);

    // A rest takes a hairpin but no strum.
    run(doc, setBeatEffect(doc.song(), at(0, 2), &BeatEffects::hairpin, Hairpin::Diminuendo));
    expected.track(0).staff(0).measure(0).voices[0].beats[2].effects.hairpin = Hairpin::Diminuendo;
    CHECK(doc.song() == expected);
}

TEST_CASE("Effects: an edit that changes nothing says whether anything there takes it",
          "[core][entry][effects]") {
    Document doc(guitarSong());
    // Already so: the note is there.
    const Entry same = setVibrato(doc.song(), at(0, 1, 1), Vibrato::None);
    CHECK(same.command == nullptr);
    CHECK_FALSE(same.refused);
    const Entry toggled = toggleEffect(doc.song(), at(0, 1, 1), NoteEffect::Vibrato);
    CHECK(toggled.command != nullptr);
    CHECK_FALSE(toggled.refused);

    // A rest, a string without a note and the free slot: nothing takes it.
    constexpr Refusal kNothing = Refusal::NothingAtCaret;
    const std::array index{Finger::Index};
    for (const Caret& nothing : {at(0, 2, 1), at(0, 1, 3), at(1, 1, 1)}) {
        CHECK(setVibrato(doc.song(), nothing, Vibrato::None).refused == kNothing);
        CHECK(setSlideIn(doc.song(), nothing, SlideIn::FromBelow).refused == kNothing);
        CHECK(setSlideOut(doc.song(), nothing, SlideOut::None).refused == kNothing);
        CHECK(setBend(doc.song(), nothing, BendCurve{}).refused == kNothing);
        CHECK(setFingering(doc.song(), nothing, index).refused == kNothing);
        CHECK(toggleEffect(doc.song(), nothing, NoteEffect::Vibrato).refused == kNothing);
        CHECK(toggleEffect(doc.song(), nothing, NoteEffect::Tie).refused == kNothing);
    }

    // A rest takes a hairpin, not a strum; the free slot takes nothing.
    const Caret rest = at(0, 2);
    CHECK(setBeatEffect(doc.song(), rest, &BeatEffects::strum, Strum::Down).refused == kNothing);
    const Entry none = setBeatEffect(doc.song(), rest, &BeatEffects::strum, Strum::None);
    CHECK(none.command == nullptr);
    CHECK_FALSE(none.refused);
    CHECK(setBeatEffect(doc.song(), at(1, 1), &BeatEffects::hairpin, Hairpin::None).refused ==
          kNothing);
    CHECK(setBeatEffect(doc.song(), rest, &BeatEffects::hairpin, Hairpin::Crescendo).command !=
          nullptr);
}

TEST_CASE("core.effects.a_palm_muted_passage_is_found_and_taken_off_whole", "[core][entry]") {
    Song song;
    song.appendMeasures(3);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = song.track(0).staff(0);
    const auto muted = [&staff](bool mute, NoteValue value = NoteValue::Quarter) {
        Note note = staff.frettedNote(6, 0);
        note.effects.palmMute = mute;
        return Beat{.duration = Duration(value), .notes = {note}};
    };
    // x P P P | P x x x | P...: the passage is the four in the middle.
    staff.measure(0).voices[0].beats = {muted(false), muted(true), muted(true), muted(true)};
    staff.measure(1).voices[0].beats = {muted(true), muted(false), muted(false), muted(false)};
    staff.measure(2).voices[0].beats = {muted(true)};
    const EffectRun whole{.measure = 0, .beat = 1, .beats = 4};
    CHECK(effectRun(song, at(0, 1, 6), NoteEffect::PalmMute) == whole);
    CHECK(effectRun(song, at(0, 3, 6), NoteEffect::PalmMute) == whole);
    CHECK(effectRun(song, at(1, 0, 6), NoteEffect::PalmMute) == whole);
    CHECK(effectRun(song, at(1, 1, 6), NoteEffect::PalmMute).beats == 0);
    CHECK(effectRun(song, at(0, 1, 6), NoteEffect::LetRing).beats == 0);

    Document doc(std::move(song));
    CHECK(run(doc, removeEffectRun(doc.song(), at(1, 0, 6), NoteEffect::PalmMute)) == at(1, 0, 6));
    for (std::size_t beat = 0; beat < 4; ++beat) {
        CHECK_FALSE(onString(doc.song(), 0, beat, 6).effects.palmMute);
    }
    CHECK_FALSE(onString(doc.song(), 1, 0, 6).effects.palmMute);
    CHECK(onString(doc.song(), 2, 0, 6).effects.palmMute); // another passage
    CHECK(doc.undoName() == "Change effect");
    doc.undo(); // one step over both measures
    CHECK(effectRun(doc.song(), at(0, 1, 6), NoteEffect::PalmMute) == whole);

    const Entry none = removeEffectRun(doc.song(), at(1, 1, 6), NoteEffect::PalmMute);
    CHECK(none.command == nullptr);
    CHECK(none.refused == Refusal::NothingAtCaret);
}

TEST_CASE("core.effects.a_palm_muted_passage_grows_and_shrinks", "[core][entry]") {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = song.track(0).staff(0);
    for (std::size_t measure = 0; measure < 2; ++measure) {
        for (std::size_t beat = 0; beat < 4; ++beat) {
            Note note = staff.frettedNote(6, 0);
            note.effects.palmMute = measure == 0 && beat >= 1 && beat <= 2;
            staff.measure(measure).voices[0].beats.push_back(
                {.duration = Duration(NoteValue::Quarter), .notes = {note}});
        }
    }
    Document doc(std::move(song));
    const auto muted = [&doc] {
        std::string beats;
        for (std::size_t measure = 0; measure < 2; ++measure) {
            for (std::size_t beat = 0; beat < 4; ++beat) {
                beats += onString(doc.song(), measure, beat, 6).effects.palmMute ? 'P' : '-';
            }
        }
        return beats;
    };
    REQUIRE(muted() == "-PP-----");
    const auto stretch = [&doc](const Caret& caret, const Caret& last) {
        return stretchEffectRun(doc.song(), caret, NoteEffect::PalmMute, last);
    };
    // On over the barline, from any of its notes, in one step.
    CHECK(run(doc, stretch(at(0, 2, 6), at(1, 1))) == at(0, 2, 6));
    CHECK(muted() == "-PPPPP--");
    CHECK(doc.undoName() == "Change effect");
    doc.undo();
    CHECK(muted() == "-PP-----");
    doc.redo();
    run(doc, stretch(at(0, 1, 6), at(0, 3)));
    CHECK(muted() == "-PPP----");
    // Never shorter than its first beat, and the same end changes nothing.
    run(doc, stretch(at(0, 3, 6), at(0, 0)));
    CHECK(muted() == "-P------");
    const Entry same = stretch(at(0, 1, 6), at(0, 1));
    CHECK(same.command == nullptr);
    CHECK_FALSE(same.refused);
    CHECK(stretch(at(0, 0, 6), at(0, 2)).refused == Refusal::NothingAtCaret);
    CHECK_THROWS_AS(stretchEffectRun(doc.song(), at(0, 1, 6), NoteEffect::Vibrato, at(0, 2)),
                    std::invalid_argument);
}

TEST_CASE("core.effects.several_effects_of_a_note_change_in_one_step", "[core][entry]") {
    Document doc(guitarSong());
    run(doc, changeEffectsAt(doc.song(), at(0, 0, 3), "Change accent",
                             [](NoteEffects& note, BeatEffects& beat) {
                                 note.accent = Accent::Accent;
                                 note.staccato = true;
                                 beat.breath = Breath::Comma;
                             }));
    CHECK(onString(doc.song(), 0, 0, 3).effects.accent == Accent::Accent);
    CHECK(onString(doc.song(), 0, 0, 3).effects.staccato);
    CHECK(onString(doc.song(), 0, 0, 2).effects.accent == Accent::None); // the other string
    CHECK(beatEffectsAt(doc.song(), at(0, 0)).breath == Breath::Comma);
    CHECK(doc.undoName() == "Change accent");

    const auto nothing = [](NoteEffects& /*note*/, BeatEffects& /*beat*/) {
    };
    const Entry same = changeEffectsAt(doc.song(), at(0, 0, 3), "Change accent", nothing);
    CHECK(same.command == nullptr);
    CHECK_FALSE(same.refused);
    const Entry off = changeEffectsAt(doc.song(), at(0, 0, 6), "Change accent", nothing);
    CHECK(off.refused == Refusal::NothingAtCaret);
    // A rest has only the marks of its beat.
    run(doc, changeEffectsAt(
                 doc.song(), at(0, 2), "Change beat effects",
                 [](NoteEffects& /*note*/, BeatEffects& beat) { beat.fermata = Fermata::Normal; }));
    CHECK(beatEffectsAt(doc.song(), at(0, 2)).fermata == Fermata::Normal);
}
