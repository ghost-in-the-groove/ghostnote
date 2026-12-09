// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A song that uses every part of the model with non-default values, shared by
// the native format's round-trip tests and the writer conformance suite (which
// checks that every part of it is named by one of its features).

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>

#include <utility>
#include <vector>

namespace ghostnote::testing {

namespace core = ghostnote::core;

inline core::Beat beat(const char* duration, std::vector<core::Note> notes = {}) {
    return core::Beat{.duration = *core::Duration::parse(duration), .notes = std::move(notes)};
}

inline core::Track preset(const char* id) {
    return core::Track::fromPreset(*core::findInstrumentPreset(id));
}

// A song that uses every part of the model with non-default values.
inline core::Song richSong() {
    using namespace core;
    Song song;
    song.info() = SongInfo{.title = "Étude \"No. 1\"",
                           .subtitle = "for guitar",
                           .artist = "Ghost",
                           .album = "Tests",
                           .words = "",
                           .music = "Ghost",
                           .copyright = "CC0",
                           .transcriber = "Ghostnote",
                           .notes = "line one\nline two"};
    song.setStartTempo(Tempo(72.5, Duration(NoteValue::Quarter, 1)));

    Track guitar("Lead",
                 Instrument{.name = "Electric Guitar (clean)",
                            .kind = InstrumentKind::Fretted,
                            .midiProgram = 27,
                            .writtenOffset = 12},
                 {Staff(Clef::Treble8vb, Tuning::preset("guitar-drop-d"), 2)});
    song.addTrack(std::move(guitar));
    song.addTrack(preset("five-string-bass"));
    song.addTrack(preset("piano"));
    song.addTrack(preset("drum-kit"));
    song.appendMeasures(5);
    song.track(0).setMix(TrackMix{.volume = 0.65, .pan = -0.5, .mute = false, .solo = true});
    song.track(3).setMix(TrackMix{.volume = 1.0, .pan = 0.0, .mute = true, .solo = false});
    song.setMixChanges(0, {{.measure = 1,
                            .offset = Fraction(3, 8),
                            .parameter = core::MixParameter::Volume,
                            .value = 0.25,
                            .gradual = true},
                           {.measure = 3, .parameter = core::MixParameter::Pan, .value = -0.75}});

    song.measureHeader(1).timeSignature = TimeSignature(6, 8);
    song.measureHeader(1).keySignature = KeySignature(-3, KeyMode::Minor);
    song.measureHeader(1).tempoChanges = {
        TempoChange{.offset = Fraction(0), .tempo = Tempo(60, Duration(NoteValue::Quarter, 1))},
        TempoChange{.offset = Fraction(3, 8), .tempo = Tempo(90), .gradual = true}};
    song.measureHeader(2).keySignature = KeySignature(4, KeyMode::Major);
    // |: 1 |1.2. 2 :|3. 3 |, played three times
    song.measureHeader(1).repeatStart = true;
    song.measureHeader(2).repeatTimes = 3;
    song.measureHeader(2).alternateEndings = 0b011;
    song.measureHeader(3).alternateEndings = 0b100;
    // Every sign on measure 0, what closes measure 1 on measure 1 (ADR-0049).
    song.measureHeader(0).segno = true;
    song.measureHeader(0).segnoSegno = true;
    song.measureHeader(0).coda = true;
    song.measureHeader(0).doubleCoda = true;
    song.measureHeader(1).fine = true;
    song.measureHeader(1).toCoda = true;
    song.measureHeader(1).toDoubleCoda = true;
    song.measureHeader(1).jump = JumpTo::SegnoSegno;
    song.measureHeader(1).jumpThen = JumpThen::DoubleCoda;
    song.measureHeader(2).section = "Chorus";
    song.measureHeader(4).doubleBar = true;
    song.measureHeader(0).tripletFeel = ghostnote::core::TripletFeel::DottedSixteenth;

    // Guitar, measure 0: every note effect, a chord, a tuplet and a second voice.
    Staff& lead = song.track(0).staff(0);
    Note bent = lead.frettedNote(3, 7);
    bent.effects.bend = BendCurve::bendRelease(200);
    bent.effects.vibrato = Vibrato::Wide;
    bent.effects.accent = Accent::Marcato;
    bent.effects.dynamic = Dynamic::FF;
    Note harmonic = lead.frettedNote(2, 12);
    harmonic.effects.harmonic = Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 120};
    harmonic.effects.letRing = true;
    Note slid = lead.frettedNote(1, 5, SpellingPreference::Flats);
    slid.effects.slideIn = SlideIn::FromBelow;
    slid.effects.slideOut = SlideOut::Legato;
    slid.effects.staccato = true;
    slid.effects.tenuto = true; // portato (ADR-0088)
    slid.effects.ghost = true;
    slid.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = 15};
    Note muted = lead.frettedNote(6, 0);
    muted.effects.palmMute = true;
    muted.effects.staccatissimo = true; // ADR-0094
    muted.effects.deadNote = true;
    muted.effects.velocity = NoteVelocity{.mode = VelocityMode::Value, .value = 110};
    Note hammer = lead.frettedNote(6, 2);
    hammer.effects.legatoFromPrevious = true;
    hammer.effects.trill = Trill{.semitones = 2, .speed = NoteValue::Sixteenth}; // ADR-0090
    muted.effects.ornament = ghostnote::core::Ornament::InvertedTurn;            // ADR-0091
    hammer.effects.fingering = ghostnote::core::Finger::Index;                   // ADR-0093
    hammer.effects.pluck = ghostnote::core::Finger::Ring;
    Note tied = lead.frettedNote(6, 2);
    tied.effects.tiedFromPrevious = true;
    Note semi = lead.frettedNote(4, 3);
    semi.effects.harmonic = Harmonic{.kind = HarmonicKind::Semi, .fretTenths = 32};

    Beat strummed = beat("8", {bent, harmonic, slid});
    strummed.effects.strum = Strum::Down;
    strummed.effects.pickStroke = PickStroke::Up;
    strummed.effects.whammyBar = BendCurve({{0, 0}, {100, -1200}});
    strummed.effects.tremoloPicking = NoteValue::ThirtySecond;
    strummed.effects.hairpin = Hairpin::Crescendo;
    auto& first = lead.measure(0).voices[0].beats;
    first = {strummed,   beat("8*3:2", {muted}), beat("8*3:2", {hammer}), beat("8*3:2", {tied}),
             beat("4."), beat("16..", {semi})};
    lead.measure(0).voices[2].beats = {beat("2"), beat("2")}; // voice 1 empty, voice 2 not
    // Grace notes (ADR-0079): a slide into the semi-harmonic beat's string,
    // then an on-beat dead note.
    Note graceSlide = lead.frettedNote(4, 1);
    graceSlide.effects.slideOut = SlideOut::Legato;
    Note graceDead = lead.frettedNote(4, 2);
    graceDead.effects.deadNote = true;
    first.back().graces = {
        Grace{.duration = Duration(NoteValue::Sixteenth), .notes = {graceSlide}},
        Grace{.duration = *Duration::parse("16*3:2"), .notes = {graceDead}, .onBeat = true}};
    // Chord symbols (ADR-0080): with a diagram, and a name alone on a rest.
    const ChordDiagram e7{.firstFret = 1, .frets = {0, 3, 1, 0, 2, 0}};
    first.front().chord = SharedOptional(ChordSymbol{.name = "E7", .diagram = e7});
    lead.measure(0).voices[2].beats[1].chord =
        SharedOptional(ChordSymbol{.name = "N.C.", .diagram = {}});
    // Beat text (ADR-0081).
    lead.measure(0).voices[2].beats[0].text = SharedOptional<std::string>("let ring");
    // Room before beats (ADR-0152): more, and less.
    lead.measure(0).voices[2].beats[0].room = 6;
    lead.measure(0).voices[2].beats[1].room = -3;
    // Lyrics (ADR-0084): a syllable joined to the next, a verse that sings
    // nothing there, a third verse held over the notes after it.
    first[1].lyrics = SharedOptional(std::vector<Syllable>{
        {.text = "be", .hyphen = true}, {}, {.text = "low", .hyphen = false, .extend = true}});

    // Bass with techniques, piano on both staves, drums by key; a breve somewhere.
    Staff& bass = song.track(1).staff(0);
    Beat slap = beat("4", {bass.frettedNote(5, 0)});
    slap.effects.bassTechnique = BassTechnique::Slap;
    Beat softer = beat("2", {bass.frettedNote(1, 3)});
    softer.effects.hairpin = Hairpin::Diminuendo;
    softer.effects.fermata = Fermata::Long; // ADR-0085
    softer.effects.slur = true;             // ADR-0086
    bass.measure(3).voices[0].beats = {slap, beat("4"), softer};
    bass.measure(3).voices[0].beats[1].effects.fermata = Fermata::Short; // over a rest
    song.track(2).staff(0).measure(2).voices[0].beats = {
        beat("1", {Note{.pitch = Pitch(Step::C, 0, 5)}, Note{.pitch = Pitch(Step::E, -1, 5)}})};
    song.track(2).staff(1).measure(2).voices[0].beats = {
        beat("1", {Note{.pitch = Pitch(Step::C, 1, 3)}})};
    // Octave lines on the piano, 15ma over its right hand (ADR-0089).
    song.track(2).staff(0).measure(2).voices[0].beats[0].effects.ottava = Ottava::QuindicesimaAlta;
    song.track(2).staff(1).measure(2).voices[0].beats[0].effects.ottava = Ottava::Bassa;
    // The sustain pedal under the left hand (ADR-0092).
    song.track(2).staff(1).measure(2).voices[0].beats[0].effects.pedal = Pedal::Change;
    song.track(2).staff(1).measure(2).voices[0].beats[0].effects.breath =
        ghostnote::core::Breath::Caesura; // ADR-0095
    // Clef changes, one on an empty measure at the end (ADR-0087).
    song.track(2).staff(1).measure(1).clef = Clef::Treble;
    song.track(2).staff(1).measure(4).clef = Clef::Tenor;
    // Measure repeats (ADR-0102): the bass repeats its last measure, the
    // piano's right hand the two before.
    using ghostnote::core::MeasureRepeat;
    bass.measure(4).repeat = MeasureRepeat::One;
    // The bass drops its low string to A for the last measure (ADR-0201).
    bass.measure(4).tuning = SharedOptional<Tuning>(*Tuning::parse("A0 E1 A1 D2 G2"));
    song.track(2).staff(0).measure(3).repeat = MeasureRepeat::TwoFirst;
    song.track(2).staff(0).measure(4).repeat = MeasureRepeat::TwoSecond;
    song.track(3).staff(0).measure(4).voices[0].beats = {
        beat("breve", {Note{.pitch = Pitch::fromMidi(36)}, Note{.pitch = Pitch::fromMidi(42)}})};
    // Layout settings (ADR-0153): US letter, looser, the last system stretched sooner.
    song.setLayoutSettings(LayoutSettings{
        .paperWidth = 215.9, .paperHeight = 279.4, .density = 120, .lastSystemFill = 0.8});
    // Layout adjustments (ADR-0152): the song's, and the bass's own.
    std::vector<MeasureLayout> layouts(5);
    layouts[2].breakBefore = Break::System;
    layouts[4] = MeasureLayout{.breakBefore = Break::Page, .spacing = 120};
    song.setMeasureLayouts(LayoutScope::song(), MeasureLayouts(layouts));
    std::vector<MeasureLayout> bassLayouts(5);
    bassLayouts[3].breakBefore = Break::Keep;
    song.setMeasureLayouts(LayoutScope::ofTrack(1), MeasureLayouts(bassLayouts));
    return song;
}

} // namespace ghostnote::testing
