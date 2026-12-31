// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure C++ unit tests for the fretboard and keyboard view model, change-tracked
// snapshot extraction, chord/scale overlays, labels, geometry, and hit-testing
// (ADR-0377, ADR-0497).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/shared_value.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "instrument_view.hpp"
#include "notes_lane.hpp"
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::CaretPlace;
using ghostnote::app::FretboardGeometry;
using ghostnote::app::fretboardGeometry;
using ghostnote::app::FretboardHit;
using ghostnote::app::hitFretboard;
using ghostnote::app::hitKeyboard;
using ghostnote::app::InstrumentBody;
using ghostnote::app::instrumentBody;
using ghostnote::app::instrumentBodyAt;
using ghostnote::app::instrumentBodyName;
using ghostnote::app::instrumentChordPitchClasses;
using ghostnote::app::instrumentFingering;
using ghostnote::app::instrumentFingerLabel;
using ghostnote::app::InstrumentKey;
using ghostnote::app::instrumentKeyRange;
using ghostnote::app::InstrumentLabelMode;
using ghostnote::app::instrumentLeastHeight;
using ghostnote::app::InstrumentNamed;
using ghostnote::app::InstrumentNote;
using ghostnote::app::InstrumentOverlayMode;
using ghostnote::app::instrumentPitchClassLabel;
using ghostnote::app::instrumentScalePitchClasses;
using ghostnote::app::InstrumentSnapshot;
using ghostnote::app::instrumentSnapshot;
using ghostnote::app::InstrumentViewKind;
using ghostnote::app::InstrumentViewOptions;
using ghostnote::app::kDefaultFretCount;
using ghostnote::app::KeyboardGeometry;
using ghostnote::app::keyboardGeometry;
using ghostnote::app::kMostStringGap;
using ghostnote::app::kPianoMaxMidi;
using ghostnote::app::kPianoMinMidi;
using ghostnote::app::maxNoteDuration;
using ghostnote::app::plainInstrumentOptions;
using ghostnote::app::withInstrumentOption;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::ChordSymbol;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Finger;
using ghostnote::core::FretPosition;
using ghostnote::core::Harmonic;
using ghostnote::core::HarmonicKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::KeyMode;
using ghostnote::core::KeySignature;
using ghostnote::core::MeasureRepeat;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Strum;
using ghostnote::core::StrumStyle;
using ghostnote::core::Track;
using ghostnote::core::Tuning;

Track makeGuitarTrack(int capo = 0, Tuning tuning = Tuning::standardGuitar()) {
    return Track("Guitar",
                 Instrument{.name = "Electric Guitar",
                            .kind = InstrumentKind::Fretted,
                            .midiProgram = 27,
                            .writtenOffset = 12},
                 {Staff(Clef::Treble8vb, tuning, capo)});
}

Track makePianoTrack() {
    return Track("Piano",
                 Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard, .midiProgram = 0},
                 {Staff(Clef::Treble), Staff(Clef::Bass)});
}

Track makeTrack(int program, std::optional<Tuning> tuning = std::nullopt) {
    return Track("Track",
                 Instrument{.name = "Track",
                            .kind = tuning ? InstrumentKind::Fretted : InstrumentKind::Pitched,
                            .midiProgram = program},
                 {Staff(Clef::Treble, tuning, 0)});
}

Track makeDrumTrack() {
    return Track("Drums",
                 Instrument{.name = "Drums", .kind = InstrumentKind::Percussion, .midiProgram = 0},
                 {Staff(Clef::Percussion)});
}

Note frettedNote(const Staff& staff, std::size_t measure, int string, int fret,
                 Finger finger = Finger::None, bool tied = false, bool dead = false) {
    Note n = staff.frettedNoteAt(measure, string, fret);
    n.effects.fingering = finger;
    n.effects.tiedFromPrevious = tied;
    n.effects.deadNote = dead;
    return n;
}

Note keyNote(int midi, Finger finger = Finger::None, bool tied = false) {
    Note n{.pitch = Pitch::fromMidi(midi)};
    n.effects.fingering = finger;
    n.effects.tiedFromPrevious = tied;
    return n;
}

Beat makeBeat(NoteValue value, std::vector<Note> notes = {},
              std::optional<ChordSymbol> chord = std::nullopt) {
    Beat beat{.duration = Duration(value), .notes = std::move(notes)};
    if (chord) {
        beat.chord = ghostnote::core::SharedOptional<ChordSymbol>(std::move(*chord));
    }
    return beat;
}

} // namespace

TEST_CASE("instrument_view: options are of every instrument or of each, and skip what is malformed",
          "[app][instrument_view]") {
    using enum InstrumentBody;
    const auto read = [](const QString& text, InstrumentBody body) {
        return InstrumentViewOptions::decode(text, body);
    };
    const InstrumentViewOptions plain = read({}, Guitar);
    CHECK(plain.showNextNotes);
    CHECK(plain.keySound);
    CHECK_FALSE(plain.showOtherTracks);
    CHECK_FALSE(plain.showHand);
    CHECK(plain.style == -1);
    CHECK(plain.frets == kDefaultFretCount);
    CHECK(plain.named == InstrumentNamed::All);
    CHECK(read({}, Piano).named == InstrumentNamed::OnlyC);

    // What every instrument shares, and what a guitar keeps from a bass.
    QString text = withInstrumentOption({}, Guitar, QStringLiteral("next"), QStringLiteral("0"));
    text = withInstrumentOption(text, Guitar, QStringLiteral("material"), QStringLiteral("1"));
    text = withInstrumentOption(text, Bass, QStringLiteral("material"), QStringLiteral("3"));
    CHECK(text == QStringLiteral("next=0;guitar.material=1;bass.material=3"));
    CHECK_FALSE(read(text, Bass).showNextNotes);
    CHECK(read(text, Guitar).material == 1);
    CHECK(read(text, Bass).material == 3);
    CHECK(read(text, Folk).material == -1);
    // A style comes with its own wood, and an empty value takes one back.
    text = withInstrumentOption(text, Guitar, QStringLiteral("style"), QStringLiteral("2"));
    CHECK(read(text, Guitar).style == 2);
    CHECK(read(text, Guitar).material == -1);
    CHECK(read(text, Bass).material == 3);
    CHECK(withInstrumentOption(text, Bass, QStringLiteral("material"), {}) ==
          QStringLiteral("next=0;guitar.style=2"));
    // A piano's style brings its keys, unless others were chosen.
    CHECK(read(QStringLiteral("piano.style=2"), Piano).keys == 88);
    CHECK(read(QStringLiteral("piano.style=2;piano.keys=25"), Piano).keys == 25);

    const InstrumentViewOptions dirty =
        read(QStringLiteral(";;;unknown=1;next=bogus;=1;labels=unknown;overlay=bad;left=1;"
                            "labels=letters;overlay=scale;others=1;guitar.style=9;guitar.frets=-3;"
                            "guitar.named=x;piano.keys=50;guitar.view=keyboard"),
             Guitar);
    CHECK(dirty.showNextNotes);
    CHECK(dirty.showOtherTracks);
    CHECK(dirty.labelMode == InstrumentLabelMode::NoteNames);
    CHECK(dirty.overlayMode == InstrumentOverlayMode::Scale);
    CHECK(dirty.leftHanded);
    CHECK(dirty.style == -1);
    CHECK(dirty.frets == kDefaultFretCount);
    CHECK(dirty.keyboard);
    CHECK(plainInstrumentOptions(QStringLiteral(";;a;=1; next = 1 ;left=1")) ==
          QStringLiteral("next=1;left=1"));
}

TEST_CASE("instrument_view: each track has the instrument its sound and its strings make of it",
          "[app][instrument_view]") {
    using enum InstrumentBody;
    const auto bodyOf = [](const Track& track) {
        Song song;
        song.addTrack(track);
        song.appendMeasures(1);
        const InstrumentBody body = instrumentBodyAt(song, {.track = 0});
        // What is painted is what the tab is called after.
        CHECK(instrumentSnapshot(song, nullptr, {.track = 0}, std::nullopt, {}).body == body);
        return body;
    };
    CHECK(bodyOf(makeGuitarTrack()) == Guitar);
    CHECK(bodyOf(makeTrack(33, *Tuning::preset("bass"))) == Bass);
    CHECK(bodyOf(makeTrack(30, *Tuning::preset("bass"))) == Bass); // through a distorted guitar
    CHECK(bodyOf(makeTrack(24, *Tuning::preset("ukulele"))) == Folk);
    CHECK(bodyOf(makeTrack(105, *Tuning::preset("banjo"))) == Folk);
    CHECK(bodyOf(makeTrack(35, *Tuning::preset("bass"))) == Fretless);
    CHECK(bodyOf(makeTrack(40)) == Fretless);
    CHECK(bodyOf(makePianoTrack()) == Piano);
    CHECK(bodyOf(makeTrack(12)) == Marimba);
    CHECK(bodyOf(makeTrack(13)) == Xylophone);
    CHECK(bodyOf(makeTrack(11)) == Vibraphone);
    CHECK(bodyOf(makeTrack(73)) == Flute);
    CHECK(bodyOf(makeTrack(66)) == Saxophone);
    CHECK(bodyOf(makeTrack(71)) == Clarinet);
    CHECK(bodyOf(makeTrack(56)) == Trumpet);
    CHECK(bodyOf(makeTrack(53)) == Voice);
    CHECK(bodyOf(makeTrack(9)) == Vibraphone); // a glockenspiel, of metal too
    CHECK(bodyOf(makeTrack(14)) == Other);     // tubular bells
    CHECK(bodyOf(makeDrumTrack()) == None);
    CHECK(instrumentBodyName(Fretless) == QStringLiteral("fretless"));
}

TEST_CASE("instrument_view: valves and holes for a note as it is written",
          "[app][instrument_view]") {
    const auto told = [](InstrumentBody body, int written) {
        std::string down;
        const auto fingers = instrumentFingering(body, written);
        for (std::size_t i = 0; i < fingers.size(); ++i) {
            down += fingers[i] ? static_cast<char>('1' + i) : '-';
        }
        return down;
    };
    CHECK(told(InstrumentBody::Trumpet, 54) == "123---"); // F sharp 3, its lowest
    CHECK(told(InstrumentBody::Trumpet, 55) == "1-3---"); // G3, unlike the open G4
    CHECK(told(InstrumentBody::Trumpet, 67) == "------");
    CHECK(told(InstrumentBody::Trumpet, 62) == "1-3---");
    CHECK(told(InstrumentBody::Trumpet, 74) == "1-----");
    CHECK(told(InstrumentBody::Trumpet, 68) == "-23---");
    CHECK(told(InstrumentBody::Trumpet, 84) == "------");
    CHECK(told(InstrumentBody::Flute, 62) == "123456");
    CHECK(told(InstrumentBody::Flute, 67) == "123---");
    CHECK(told(InstrumentBody::Saxophone, 71) == "1-----");
    CHECK(told(InstrumentBody::Saxophone, 73) == "------");
    CHECK(told(InstrumentBody::Clarinet, 60) == "123---");
    CHECK(told(InstrumentBody::Clarinet, 67) == "------"); // the open G4
    CHECK(told(InstrumentBody::Clarinet, 71) == "123456"); // over the break
    CHECK(told(InstrumentBody::Clarinet, 79) == "123---");
    for (int written = 0; written < 140; ++written) { // whatever is written
        for (const InstrumentBody body : {InstrumentBody::Trumpet, InstrumentBody::Clarinet}) {
            CHECK(told(body, written).size() == 6);
        }
    }
}

TEST_CASE("instrument_view: a violin's notes lie on its strings, a finger's reach from the last",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeTrack(40));
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {
        makeBeat(NoteValue::Quarter, {keyNote(55), keyNote(69)}), // open G and A
        makeBeat(NoteValue::Quarter, {keyNote(79)}),              // third over E
    };
    const InstrumentSnapshot snap =
        instrumentSnapshot(song, nullptr, {.track = 0}, std::nullopt, {});
    CHECK(snap.kind == InstrumentViewKind::Fretboard);
    REQUIRE(snap.openStringMidis == std::vector<int>{76, 69, 62, 55});
    REQUIRE(snap.active.size() == 2);
    for (const InstrumentNote& note : {snap.active[0], snap.active[1], snap.upcoming.at(0)}) {
        REQUIRE(note.string > 0);
        CHECK(snap.openStringMidis[static_cast<std::size_t>(note.string - 1)] + note.fret ==
              note.midi);
    }
    CHECK(snap.active[0].string != snap.active[1].string);
}

TEST_CASE("instrument_view: kind resolution covers out-of-range, percussion, fretted, pitched, "
          "and tuning changes",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeGuitarTrack(2));
    song.addTrack(makePianoTrack());
    song.addTrack(makeDrumTrack());
    song.addTrack(Track("Violin", Instrument{.name = "Violin", .kind = InstrumentKind::Pitched},
                        {Staff(Clef::Treble)}));

    // Empty song (0 measures) safely returns metadata without throwing.
    const InstrumentSnapshot emptyGuitar =
        instrumentSnapshot(song, nullptr, CaretPlace{.track = 0}, std::nullopt, {});
    CHECK(emptyGuitar.kind == InstrumentViewKind::Fretboard);
    CHECK(emptyGuitar.capo == 2);
    CHECK(emptyGuitar.openStringMidis == std::vector<int>{64, 59, 55, 50, 45, 40});

    song.appendMeasures(2);
    // Mid-song tuning change in measure 1 to Drop D.
    song.track(0).staff(0).measure(1).tuning =
        ghostnote::core::SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));

    // Out-of-range track -> None.
    CHECK(instrumentSnapshot(song, nullptr, CaretPlace{.track = 99}, std::nullopt, {}).kind ==
          InstrumentViewKind::None);

    // Percussion -> None.
    CHECK(instrumentSnapshot(song, nullptr, CaretPlace{.track = 2}, std::nullopt, {}).kind ==
          InstrumentViewKind::None);

    // A piano's staves both show its keyboard.
    const InstrumentSnapshot piano =
        instrumentSnapshot(song, nullptr, CaretPlace{.track = 1, .staff = 1}, std::nullopt, {});
    CHECK(piano.kind == InstrumentViewKind::Keyboard);
    CHECK(piano.staff == 1);
    CHECK(piano.openStringMidis.empty());

    // A track of pitches with no sound of its own is played on a keyboard, and
    // any instrument may be.
    CHECK(instrumentSnapshot(song, nullptr, CaretPlace{.track = 3}, std::nullopt, {}).kind ==
          InstrumentViewKind::Keyboard);
    CHECK(
        instrumentSnapshot(song, nullptr, CaretPlace{.track = 0}, std::nullopt, {.keyboard = true})
            .kind == InstrumentViewKind::Keyboard);

    // Measure 0 has standard E (string 6 = E2 = 40), measure 1 has Drop D (string 6 = D2 = 38).
    const InstrumentSnapshot m0 =
        instrumentSnapshot(song, nullptr, CaretPlace{.track = 0, .measure = 0}, std::nullopt, {});
    const InstrumentSnapshot m1 =
        instrumentSnapshot(song, nullptr, CaretPlace{.track = 0, .measure = 1}, std::nullopt, {});
    CHECK(m0.openStringMidis.back() == 40);
    CHECK(m1.openStringMidis.back() == 38);
    CHECK(m0 != m1);
}

TEST_CASE("instrument_view: stopped extraction resolves active, tied, dead, finger, upcoming, "
          "and other tracks",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeGuitarTrack(0));
    song.addTrack(makePianoTrack());
    song.addTrack(makeDrumTrack());
    song.appendMeasures(3);

    Staff& gStaff = song.track(0).staff(0);
    // Measure 0: beat 0 has chord (string 6 fret 3 finger Ring, string 5 fret 2 finger Middle),
    // beat 1 is a tied/dead continuation, beat 2 is a rest.
    gStaff.measure(0).voices[0].beats = {
        makeBeat(NoteValue::Quarter, {frettedNote(gStaff, 0, 6, 3, Finger::Ring),
                                      frettedNote(gStaff, 0, 5, 2, Finger::Middle)}),
        makeBeat(NoteValue::Quarter, {frettedNote(gStaff, 0, 6, 3, Finger::Thumb, true, false),
                                      frettedNote(gStaff, 0, 4, 5, Finger::Index, false, true)}),
        makeBeat(NoteValue::Half),
    };
    // Measure 1 is a rest measure; measure 2 has the next note on string 1 fret 26.
    gStaff.measure(2).voices[0].beats = {
        makeBeat(NoteValue::Quarter, {frettedNote(gStaff, 2, 1, 26, Finger::Little)}),
    };

    // Piano track: whole note C4 on measure 0 staff 0 (sustained across beat 1!).
    song.track(1).staff(0).measure(0).voices[0].beats = {
        makeBeat(NoteValue::Whole, {keyNote(60, Finger::Thumb)}),
    };
    // Drums track: snare on measure 0 (must be ignored by showOtherTracks).
    song.track(2).staff(0).measure(0).voices[0].beats = {
        makeBeat(NoteValue::Quarter, {keyNote(38)}),
    };

    const InstrumentViewOptions opts{.showNextNotes = true,
                                     .showOtherTracks = true,
                                     .labelMode = InstrumentLabelMode::NoteNames};

    // Beat 0: active has 2 guitar notes, upcoming jumps to beat 1, otherTracks has piano C4.
    const InstrumentSnapshot b0 = instrumentSnapshot(
        song, nullptr, CaretPlace{.track = 0, .measure = 0, .beat = 0}, std::nullopt, opts);
    REQUIRE(b0.active.size() == 2);
    CHECK(b0.active[0].string == 6);
    CHECK(b0.active[0].fret == 3);
    CHECK(b0.active[0].midi == 43); // G2
    CHECK(b0.active[0].finger == Finger::Ring);
    CHECK(b0.active[0].label == QStringLiteral("G"));
    CHECK(b0.active[1].string == 5);
    CHECK(b0.active[1].fret == 2);
    CHECK(b0.active[1].midi == 47); // B2
    CHECK(b0.active[1].finger == Finger::Middle);
    CHECK(b0.active[1].label == QStringLiteral("B"));

    REQUIRE(b0.upcoming.size() == 2);
    CHECK(b0.upcoming[0].tied);
    CHECK(b0.upcoming[0].finger == Finger::Thumb);
    CHECK(b0.upcoming[1].dead);
    CHECK(b0.upcoming[1].string == 4);
    CHECK(b0.upcoming[1].fret == 5);

    REQUIRE(b0.otherTracks.size() == 1);
    CHECK(b0.otherTracks[0].track == 1);
    CHECK(b0.otherTracks[0].midi == 60);
    CHECK(b0.otherTracks[0].string == 0);
    CHECK(b0.otherTracks[0].fret == -1);

    // Beat 1: tied + dead notes both show on caret beat; piano whole note sustains across beat 1;
    // upcoming skips rest beat 2 and empty measure 1 to find fret 26 in measure 2!
    const InstrumentSnapshot b1 = instrumentSnapshot(
        song, nullptr, CaretPlace{.track = 0, .measure = 0, .beat = 1}, std::nullopt, opts);
    REQUIRE(b1.active.size() == 2);
    CHECK(b1.active[0].tied);
    CHECK(b1.active[1].dead);
    REQUIRE(b1.otherTracks.size() == 1);
    CHECK(b1.otherTracks[0].midi == 60);
    REQUIRE(b1.upcoming.size() == 1);
    CHECK(b1.upcoming[0].fret == 26);
    CHECK(b1.fretCount == 26);

    // Beat 2 (rest): active is empty, upcoming still finds measure 2 fret 26.
    const InstrumentSnapshot b2 = instrumentSnapshot(
        song, nullptr, CaretPlace{.track = 0, .measure = 0, .beat = 2}, std::nullopt, opts);
    CHECK(b2.active.empty());
    REQUIRE(b2.upcoming.size() == 1);
    CHECK(b2.upcoming[0].fret == 26);

    // Free slot (beat == beats.size()) behaves cleanly.
    const InstrumentSnapshot freeSlot = instrumentSnapshot(
        song, nullptr, CaretPlace{.track = 0, .measure = 0, .beat = 3}, std::nullopt, opts);
    CHECK(freeSlot.active.empty());
    REQUIRE(freeSlot.upcoming.size() == 1);
    CHECK(freeSlot.upcoming[0].fret == 26);
}

TEST_CASE(
    "instrument_view: stopped on a rest the neck shows what comes next, and where the hand is",
    "[app][instrument_view]") {
    Song song;
    song.addTrack(makeGuitarTrack(2));
    song.appendMeasures(3);
    Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats = {
        makeBeat(NoteValue::Quarter, {frettedNote(staff, 0, 3, 5)}),
        makeBeat(NoteValue::Quarter),
        makeBeat(NoteValue::Quarter, {frettedNote(staff, 0, 2, 8), frettedNote(staff, 0, 1, 0)}),
        makeBeat(NoteValue::Quarter, {frettedNote(staff, 0, 1, 15)}),
    };
    const auto at = [&](std::size_t measure, std::size_t beat, bool next = false) {
        return instrumentSnapshot(song, nullptr,
                                  CaretPlace{.track = 0, .measure = measure, .beat = beat},
                                  std::nullopt, {.showNextNotes = next, .showHand = true});
    };
    // On a note, only that one unless the next is asked for.
    CHECK(at(0, 0).active.size() == 1);
    CHECK(at(0, 0).upcoming.empty());
    CHECK(at(0, 0, true).upcoming.size() == 2);
    // On a rest, the next one without asking; past the last note, nothing.
    CHECK(at(0, 1).active.empty());
    CHECK(at(0, 1).upcoming.size() == 2);
    CHECK(at(2, 0).upcoming.empty());

    // The hand, counted from the capo: from the fifth fret it reaches the
    // eighth of the same measure, not the fifteenth, which is another place.
    CHECK(at(0, 0).hand == std::pair{5, 8});
    CHECK(at(0, 3).hand == std::pair{15, 18});
    CHECK_FALSE(at(2, 0).hand.has_value());
    // It is shown when asked for.
    CHECK_FALSE(instrumentSnapshot(song, nullptr, {.track = 0}, std::nullopt, {}).hand.has_value());
}

TEST_CASE("instrument_view: playback lookup binary-searches Sequence, resolves finger/fret, and "
          "supports snapshot equality",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeGuitarTrack(2)); // capo 2
    song.addTrack(makePianoTrack());
    song.addTrack(makeDrumTrack());
    song.appendMeasures(2);

    Staff& gStaff = song.track(0).staff(0);
    // 120 BPM 4/4 => quarter = 0.5 s, measure = 2.0 s.
    // Beat 0 [0.0, 0.5): capo-relative fret 0 on string 1 (midi 66) with finger Index + natural
    // harmonic at fret 12 on string 2 (written fret 12!).
    Note harm = frettedNote(gStaff, 0, 2, 12, Finger::Ring);
    harm.effects.harmonic = Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 120};
    // Beat 1 [0.5, 1.0): chord at next onset.
    gStaff.measure(0).voices[0].beats = {
        makeBeat(NoteValue::Quarter, {frettedNote(gStaff, 0, 1, 0, Finger::Index), harm}),
        makeBeat(NoteValue::Quarter, {frettedNote(gStaff, 0, 3, 2, Finger::Middle),
                                      frettedNote(gStaff, 0, 4, 2, Finger::Ring)}),
    };
    // Measure 1 is a MeasureRepeat::One repeating measure 0!
    gStaff.measure(1).repeat = MeasureRepeat::One;

    song.track(1).staff(0).measure(0).voices[0].beats = {
        makeBeat(NoteValue::Half, {keyNote(64, Finger::Middle)}),
    };
    song.track(2).staff(0).measure(0).voices[0].beats = {
        makeBeat(NoteValue::Quarter, {keyNote(36)}),
    };

    const Sequence seq(song);
    const double maxDur = maxNoteDuration(seq);
    const InstrumentViewOptions opts{.showNextNotes = true, .showOtherTracks = true};

    // Null sequence falls back cleanly with metadata intact.
    const InstrumentSnapshot noSeq =
        instrumentSnapshot(song, nullptr, CaretPlace{.track = 0}, 0.1, opts);
    CHECK(noSeq.kind == InstrumentViewKind::Fretboard);
    CHECK(noSeq.capo == 2);
    CHECK(noSeq.active.empty());

    // During beat 0 [0.0, 0.5): two frames inside the same held note produce equal snapshots!
    const InstrumentSnapshot t01 =
        instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, 0.1, opts, maxDur);
    const InstrumentSnapshot t03 =
        instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, 0.3, opts, maxDur);
    CHECK(t01 == t03);

    REQUIRE(t01.active.size() == 2);
    CHECK(t01.active[0].string == 1);
    CHECK(t01.active[0].fret == 0);
    CHECK(t01.active[0].midi == 66); // E4 + capo 2
    CHECK(t01.active[0].finger == Finger::Index);

    // Written harmonic fret 12 is preserved via written note lookup even though sounding key
    // is harmonic partial.
    CHECK(t01.active[1].string == 2);
    CHECK(t01.active[1].fret == 12);
    CHECK(t01.active[1].finger == Finger::Ring);

    // Next onset at 0.5 s gathers both notes in beat 1 on track 0.
    REQUIRE(t01.upcoming.size() == 2);
    CHECK(t01.upcoming[0].fret == 2);
    CHECK(t01.upcoming[1].fret == 2);

    // Other tracks shows Piano E4, excludes Drums.
    REQUIRE(t01.otherTracks.size() == 1);
    CHECK(t01.otherTracks[0].track == 1);
    CHECK(t01.otherTracks[0].midi == 64);

    // At 0.5 s boundary, beat 0 ends and beat 1 starts => snapshot changes.
    // Sequence::notes() orders simultaneous attacks ascending by MIDI key (string 4 < string 3).
    const InstrumentSnapshot t05 =
        instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, 0.5, opts, maxDur);
    CHECK(t05 != t03);
    REQUIRE(t05.active.size() == 2);
    CHECK(t05.active[0].string == 4);
    CHECK(t05.active[0].fret == 2);
    CHECK(t05.active[1].string == 3);
    CHECK(t05.active[1].fret == 2);

    // 5-argument call (bounded lookback without cached maxNoteDuration) returns identical result.
    CHECK(instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, 0.5, opts) == t05);

    // In repeated measure 1 (t = 2.1s), active notes still resolve written fret & finger!
    const InstrumentSnapshot t21 =
        instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, 2.1, opts, maxDur);
    CHECK(t21.measure == 1);
    REQUIRE(t21.active.size() == 2);
    CHECK(t21.active[0].fret == 0);
    CHECK(t21.active[0].finger == Finger::Index);

    // Negative time and past-end time are safe.
    const InstrumentSnapshot beforeStart =
        instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, -0.5, opts, maxDur);
    CHECK(beforeStart.active.empty());
    CHECK(beforeStart.upcoming.size() == 2);

    const InstrumentSnapshot pastEnd =
        instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, 99.0, opts, maxDur);
    CHECK(pastEnd.active.empty());
    CHECK(pastEnd.upcoming.empty());
}

TEST_CASE("instrument_view: a chord a hand strikes string by string is shown whole",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeGuitarTrack());
    song.appendMeasures(8);
    song.track(0).setHumanTouch(true);
    Staff& staff = song.track(0).staff(0);
    for (std::size_t m = 0; m < 8; ++m) {
        staff.measure(m).voices[0].beats = {
            makeBeat(NoteValue::Half, {frettedNote(staff, m, 6, 3)}),
            makeBeat(NoteValue::Half, {frettedNote(staff, m, 5, 2), frettedNote(staff, m, 4, 2),
                                       frettedNote(staff, m, 3, 1)})};
    }
    const Sequence seq(song); // 120 a minute: a measure is two seconds
    const auto at = [&](double seconds) {
        return instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, seconds,
                                  {.showNextNotes = true}, maxNoteDuration(seq));
    };
    for (std::size_t m = 0; m < 7; ++m) {
        const double bar = 2.0 * static_cast<double>(m);
        std::vector<double> struck;
        for (const auto& note : seq.notes()) {
            if (note.pass == m && note.beat == 1) {
                struck.push_back(note.start);
            }
        }
        REQUIRE(struck.size() == 3);
        CAPTURE(m, struck);
        CHECK(struck.front() < struck.back());
        CHECK(at(bar + 0.5).upcoming.size() == 3);
        // Its first string sounds: the others are its own, and the next is the note after it.
        const InstrumentSnapshot begun = at(std::midpoint(struck.front(), struck[1]));
        CHECK(std::ranges::none_of(begun.upcoming,
                                   [](const InstrumentNote& note) { return note.string != 6; }));
        CHECK(begun.upcoming.size() == 1);
    }

    // The strings of a written arpeggio come one after another, as without a hand.
    for (std::size_t m = 0; m < 8; ++m) {
        auto& chord = staff.measure(m).voices[0].beats[1].effects;
        chord.strum = Strum::Down;
        chord.strumStyle = StrumStyle::Arpeggio;
        chord.strumTiming.ticks = 480;
    }
    const Sequence rolled(song);
    for (std::size_t m = 0; m < 7; ++m) {
        CAPTURE(m);
        const double beat = (2.0 * static_cast<double>(m)) + 1.0;
        const auto next = [&](double seconds) {
            return instrumentSnapshot(song, &rolled, CaretPlace{.track = 0}, seconds,
                                      {.showNextNotes = true}, maxNoteDuration(rolled))
                .upcoming;
        };
        for (const auto& [seconds, string] :
             {std::pair(beat - 0.2, 5), std::pair(beat + 0.1, 4), std::pair(beat + 0.4, 3)}) {
            REQUIRE(next(seconds).size() == 1);
            CHECK(next(seconds).front().string == string);
        }
    }
}

TEST_CASE("instrument_view: a played note without a written place is off the neck past the capo",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeGuitarTrack(5));
    song.appendMeasures(1);
    Staff& staff = song.track(0).staff(0);
    // Capo 5, string 1 fret 25: sounds MIDI 94.
    staff.measure(0).voices[0].beats = {
        makeBeat(NoteValue::Whole, {frettedNote(staff, 0, 1, 25)}),
    };
    const Sequence seq(song);
    // The written note loses its place and the string is retuned 3 semitones
    // lower: the played key is then fret 28 from the capo, 33 from the nut.
    staff.measure(0).voices[0].beats[0].notes[0].position.reset();
    staff.setTuning(Tuning{Pitch::fromMidi(61), Pitch::fromMidi(59), Pitch::fromMidi(55),
                           Pitch::fromMidi(50), Pitch::fromMidi(45), Pitch::fromMidi(40)},
                    5);
    const InstrumentSnapshot snap =
        instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, 0.1, {}, maxNoteDuration(seq));
    REQUIRE(snap.active.size() == 1);
    CHECK(snap.active[0].string == 1);
    CHECK(snap.active[0].fret == -1);
}

TEST_CASE("instrument_view: a played note is where the string is held, a trill's other beside it",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeGuitarTrack());
    song.appendMeasures(1);
    Staff& staff = song.track(0).staff(0);
    Note harmonic = frettedNote(staff, 0, 3, 7);
    harmonic.effects.harmonic = {.kind = ghostnote::core::HarmonicKind::Natural, .fretTenths = 70};
    Note trill = frettedNote(staff, 0, 3, 5);
    trill.effects.trill = {.semitones = 2, .speed = NoteValue::Sixteenth};
    staff.measure(0).voices[0].beats = {makeBeat(NoteValue::Half, {harmonic}),
                                        makeBeat(NoteValue::Half, {trill})};
    const Sequence seq(song); // 120 a minute: a half note is a second
    const auto at = [&](double seconds) {
        const InstrumentSnapshot snap = instrumentSnapshot(song, &seq, CaretPlace{.track = 0},
                                                           seconds, {}, maxNoteDuration(seq));
        REQUIRE(snap.active.size() == 1);
        return snap.active[0];
    };
    CHECK(at(0.1).fret == 7);
    CHECK(at(0.1).midi == 74); // the octave over the fretted D
    CHECK(at(1.05).fret == 5);
    CHECK(at(1.18).fret == 7);
}

TEST_CASE("instrument_view: a keyboard holds what both hands play around the caret",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makePianoTrack());
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {makeBeat(NoteValue::Whole, {keyNote(84)})};
    song.track(0).staff(1).measure(0).voices[0].beats = {makeBeat(NoteValue::Whole, {keyNote(33)})};
    for (const std::size_t staff : {std::size_t{0}, std::size_t{1}}) {
        const InstrumentSnapshot snap =
            instrumentSnapshot(song, nullptr, {.track = 0, .staff = staff}, std::nullopt, {});
        CHECK(snap.lowest == 33);
        CHECK(snap.highest == 84);
    }
}

TEST_CASE("instrument_view: labels and scale/chord overlays", "[app][instrument_view]") {
    // NoteNames without octaves.
    const KeySignature cMajor(0, KeyMode::Major);
    const KeySignature dMajor(2, KeyMode::Major);
    const KeySignature fMajor(-1, KeyMode::Major);
    const KeySignature aMinor(0, KeyMode::Minor);

    CHECK(instrumentPitchClassLabel(60, cMajor, InstrumentLabelMode::None).isEmpty());
    CHECK(instrumentPitchClassLabel(60, cMajor, InstrumentLabelMode::NoteNames) ==
          QStringLiteral("C"));
    CHECK(instrumentPitchClassLabel(66, dMajor, InstrumentLabelMode::NoteNames) ==
          QStringLiteral("F\u266F"));
    CHECK(instrumentPitchClassLabel(70, fMajor, InstrumentLabelMode::NoteNames) ==
          QStringLiteral("B\u266D"));
    CHECK(instrumentPitchClassLabel(68, aMinor, InstrumentLabelMode::NoteNames) ==
          QStringLiteral("G\u266F"));

    // ScaleDegrees relative to key tonic.
    CHECK(instrumentPitchClassLabel(60, cMajor, InstrumentLabelMode::ScaleDegrees) ==
          QStringLiteral("1"));
    CHECK(instrumentPitchClassLabel(66, cMajor, InstrumentLabelMode::ScaleDegrees) ==
          QStringLiteral("\u266F4"));
    CHECK(instrumentPitchClassLabel(62, dMajor, InstrumentLabelMode::ScaleDegrees) ==
          QStringLiteral("1"));
    CHECK(instrumentPitchClassLabel(66, dMajor, InstrumentLabelMode::ScaleDegrees) ==
          QStringLiteral("3"));
    CHECK(instrumentPitchClassLabel(69, aMinor, InstrumentLabelMode::ScaleDegrees) ==
          QStringLiteral("1"));
    CHECK(instrumentPitchClassLabel(60, aMinor, InstrumentLabelMode::ScaleDegrees) ==
          QStringLiteral("\u266D3"));
    CHECK(instrumentPitchClassLabel(65, fMajor, InstrumentLabelMode::ScaleDegrees) ==
          QStringLiteral("1"));
    CHECK(instrumentPitchClassLabel(71, fMajor, InstrumentLabelMode::ScaleDegrees) ==
          QStringLiteral("\u266D5"));

    // Finger labels differ for Fretboard vs Keyboard.
    CHECK(instrumentFingerLabel(Finger::None, InstrumentViewKind::Fretboard).isEmpty());
    CHECK(instrumentFingerLabel(Finger::Thumb, InstrumentViewKind::Fretboard) ==
          QStringLiteral("T"));
    CHECK(instrumentFingerLabel(Finger::Index, InstrumentViewKind::Fretboard) ==
          QStringLiteral("1"));
    CHECK(instrumentFingerLabel(Finger::Little, InstrumentViewKind::Fretboard) ==
          QStringLiteral("4"));
    CHECK(instrumentFingerLabel(Finger::Thumb, InstrumentViewKind::Keyboard) ==
          QStringLiteral("1"));
    CHECK(instrumentFingerLabel(Finger::Little, InstrumentViewKind::Keyboard) ==
          QStringLiteral("5"));

    // Scale pitch classes.
    const std::array<bool, 12> dMajorScale = instrumentScalePitchClasses(dMajor);
    // D(2), E(4), F#(6), G(7), A(9), B(11), C#(1)
    CHECK(dMajorScale == std::array<bool, 12>{false, true, true, false, true, false, true, true,
                                              false, true, false, true});
    const std::array<bool, 12> aMinorScale = instrumentScalePitchClasses(aMinor);
    // A(9), B(11), C(0), D(2), E(4), F(5), G(7)
    CHECK(aMinorScale == std::array<bool, 12>{true, false, true, false, true, true, false, true,
                                              false, true, false, true});

    // Chord pitch classes.
    auto hasPcs = [](std::string_view name, std::initializer_list<int> expected) {
        std::array<bool, 12> target{};
        for (const int pc : expected) {
            target[static_cast<std::size_t>(pc)] = true;
        }
        return instrumentChordPitchClasses(name) == target;
    };
    CHECK(hasPcs("C", {0, 4, 7}));
    CHECK(hasPcs("Am", {9, 0, 4}));
    CHECK(hasPcs("C5", {0, 7}));
    CHECK(hasPcs("Bdim", {11, 2, 5}));
    CHECK(hasPcs("Bdim7", {11, 2, 5, 8}));
    CHECK(hasPcs("C+", {0, 4, 8}));
    CHECK(hasPcs("C#m7b5", {1, 4, 7, 11}));
    CHECK(hasPcs("Cmaj7", {0, 4, 7, 11}));
    CHECK(hasPcs("Am(maj7)", {9, 0, 4, 8}));
    CHECK(hasPcs("G7", {7, 11, 2, 5}));
    CHECK(hasPcs("G7sus4", {7, 0, 2, 5}));
    CHECK(hasPcs("Csus2", {0, 2, 7}));
    CHECK(hasPcs("C6/9", {0, 4, 7, 9, 2}));
    CHECK(hasPcs("Gadd9", {7, 11, 2, 9}));
    CHECK(hasPcs("Cmaj7#11", {0, 4, 7, 11, 6}));
    CHECK(hasPcs("D/F#", {2, 6, 9}));
    CHECK(hasPcs("C/B", {0, 4, 7, 11}));
    // Spellings the overlay used to read its own way: the tones are core's, the
    // optional 11th of a 13th chord too.
    CHECK(hasPcs("CMaj7", {0, 4, 7, 11}));
    CHECK(hasPcs("CMAJ7", {0, 4, 7, 11}));
    CHECK(hasPcs("CmMaj7", {0, 3, 7, 11}));
    CHECK(hasPcs("CMin7", {0, 3, 7, 10}));
    CHECK(hasPcs("Cmi7", {0, 3, 7, 10}));
    CHECK(hasPcs("Cmi", {0, 3, 7}));
    CHECK(hasPcs("Am7/11", {9, 0, 4, 7}));
    CHECK(hasPcs("C69", {0, 4, 7, 9, 2}));
    CHECK(hasPcs("Cm69", {0, 3, 7, 9, 2}));
    CHECK(hasPcs("C5add9", {0, 7, 2}));
    CHECK(hasPcs("C13", {0, 4, 7, 10, 2, 5, 9}));
    CHECK(hasPcs("Cped", {0}));
    CHECK(hasPcs("Cbped/G", {11, 7}));
    // Names no chord is known by keep what is sure of them.
    CHECK(hasPcs("C2", {0}));
    CHECK(hasPcs("Cm(b6)/G", {0, 7}));
    CHECK(instrumentChordPitchClasses("N.C.") == std::array<bool, 12>{});

    // Latest chord symbol lookup across beats and measures.
    Song song;
    song.addTrack(makeGuitarTrack(0));
    song.appendMeasures(2);
    song.measureHeader(0).keySignature = dMajor;
    song.measureHeader(1).keySignature = dMajor;
    Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats = {
        makeBeat(NoteValue::Half, {frettedNote(staff, 0, 6, 0)}, ChordSymbol{.name = "Em7"}),
        makeBeat(NoteValue::Half, {frettedNote(staff, 0, 5, 0)}, ChordSymbol{.name = "A7"}),
    };
    staff.measure(1).voices[0].beats = {
        makeBeat(NoteValue::Whole, {frettedNote(staff, 1, 6, 5)}),
    };

    const InstrumentViewOptions scaleOpts{.labelMode = InstrumentLabelMode::ScaleDegrees,
                                          .overlayMode = InstrumentOverlayMode::Scale};
    const InstrumentSnapshot scaleSnap = instrumentSnapshot(
        song, nullptr, CaretPlace{.track = 0, .measure = 1, .beat = 0}, std::nullopt, scaleOpts);
    CHECK(scaleSnap.chordName == QStringLiteral("A7")); // it is told under the neck
    CHECK(scaleSnap.highlightedPitchClasses == dMajorScale);
    CHECK(scaleSnap.pitchClassLabels[2] == QStringLiteral("1"));

    const InstrumentViewOptions chordOpts{.overlayMode = InstrumentOverlayMode::Chord};
    // On measure 0 beat 0 -> Em7.
    const InstrumentSnapshot c0 = instrumentSnapshot(
        song, nullptr, CaretPlace{.track = 0, .measure = 0, .beat = 0}, std::nullopt, chordOpts);
    CHECK(c0.chordName == QStringLiteral("Em7"));
    CHECK(c0.highlightedPitchClasses == instrumentChordPitchClasses("Em7"));

    // On measure 1 beat 0 (no chord on measure 1) -> inherits latest A7 from measure 0 beat 1!
    const InstrumentSnapshot c1 = instrumentSnapshot(
        song, nullptr, CaretPlace{.track = 0, .measure = 1, .beat = 0}, std::nullopt, chordOpts);
    CHECK(c1.chordName == QStringLiteral("A7"));
    CHECK(c1.highlightedPitchClasses == instrumentChordPitchClasses("A7"));

    // During playback at 1.2 s (inside measure 0 second half) -> A7.
    const Sequence seq(song);
    const InstrumentSnapshot p1 =
        instrumentSnapshot(song, &seq, CaretPlace{.track = 0}, 1.2, chordOpts);
    CHECK(p1.chordName == QStringLiteral("A7"));

    // A track with no chords of its own is told the song's.
    song.addTrack(makePianoTrack());
    CHECK(instrumentSnapshot(song, nullptr, CaretPlace{.track = song.trackCount() - 1},
                             std::nullopt, {})
              .chordName == QStringLiteral("Em7"));
}

TEST_CASE("instrument_view: a neck fits its view, the capo is its nut and a left hand mirrors it",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeGuitarTrack(2));
    song.appendMeasures(1);
    const Staff& staff = song.track(0).staff(0);
    const InstrumentSnapshot snap =
        instrumentSnapshot(song, nullptr, CaretPlace{.track = 0}, std::nullopt, {});

    const FretboardGeometry geom = fretboardGeometry(snap, 1000.0, 240.0);
    REQUIRE(geom.fretCount == kDefaultFretCount);
    REQUIRE(geom.fretX.size() == static_cast<std::size_t>(kDefaultFretCount + 1));
    REQUIRE(geom.fretSlots.size() == geom.fretX.size());
    REQUIRE(geom.stringY.size() == 6);
    CHECK(geom.width == 1000.0);
    CHECK(geom.boardRect.right() == Approx(geom.fretX.back()));

    // However high and wide the view, the strings and the frets stay together;
    // where it is narrow the neck is wider than it, and its frets can be hit.
    const FretboardGeometry vast = fretboardGeometry(snap, 9000.0, 900.0);
    CHECK(vast.stringGap < 1.1 * kMostStringGap);
    CHECK(vast.width < 2000.0);
    const FretboardGeometry narrow = fretboardGeometry(snap, 300.0, 240.0);
    CHECK(narrow.width > 300.0);
    CHECK(narrow.fretSlots.back().right - narrow.fretSlots.back().left >= 22.0);

    // The frets get closer up the neck, unless they are drawn even.
    const FretboardGeometry even = fretboardGeometry(snap, 1000.0, 240.0, false, true);
    for (std::size_t f = 2; f < geom.fretSlots.size(); ++f) {
        const auto wide = [f](const FretboardGeometry& of) {
            return of.fretSlots[f].right - of.fretSlots[f].left;
        };
        CHECK(wide(geom) < geom.fretSlots[f - 1].right - geom.fretSlots[f - 1].left);
        CHECK(wide(even) == Approx(even.fretSlots[f - 1].right - even.fretSlots[f - 1].left));
    }

    // Every string and fret pressed is the note the staff writes there.
    const FretboardGeometry left = fretboardGeometry(snap, 1000.0, 240.0, true);
    CHECK(left.fretX.back() < left.fretX.front());
    CHECK(left.fretSlots[0].center() == Approx(1000.0 - geom.fretSlots[0].center()));
    for (int s = 1; s <= 6; ++s) {
        for (int f = 0; f <= kDefaultFretCount; ++f) {
            for (const FretboardGeometry& at : {geom, left}) {
                const auto hit =
                    hitFretboard(at, at.fretSlots[static_cast<std::size_t>(f)].center(),
                                 at.stringY[static_cast<std::size_t>(s - 1)]);
                REQUIRE(hit.has_value());
                CHECK(hit->string == s);
                CHECK(hit->fret == f);
                CHECK(hit->midi == staff.frettedNoteAt(0, s, f).pitch.midiNumber());
            }
        }
    }
    CHECK_FALSE(hitFretboard(geom, -10.0, geom.stringY[0]).has_value());
    CHECK_FALSE(hitFretboard(geom, 200.0, -50.0).has_value());
    CHECK_FALSE(hitFretboard(geom, 200.0, geom.stringY.back() + geom.stringGap).has_value());
    CHECK_FALSE(hitFretboard(geom, std::numeric_limits<double>::quiet_NaN(), 50.0).has_value());
    CHECK_FALSE(hitFretboard(geom, 200.0, std::numeric_limits<double>::quiet_NaN()).has_value());
}

TEST_CASE("instrument_view: the keys chosen move, and grow, to hold the passage",
          "[app][instrument_view]") {
    const auto holds = [](int chosen, int lowest, int highest) {
        const auto [first, count] = instrumentKeyRange(chosen, lowest, highest);
        CHECK(first >= 0);
        CHECK(first + count <= 128);
        CHECK(first <= lowest);
        CHECK(first + count > highest);
        return count;
    };
    CHECK(instrumentKeyRange(49, 128, -1) == std::pair{36, 49}); // no notes: C2 to C6
    CHECK(instrumentKeyRange(88, 60, 60) == std::pair{kPianoMinMidi, 88});
    CHECK(holds(49, 60, 72) == 49);
    CHECK(holds(25, 40, 52) == 25);
    CHECK(holds(25, 40, 90) == 61);
    CHECK(holds(49, 100, 120) == 49);
    CHECK(holds(49, 0, 20) == 49);
    CHECK(holds(0, 60, 64) == 25);
    CHECK(holds(25, 61, 85) == 49); // both its ends would be black
    // Its ends are white.
    for (const int chosen : {0, 25, 49, 61, 76, 88}) {
        for (int low = 24; low < 96; ++low) {
            const auto [first, count] = instrumentKeyRange(chosen, low, low + 7);
            CHECK_FALSE(Pitch::fromMidi(first).alter() != 0);
            CHECK_FALSE(Pitch::fromMidi(first + count - 1).alter() != 0);
        }
    }
}

TEST_CASE("instrument_view: keys, bars and cells lie in their view, and each is hit where it shows",
          "[app][instrument_view]") {
    for (const int program : {0, 12, 13, 11, 73, 71, 66, 56, 53}) {
        Song song;
        song.addTrack(program == 0 ? makePianoTrack() : makeTrack(program));
        song.appendMeasures(1);
        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {keyNote(67)}),
            makeBeat(NoteValue::Quarter, {keyNote(74)}),
        };
        const InstrumentSnapshot snap =
            instrumentSnapshot(song, nullptr, {.track = 0}, std::nullopt, {});
        CHECK(snap.lowest == 67);
        CHECK(snap.highest == 74);
        for (const double width : {420.0, 900.0, 1600.0}) {
            CAPTURE(program, width);
            const double height = instrumentLeastHeight(snap) + 20.0;
            const KeyboardGeometry geom = keyboardGeometry(snap, 49, width, height);
            REQUIRE(std::ssize(geom.keys) == geom.count);
            CHECK(geom.height <= height);
            CHECK(
                std::ranges::is_partitioned(geom.keys,
                                            [](const InstrumentKey& key) { return !key.sharp; }) !=
                (snap.kind == InstrumentViewKind::Wind || snap.kind == InstrumentViewKind::Voice));
            for (const InstrumentKey& key : geom.keys) {
                CHECK(key.rect.left() >= 0.0);
                CHECK(key.rect.right() <= geom.width);
                CHECK(key.rect.bottom() <= geom.height);
                // Low on a white key, where no black one covers it.
                CHECK(hitKeyboard(geom, key.rect.center().x(), key.rect.bottom() - 2.0) ==
                      key.midi);
            }
            CHECK_FALSE(hitKeyboard(geom, -1.0, 20.0).has_value());
            CHECK_FALSE(hitKeyboard(geom, geom.width + 1.0, 20.0).has_value());
            CHECK_FALSE(hitKeyboard(geom, std::numeric_limits<double>::quiet_NaN(), 20.0));
        }
    }
    CHECK(keyboardGeometry({}, 49, 0.0, 100.0).keys.empty());
}

TEST_CASE("instrument_view: a voice draws the four measures around the caret",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeTrack(53));
    song.appendMeasures(6);
    for (std::size_t m = 0; m < 6; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {
            makeBeat(NoteValue::Half, {keyNote(60 + static_cast<int>(m))}),
            makeBeat(NoteValue::Half, {keyNote(72)}),
        };
    }
    const auto at = [&](std::size_t measure, std::size_t beat) {
        return instrumentSnapshot(song, nullptr, {.track = 0, .measure = measure, .beat = beat},
                                  std::nullopt, {});
    };
    CHECK(at(1, 1).kind == InstrumentViewKind::Voice);
    CHECK(at(1, 1).passage.size() == 8);
    CHECK(at(1, 1).passageMeasures == 4);
    CHECK(at(1, 1).passageAt == 3);
    CHECK(at(1, 1).passage[3].at == Approx(1.5));
    CHECK(at(4, 0).passage.size() == 4); // the last two measures
    CHECK(at(4, 0).lowest == 64);
    CHECK(at(4, 0).passageAt == 0);
}
