// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure C++ unit tests for the fretboard and keyboard view model, change-tracked
// snapshot extraction, chord/scale overlays, labels, geometry, and hit-testing
// (ADR-0377).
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
using ghostnote::app::instrumentChordPitchClasses;
using ghostnote::app::instrumentFingerLabel;
using ghostnote::app::InstrumentLabelMode;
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
using ghostnote::app::keyboardMidiRange;
using ghostnote::app::kKeyboardDefaultMaxMidi;
using ghostnote::app::kKeyboardDefaultMinMidi;
using ghostnote::app::kMostStringGap;
using ghostnote::app::kPianoMaxMidi;
using ghostnote::app::kPianoMinMidi;
using ghostnote::app::maxNoteDuration;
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

TEST_CASE("instrument_view: options encode and decode handle defaults, round-trip, and malformed "
          "tokens",
          "[app][instrument_view]") {
    const InstrumentViewOptions defaults{};
    CHECK(defaults.encode().isEmpty());
    CHECK(InstrumentViewOptions::decode(QString{}) == defaults);
    CHECK(InstrumentViewOptions::decode(defaults.encode()) == defaults);

    const InstrumentViewOptions full{.showNextNotes = true,
                                     .showOtherTracks = true,
                                     .labelMode = InstrumentLabelMode::ScaleDegrees,
                                     .overlayMode = InstrumentOverlayMode::Chord,
                                     .leftHanded = true};
    const QString encoded = full.encode();
    CHECK(encoded == QStringLiteral("next=1;others=1;labels=degrees;overlay=chord;left=1"));
    CHECK(InstrumentViewOptions::decode(encoded) == full);

    const InstrumentViewOptions noteScale{.showNextNotes = false,
                                          .showOtherTracks = true,
                                          .labelMode = InstrumentLabelMode::NoteNames,
                                          .overlayMode = InstrumentOverlayMode::Scale,
                                          .leftHanded = false};
    CHECK(InstrumentViewOptions::decode(noteScale.encode()) == noteScale);

    // Malformed / unknown tokens are ignored while valid tokens are applied.
    const InstrumentViewOptions dirty = InstrumentViewOptions::decode(QStringLiteral(
        ";;;unknown=1;next=bogus;=1;labels=unknown;overlay=bad;left=true;labels=note-names;"
        "overlay=scale;others=1;"));
    CHECK_FALSE(dirty.showNextNotes);
    CHECK(dirty.showOtherTracks);
    CHECK(dirty.labelMode == InstrumentLabelMode::NoteNames);
    CHECK(dirty.overlayMode == InstrumentOverlayMode::Scale);
    CHECK(dirty.leftHanded);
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

    // Piano & Violin -> Keyboard.
    const InstrumentSnapshot piano =
        instrumentSnapshot(song, nullptr, CaretPlace{.track = 1, .staff = 1}, std::nullopt, {});
    CHECK(piano.kind == InstrumentViewKind::Keyboard);
    CHECK(piano.staff == 1);
    CHECK(piano.openStringMidis.empty());

    CHECK(instrumentSnapshot(song, nullptr, CaretPlace{.track = 3}, std::nullopt, {}).kind ==
          InstrumentViewKind::Keyboard);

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
                                  std::nullopt, {.showNextNotes = next});
    };
    // On a note, only that one unless the next is asked for.
    CHECK(at(0, 0).active.size() == 1);
    CHECK(at(0, 0).upcoming.empty());
    CHECK(at(0, 0, true).upcoming.size() == 2);
    // On a rest, the next one without asking; past the last note, nothing.
    CHECK(at(0, 1).active.empty());
    CHECK(at(0, 1).upcoming.size() == 2);
    CHECK(at(2, 0).upcoming.empty());

    // The hand, on the neck with the capo at 2: from the fifth fret it reaches
    // the eighth of the same measure, not the fifteenth, which is another place.
    CHECK(at(0, 0).hand == std::pair{7, 10});
    CHECK(at(0, 3).hand == std::pair{17, 20});
    CHECK_FALSE(at(2, 0).hand.has_value());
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
    CHECK(scaleSnap.chordName.isEmpty());
    CHECK(scaleSnap.highlightedPitchClasses == dMajorScale);
    CHECK(scaleSnap.overlayPitchClassLabels[2] == QStringLiteral("1"));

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
}

TEST_CASE("instrument_view: fretboard geometry, capo, left-handed mirroring, and hit-testing",
          "[app][instrument_view]") {
    Song song;
    song.addTrack(makeGuitarTrack(0));
    song.appendMeasures(1);
    const Staff& openStaff = song.track(0).staff(0);
    const InstrumentSnapshot snap =
        instrumentSnapshot(song, nullptr, CaretPlace{.track = 0}, std::nullopt, {});

    const FretboardGeometry geom = fretboardGeometry(snap, 800.0, 160.0, false);
    REQUIRE(geom.stringCount == 6);
    REQUIRE(geom.fretCount == kDefaultFretCount);
    REQUIRE(geom.fretX.size() == static_cast<std::size_t>(kDefaultFretCount + 1));
    REQUIRE(geom.fretSlots.size() == static_cast<std::size_t>(kDefaultFretCount + 1));
    REQUIRE(geom.stringY.size() == 6);
    CHECK(geom.capoRect.isEmpty());
    CHECK(!geom.nutRect.isEmpty());

    // However high the view, the strings stay together in the middle.
    const FretboardGeometry tall = fretboardGeometry(snap, 800.0, 600.0, false);
    CHECK(tall.stringY[1] - tall.stringY[0] == kMostStringGap);
    CHECK(tall.stringY.front() + tall.stringY.back() == 600.0);

    // Monotonic tapered fret spacing & top-to-bottom strings.
    for (int f = 1; f <= geom.fretCount; ++f) {
        CHECK(geom.fretX[static_cast<std::size_t>(f)] >
              geom.fretX[static_cast<std::size_t>(f - 1)]);
        if (f >= 2) {
            const auto& prev = geom.fretSlots[static_cast<std::size_t>(f - 1)];
            const auto& curr = geom.fretSlots[static_cast<std::size_t>(f)];
            CHECK((prev.right - prev.left) > (curr.right - curr.left));
        }
    }
    for (std::size_t s = 1; s < geom.stringY.size(); ++s) {
        CHECK(geom.stringY[s] > geom.stringY[s - 1]);
    }

    // Standard inlay dots including double 12 and 24.
    REQUIRE(geom.inlays.size() == 10);
    CHECK(geom.inlays[4].fret == 12);
    CHECK(geom.inlays[4].doubleDot);
    CHECK(geom.inlays[9].fret == 24);
    CHECK(geom.inlays[9].doubleDot);
    CHECK_FALSE(geom.inlays[0].doubleDot);

    // Every string and fret hit matches Staff::frettedNoteAt().
    for (int s = 1; s <= 6; ++s) {
        const double y = geom.stringY[static_cast<std::size_t>(s - 1)];
        for (int f = 0; f <= 24; f += 5) {
            const auto hit =
                hitFretboard(geom, geom.fretSlots[static_cast<std::size_t>(f)].center(), y);
            REQUIRE(hit.has_value());
            CHECK(hit->string == s);
            CHECK(hit->fret == f);
            CHECK(hit->midi == openStaff.frettedNoteAt(0, s, f).pitch.midiNumber());
        }
    }
    CHECK_FALSE(hitFretboard(geom, -10.0, geom.stringY[0]).has_value());
    CHECK_FALSE(hitFretboard(geom, 100.0, -50.0).has_value());
    CHECK_FALSE(hitFretboard(geom, std::numeric_limits<double>::quiet_NaN(), 50.0).has_value());

    // Capo = 2: frets behind capo return nullopt, open & capo slot give relative fret 0,
    // physical fret 5 gives relative fret 3.
    Song capoSong;
    capoSong.addTrack(makeGuitarTrack(2));
    capoSong.appendMeasures(1);
    const Staff& capoStaff = capoSong.track(0).staff(0);
    const InstrumentSnapshot capoSnap =
        instrumentSnapshot(capoSong, nullptr, CaretPlace{.track = 0}, std::nullopt, {});
    const FretboardGeometry capoGeom = fretboardGeometry(capoSnap, 800.0, 160.0, false);
    CHECK(!capoGeom.capoRect.isEmpty());
    CHECK(capoGeom.fretSlots[2].contains(capoGeom.capoRect.center().x()));

    const double s1Y = capoGeom.stringY[0];
    CHECK_FALSE(hitFretboard(capoGeom, capoGeom.fretSlots[1].center(), s1Y).has_value());
    const auto openHit = hitFretboard(capoGeom, capoGeom.fretSlots[0].center(), s1Y);
    const auto capoSlotHit = hitFretboard(capoGeom, capoGeom.fretSlots[2].center(), s1Y);
    REQUIRE(openHit.has_value());
    REQUIRE(capoSlotHit.has_value());
    CHECK(openHit->fret == 0);
    CHECK(capoSlotHit->fret == 0);
    CHECK(openHit->midi == capoStaff.frettedNoteAt(0, 1, 0).pitch.midiNumber());

    const auto f5Hit = hitFretboard(capoGeom, capoGeom.fretSlots[5].center(), s1Y);
    REQUIRE(f5Hit.has_value());
    CHECK(f5Hit->fret == 3);
    CHECK(f5Hit->midi == capoStaff.frettedNoteAt(0, 1, 3).pitch.midiNumber());

    // Left-handed mirrors X horizontally while keeping hitFretboard exact.
    const FretboardGeometry leftGeom = fretboardGeometry(capoSnap, 800.0, 160.0, true);
    CHECK(leftGeom.fretSlots[0].center() > 400.0);
    CHECK(leftGeom.fretX[24] < leftGeom.fretX[0]);
    CHECK(leftGeom.fretSlots[0].center() == Approx(800.0 - capoGeom.fretSlots[0].center()));
    const auto leftHit =
        hitFretboard(leftGeom, leftGeom.fretSlots[5].center(), leftGeom.stringY[0]);
    REQUIRE(leftHit.has_value());
    CHECK(*leftHit == *f5Hit);
}

TEST_CASE("instrument_view: keyboard range, geometry, and black-over-white hit-testing",
          "[app][instrument_view]") {
    InstrumentSnapshot snap;
    snap.kind = InstrumentViewKind::Keyboard;
    CHECK(keyboardMidiRange(snap) ==
          std::pair{kKeyboardDefaultMinMidi, kKeyboardDefaultMaxMidi}); // 36..84 (C2..C6)

    // Note below C2 (E1 = 28) expands down to C1 (24); note above C6 (G6 = 91) expands up to C7
    // (96).
    snap.active.push_back(InstrumentNote{.midi = 28});
    snap.upcoming.push_back(InstrumentNote{.midi = 91});
    CHECK(keyboardMidiRange(snap) == std::pair{24, 96});

    // Extreme notes clamp to 88-key piano range 21..108.
    snap.otherTracks.push_back(InstrumentNote{.midi = 5});
    snap.otherTracks.push_back(InstrumentNote{.midi = 125});
    CHECK(keyboardMidiRange(snap) == std::pair{kPianoMinMidi, kPianoMaxMidi});

    const KeyboardGeometry geom =
        keyboardGeometry(700.0, 120.0, 60, 72); // C4..C5: 8 white, 5 black
    REQUIRE(geom.whiteKeys.size() == 8);
    REQUIRE(geom.blackKeys.size() == 5);
    CHECK(geom.whiteKeys.front().rect.left() == Approx(0.0));
    CHECK(geom.whiteKeys.back().rect.right() == Approx(700.0));

    // Clicking upper area of C#4 hits black key 61 (not white C4/D4 behind it).
    const auto cs4 = std::ranges::find(geom.blackKeys, 61, &ghostnote::app::KeyboardKey::midi);
    REQUIRE(cs4 != geom.blackKeys.end());
    CHECK(hitKeyboard(geom, cs4->rect.center().x(), cs4->rect.center().y()) == 61);

    // Clicking below black key height at same X hits adjacent white key (60 or 62).
    const auto belowBlack = hitKeyboard(geom, cs4->rect.center().x(), 100.0);
    REQUIRE(belowBlack.has_value());
    CHECK((*belowBlack == 60 || *belowBlack == 62));

    // Clicking center of E4 (64) hits 64.
    const auto e4 = std::ranges::find(geom.whiteKeys, 64, &ghostnote::app::KeyboardKey::midi);
    REQUIRE(e4 != geom.whiteKeys.end());
    CHECK(hitKeyboard(geom, e4->rect.center().x(), e4->rect.center().y()) == 64);

    // Out-of-bounds or NaN returns nullopt.
    CHECK_FALSE(hitKeyboard(geom, -1.0, 20.0).has_value());
    CHECK_FALSE(hitKeyboard(geom, 701.0, 20.0).has_value());
    CHECK_FALSE(hitKeyboard(geom, 20.0, 121.0).has_value());
    CHECK_FALSE(hitKeyboard(geom, std::numeric_limits<double>::quiet_NaN(), 20.0).has_value());
}
