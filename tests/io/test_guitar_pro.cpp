// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/guitar_pro.hpp>

#include <catch2/catch_test_macros.hpp>
#include <miniz.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using core::Duration;
using core::NoteValue;
using ghostnote::io::importGpif;
using ghostnote::io::importGuitarPro;
using ghostnote::io::importGuitarProFile;
using ghostnote::io::ImportResult;

namespace {

std::filesystem::path corpusDir() {
    return std::filesystem::path(GHOSTNOTE_CORPUS_DIR) / "gp";
}

ImportResult load(const std::string& name) {
    auto result = importGuitarProFile(corpusDir() / name);
    if (!result) {
        FAIL(result.error().message);
    }
    return *result;
}

std::vector<std::uint8_t> zipOf(const std::vector<std::pair<std::string, std::string>>& entries) {
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_heap(&zip, 0, 4096) != 0);
    for (const auto& [name, content] : entries) {
        REQUIRE(mz_zip_writer_add_mem(&zip, name.c_str(), content.data(), content.size(),
                                      static_cast<mz_uint>(MZ_DEFAULT_LEVEL)) != 0);
    }
    void* buffer = nullptr;
    std::size_t size = 0;
    REQUIRE(mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size) != 0);
    const auto* begin = static_cast<const std::uint8_t*>(buffer);
    std::vector<std::uint8_t> bytes(begin, begin + size);
    mz_free(buffer);
    mz_zip_writer_end(&zip);
    return bytes;
}

std::vector<std::uint8_t> bytesOf(std::string_view text) {
    return {text.begin(), text.end()};
}

// A one-track GPIF score: a guitar in standard tuning with `capo`, one 4/4 bar
// whose only voice holds `beats`, and the given notes, rhythms and tempos.
std::string guitarScore(int capo, const std::string& beats, const std::string& notes,
                        const std::string& rhythms, const std::string& tempos = "") {
    return R"(<?xml version="1.0" encoding="utf-8"?><GPIF><Score><Title><![CDATA[T]]></Title></Score>)"
           "<MasterTrack><Tracks>0</Tracks><Automations>" +
           tempos +
           "</Automations></MasterTrack><Tracks><Track id=\"0\"><Name><![CDATA[Gtr]]></Name>"
           "<InstrumentSet><Name>Electric Guitar</Name><Type>electricGuitar</Type></InstrumentSet>"
           "<Transpose><Chromatic>0</Chromatic><Octave>-1</Octave></Transpose>"
           "<Sounds><Sound><MIDI><Program>27</Program></MIDI></Sound></Sounds><Staves><Staff>"
           "<Properties><Property name=\"CapoFret\"><Fret>" +
           std::to_string(capo) +
           "</Fret></Property><Property name=\"Tuning\"><Pitches>40 45 50 55 59 64</Pitches>"
           "</Property></Properties></Staff></Staves></Track></Tracks><MasterBars><MasterBar>"
           "<Key><AccidentalCount>0</AccidentalCount><Mode>Major</Mode></Key><Time>4/4</Time>"
           "<Bars>0</Bars></MasterBar></MasterBars><Bars><Bar id=\"0\"><Clef>G2</Clef>"
           "<Voices>0 -1 -1 -1</Voices></Bar></Bars><Voices><Voice id=\"0\"><Beats>" +
           beats + "</Beats></Voice></Voices><Beats>" + notes + "</Beats><Notes>" +
           R"(<Note id="0"><Properties><Property name="Fret"><Fret>3</Fret></Property>)"
           R"(<Property name="String"><String>0</String></Property></Properties></Note>)"
           "</Notes><Rhythms>" +
           rhythms + "</Rhythms></GPIF>";
}

// A one-track score as Guitar Pro writes it for any instrument: the staff has a
// tuning (a guitar's when the instrument has no strings) and the note a string,
// a fret and its MIDI pitch (E5: the highest string at fret 12).
std::string trackScore(int program) {
    return R"(<GPIF><Score /><MasterTrack><Tracks>0</Tracks></MasterTrack><Tracks>)"
           R"(<Track id="0"><Name><![CDATA[T]]></Name><Sounds><Sound><MIDI><Program>)" +
           std::to_string(program) +
           R"(</Program></MIDI></Sound></Sounds><Staves><Staff><Properties>)"
           R"(<Property name="Tuning"><Pitches>40 45 50 55 59 64</Pitches></Property>)"
           R"(</Properties></Staff></Staves></Track></Tracks><MasterBars><MasterBar>)"
           R"(<Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars><Bars><Bar id="0">)"
           R"(<Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar></Bars><Voices><Voice id="0">)"
           R"(<Beats>0</Beats></Voice></Voices><Beats><Beat id="0"><Rhythm ref="0"/>)"
           R"(<Notes>0</Notes></Beat></Beats><Notes><Note id="0"><Properties>)"
           R"(<Property name="String"><String>5</String></Property>)"
           R"(<Property name="Fret"><Fret>12</Fret></Property>)"
           R"(<Property name="Midi"><Number>76</Number></Property></Properties></Note></Notes>)"
           R"(<Rhythms><Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm></Rhythms></GPIF>)";
}

// Guitar Pro's PartConfiguration for a full score whose tracks show `flags`
// (1 standard notation, 2 tablature): the number of score views, then for each
// view a byte, its number of tracks and a byte per track; numbers are big-endian.
std::string partConfiguration(std::initializer_list<std::uint8_t> flags) {
    std::string bytes{0, 0, 0, 1, 0, 0, 0, 0, static_cast<char>(flags.size())};
    for (const std::uint8_t flag : flags) {
        bytes.push_back(static_cast<char>(flag));
    }
    return bytes + std::string(4, '\0'); // the score view on screen
}

} // namespace

TEST_CASE("Guitar Pro: a guitar keeps its tuning, capo, fret positions and techniques",
          "[io][guitarpro]") {
    const ImportResult result = load("guitar-techniques.gp");
    const core::Song& song = result.song;
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{
              "Lead Guitar: chords missing from the diagram collection dropped (measure 2)"});
    // |: 1 |1.2. 2 :|3. 3 |, played three times
    CHECK(song.measureHeader(0).repeatStart);
    CHECK(song.measureHeader(1).repeatTimes == 3);
    CHECK(song.measureHeader(1).alternateEndings == 0b011);
    CHECK(song.measureHeader(2).alternateEndings == 0b100);
    CHECK(song.playOrder() == std::vector<std::size_t>{0, 1, 0, 1, 0, 2});
    CHECK(core::validate(song).empty());
    CHECK(song.info().title == "Corpus Guitar Techniques");
    CHECK(song.info().transcriber == "Ghostnote contributors");
    CHECK(song.startTempo() == core::Tempo(100));
    REQUIRE(song.measureHeader(1).tempoChanges.size() == 1);
    CHECK(song.measureHeader(1).tempoChanges[0].offset == core::Fraction(1, 2));
    CHECK(song.measureHeader(1).tempoChanges[0].tempo == core::Tempo(80));
    CHECK(song.measureHeader(0).keySignature == core::KeySignature(1, core::KeyMode::Major));
    CHECK(song.measureHeader(2).timeSignature == core::TimeSignature(3, 4));

    REQUIRE(song.trackCount() == 1);
    const core::Track& guitar = song.track(0);
    CHECK(guitar.name() == "Lead Guitar");
    CHECK(guitar.instrument() ==
          core::Instrument{.name = "Electric Guitar",
                           .kind = core::InstrumentKind::Fretted,
                           .midiProgram = 27,
                           .writtenOffset = 12,
                           .gpSounds = core::SharedOptional<core::GpSounds>(
                               core::GpSounds{{27, {}, "Electric Guitar"}})});
    const core::Staff& staff = guitar.staff(0);
    CHECK(staff.clef() == core::Clef::Treble8vb);
    CHECK(staff.capo() == 2);
    REQUIRE(staff.tuning().has_value());
    CHECK(staff.tuning()->toString() == "D2 A2 D3 G3 B3 E4");

    // Bar 1: palm-muted open low string (E2 with the capo), a triplet with a
    // hammer-on, a bent note with vibrato, a natural harmonic left ringing.
    const auto& bar1 = staff.measure(0).voices[0].beats;
    REQUIRE(bar1.size() == 6);
    CHECK(bar1[0].notes[0].pitch.midiNumber() == 40);
    CHECK(bar1[0].notes[0].position == core::FretPosition{.string = 6, .fret = 0});
    CHECK(bar1[0].notes[0].effects.palmMute);
    CHECK(bar1[1].duration == Duration(NoteValue::Eighth, 0, core::Tuplet(3, 2)));
    CHECK(bar1[2].notes[0].position == core::FretPosition{.string = 5, .fret = 2});
    CHECK(bar1[2].notes[0].effects.legatoFromPrevious);
    CHECK(bar1[4].notes[0].effects.bend ==
          core::BendCurve({{.position = 0, .cents = 0}, {.position = 60, .cents = 200}}));
    CHECK(bar1[4].notes[0].effects.vibrato == core::Vibrato::Slight);
    CHECK(bar1[5].notes[0].effects.harmonic ==
          core::Harmonic{.kind = core::HarmonicKind::Natural, .fretTenths = 120});
    CHECK(bar1[5].notes[0].effects.letRing);
    // A crescendo over the last two beats.
    CHECK(bar1[3].effects.hairpin == core::Hairpin::None);
    CHECK(bar1[4].effects.hairpin == core::Hairpin::Crescendo);
    CHECK(bar1[5].effects.hairpin == core::Hairpin::Crescendo);

    // Bar 2: a tie, then a dead note with an accent, louder.
    const auto& bar2 = staff.measure(1).voices[0].beats;
    CHECK(bar2[1].notes[0].effects.tiedFromPrevious);
    CHECK(bar2[1].notes[0].effects.dynamic == core::Dynamic::F);
    CHECK(bar2[2].notes[0].effects.deadNote);
    CHECK(bar2[2].notes[0].effects.accent == core::Accent::Accent);
    CHECK(bar2[2].notes[0].effects.dynamic == core::Dynamic::FF);

    // Bar 3: an eighth grace note two frets up on its string leads into a
    // dotted, staccato, downstroked note that slides to the next (ADR-0079).
    const auto& bar3 = staff.measure(2).voices[0].beats;
    REQUIRE(bar3.size() == 3);
    REQUIRE(bar3[0].graces.size() == 1);
    const core::Grace& grace = bar3[0].graces[0];
    CHECK(grace.duration == Duration(NoteValue::Eighth));
    CHECK_FALSE(grace.onBeat);
    REQUIRE(grace.notes.size() == 1);
    CHECK(grace.notes[0].position->string == bar3[0].notes[0].position->string);
    CHECK(grace.notes[0].position->fret == 7);
    CHECK(grace.notes[0].pitch.midiNumber() == bar3[0].notes[0].pitch.midiNumber() + 2);
    CHECK(bar3[0].duration == Duration(NoteValue::Quarter, 1));
    CHECK(bar3[0].effects.pickStroke == core::PickStroke::Down);
    CHECK(bar3[0].notes[0].effects.slideOut == core::SlideOut::Shift);
    CHECK(bar3[0].notes[0].effects.staccato);
    CHECK(bar3[2].isRest());
    // A diminuendo (a "decrescendo" in the file) over the two notes.
    CHECK(bar3[0].effects.hairpin == core::Hairpin::Diminuendo);
    CHECK(bar3[1].effects.hairpin == core::Hairpin::Diminuendo);
    CHECK(bar3[2].effects.hairpin == core::Hairpin::None);
}

TEST_CASE("Guitar Pro: chords come from the staff's diagram collection", "[io][guitarpro]") {
    // ADR-0080. A diagram counts its strings from the lowest; the model from
    // string 1, the highest.
    constexpr std::int8_t x = core::ChordDiagram::kMuted;
    const ImportResult result = load("guitar-techniques.gp");
    const core::Staff& staff = result.song.track(0).staff(0);
    const auto& bar1 = staff.measure(0).voices[0].beats;
    const auto& bar2 = staff.measure(1).voices[0].beats;
    const auto& bar3 = staff.measure(2).voices[0].beats;
    REQUIRE(bar1[0].chord);
    CHECK(*bar1[0].chord == core::ChordSymbol{.name = "D5",
                                              .diagram = core::ChordDiagram{
                                                  .firstFret = 1, .frets = {x, x, x, 0, 0, 0}}});
    CHECK_FALSE(bar1[1].chord);
    REQUIRE(bar2[0].chord);
    CHECK(*bar2[0].chord == core::ChordSymbol{.name = "A",
                                              .diagram = core::ChordDiagram{
                                                  .firstFret = 2, .frets = {0, 2, 2, 2, 0, x}}});
    CHECK_FALSE(bar2[2].chord); // its diagram is missing
    // The beat after the grace note names the first chord again: one symbol.
    REQUIRE(bar3[0].chord);
    CHECK(&*bar3[0].chord == &*bar1[0].chord);
}

TEST_CASE("Guitar Pro: a band keeps its instruments, staves, voices and drums", "[io][guitarpro]") {
    const ImportResult result = load("band.gp");
    const core::Song& song = result.song;
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"Clarinet: short voices filled with rests (measure 2)"});
    CHECK(core::validate(song).empty());
    CHECK(song.info().words == "Ghost in the Groove");

    // The mixer: the channel strip's volume and pan, or the automation that
    // sets them at the start; the clarinet's later one is a mix change
    // halfway through measure 2 (ADR-0191).
    REQUIRE(song.trackCount() == 4);
    CHECK(song.track(0).mix() == core::TrackMix{.volume = 0.7, .pan = -0.4});
    CHECK(song.track(1).mix() == core::TrackMix{.volume = 0.795, .pan = 0.0});
    CHECK(song.track(2).mix() == core::TrackMix{.volume = 0.9, .pan = 0.0});
    CHECK(song.track(3).mix() == core::TrackMix{.volume = 0.6, .pan = 0.5});
    CHECK(song.track(3).mixChanges() ==
          std::vector<core::MixChange>{
              {.measure = 1,
               .offset = song.measureHeader(1).timeSignature.measureLength() * core::Fraction(1, 2),
               .parameter = core::MixParameter::Volume,
               .value = 0.8}});
    CHECK(song.track(0).mixChanges().empty());
    CHECK(song.info().music == "Ghost in the Groove");
    REQUIRE(song.measureHeader(1).tempoChanges.size() == 1);
    CHECK(song.measureHeader(1).tempoChanges[0].tempo ==
          core::Tempo(60, Duration(NoteValue::Quarter, 1)));
    CHECK(song.measureHeader(1).tempoChanges[0].gradual); // linear, with nowhere to go
    REQUIRE(song.trackCount() == 4);

    const core::Track& bass = song.track(0);
    CHECK(bass.instrument().kind == core::InstrumentKind::Fretted);
    CHECK(bass.staff(0).clef() == core::Clef::Bass8vb);
    CHECK(bass.staff(0).tuning()->toString() == "E1 A1 D2 G2");
    CHECK(bass.staff(0).measure(0).voices[0].beats[0].notes[0].position ==
          core::FretPosition{.string = 4, .fret = 1});

    const core::Track& piano = song.track(1);
    // Guitar Pro's default tunings on the piano and the clarinet are not theirs.
    CHECK(piano.instrument().kind == core::InstrumentKind::Keyboard);
    REQUIRE(piano.staffCount() == 2);
    CHECK_FALSE(piano.staff(0).isFretted());
    CHECK_FALSE(piano.staff(1).isFretted());
    CHECK(piano.staff(1).clef() == core::Clef::Bass);
    const core::Measure& right = piano.staff(0).measure(0);
    CHECK(right.voices[0].beats[0].notes.size() == 3);
    CHECK(right.voices[0].beats[1].notes[0].pitch == core::Pitch(core::Step::B, -1, 4));
    CHECK(right.voices[1].beats[0].notes[0].pitch.midiNumber() == 77);
    // Rolled chords: upwards sounds from the lowest note, as a downstroke does.
    CHECK(right.voices[0].beats[0].effects.strum == core::Strum::Down);
    CHECK(right.voices[0].beats[1].effects.strum == core::Strum::None);
    CHECK(piano.staff(0).measure(1).voices[0].beats[0].effects.strum == core::Strum::Up);
    // A guitar chord over the piano keeps the diagram's own six strings (ADR-0080).
    REQUIRE(right.voices[0].beats[0].chord);
    CHECK(*right.voices[0].beats[0].chord ==
          core::ChordSymbol{.name = "F",
                            .diagram =
                                core::ChordDiagram{.firstFret = 1, .frets = {1, 1, 2, 3, 3, 1}}});

    // Drum notes name the kit's articulations: hi-hat, kick, snare.
    const core::Track& drums = song.track(2);
    CHECK(drums.instrument().kind == core::InstrumentKind::Percussion);
    CHECK(drums.staff(0).clef() == core::Clef::Percussion);
    const auto& kit = drums.staff(0).measure(0).voices[0].beats;
    REQUIRE(kit.size() == 8);
    CHECK(kit[0].notes[0].pitch.midiNumber() == 42);
    CHECK(kit[0].notes[1].pitch.midiNumber() == 36);
    CHECK(kit[2].notes[1].pitch.midiNumber() == 38);

    // A B-flat clarinet: notes given only by their concert pitch, spelled as written.
    const core::Track& clarinet = song.track(3);
    CHECK(clarinet.instrument().writtenOffset == 2);
    CHECK(clarinet.instrument().kind == core::InstrumentKind::Pitched);
    CHECK_FALSE(clarinet.staff(0).isFretted());
    const auto& horn = clarinet.staff(0).measure(0).voices[0].beats;
    CHECK(horn[0].notes[0].pitch == core::Pitch(core::Step::B, -1, 4));
    CHECK(horn[2].notes[0].pitch == core::Pitch(core::Step::E, -1, 5));
    CHECK(clarinet.staff(0).measure(1).voices[0].beats.back().isRest());
    // The lyrics Guitar Pro dispatched to the clarinet's beats (ADR-0084).
    using Verses = std::vector<core::Syllable>;
    REQUIRE(horn[1].lyrics);
    CHECK(*horn[1].lyrics == Verses{{.text = "a", .hyphen = true}});
    REQUIRE(horn[2].lyrics);
    CHECK(*horn[2].lyrics == Verses{{.text = "long", .hyphen = false}});
}

TEST_CASE("Guitar Pro: a tuning that is never shown is dropped unless the instrument is fretted",
          "[io][guitarpro]") {
    // Guitar Pro gives every track a tuning, a flute's too. Its part
    // configuration says which tracks the full score shows as tablature.
    const auto open = [](int program, const std::string& parts) {
        std::vector<std::pair<std::string, std::string>> entries{
            {"Content/score.gpif", trackScore(program)}};
        if (!parts.empty()) {
            entries.emplace_back("Content/PartConfiguration", parts);
        }
        const auto imported = importGuitarPro(zipOf(entries));
        REQUIRE(imported.has_value());
        CHECK(imported->warnings.empty());
        return imported->song.track(0);
    };
    constexpr int kFlute = 73;
    constexpr int kGuitar = 27;

    // A flute shown as notation only: the tuning is not its own.
    const core::Track flute = open(kFlute, partConfiguration({1}));
    CHECK(flute.instrument().kind == core::InstrumentKind::Pitched);
    CHECK_FALSE(flute.staff(0).isFretted());
    CHECK(flute.staff(0).clef() == core::Clef::Treble);
    const core::Note& note = flute.staff(0).measure(0).voices[0].beats[0].notes[0];
    CHECK(note.pitch.midiNumber() == 76);
    CHECK_FALSE(note.position.has_value());

    // A guitar shown as notation only keeps its strings and frets.
    const core::Track guitar = open(kGuitar, partConfiguration({1}));
    CHECK(guitar.instrument().kind == core::InstrumentKind::Fretted);
    REQUIRE(guitar.staff(0).isFretted());
    CHECK(guitar.staff(0).measure(0).voices[0].beats[0].notes[0].position ==
          core::FretPosition{.string = 1, .fret = 12});

    // Shown as tablature, without a part configuration, or with one that does
    // not fit the score, the tuning stays.
    CHECK(open(kFlute, partConfiguration({3})).staff(0).isFretted());
    CHECK(open(kFlute, partConfiguration({2})).staff(0).isFretted());
    CHECK(open(kFlute, "").staff(0).isFretted());
    CHECK(open(kFlute, partConfiguration({1, 1})).staff(0).isFretted());
    CHECK(open(kFlute, std::string("\0\0\0\1\0\0\0", 7)).staff(0).isFretted());
}

TEST_CASE("Guitar Pro: directions become signs and jumps", "[io][guitarpro]") {
    // 1 | 2 segno | 3 segno segno | 4 da coda, da double coda
    // | 5 D.S.S. al Double Coda | 6 coda | 7 double coda (ADR-0049)
    const ImportResult result = load("double-coda.gp");
    const core::Song& song = result.song;
    CHECK(result.warnings.empty());
    CHECK(song.measureHeader(1).segno);
    CHECK(song.measureHeader(2).segnoSegno);
    CHECK(song.measureHeader(3).toCoda);
    CHECK(song.measureHeader(3).toDoubleCoda);
    CHECK(song.measureHeader(4).jump == core::JumpTo::SegnoSegno);
    CHECK(song.measureHeader(4).jumpThen == core::JumpThen::DoubleCoda);
    CHECK(song.measureHeader(5).coda);
    CHECK(song.measureHeader(6).doubleCoda);
    CHECK(song.playOrder() == std::vector<std::size_t>{0, 1, 2, 3, 4, 2, 3, 6});
    // Sections are named by their text, or by their letter without one (ADR-0062).
    CHECK(song.measureHeader(0).section == "Intro");
    CHECK(song.measureHeader(1).section.empty());
    CHECK(song.measureHeader(5).section == "B");
    // A double barline closes the measure before it (ADR-0103).
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        CAPTURE(m);
        CHECK(song.measureHeader(m).doubleBar == (m == 4));
    }
}

TEST_CASE("Guitar Pro: frets count from the capo", "[io][guitarpro]") {
    const std::string beat = R"(<Beat id="0"><Rhythm ref="0"/><Notes>0</Notes></Beat>)";
    const std::string whole = R"(<Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>)";
    const auto imported = importGpif(guitarScore(5, "0", beat, whole));
    REQUIRE(imported.has_value());
    const core::Note& note =
        imported->song.track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
    CHECK(note.position == core::FretPosition{.string = 6, .fret = 3});
    CHECK(note.pitch.midiNumber() == 40 + 5 + 3);
}

TEST_CASE("Guitar Pro 6: a note without strings is its pitch class and octave", "[io][guitarpro]") {
    // Tone and Octave, spelled with the note's Accidental, or in the key for
    // a natural that is not a white key and for a note without one.
    const ImportResult result = load("pitched-v6.gpx");
    CHECK(result.warnings.empty());
    CHECK(core::validate(result.song).empty());
    const core::Staff& staff = result.song.track(0).staff(0);
    CHECK_FALSE(staff.isFretted());
    const auto pitches = [&](std::size_t m) {
        std::vector<core::Pitch> found;
        for (const core::Beat& beat : staff.measure(m).voices[0].beats) {
            REQUIRE(beat.notes.size() == 1);
            CHECK_FALSE(beat.notes[0].position.has_value());
            found.push_back(beat.notes[0].pitch);
        }
        return found;
    };
    using core::Pitch;
    using core::Step;
    CHECK(pitches(0) == std::vector{Pitch(Step::C, 0, 5), Pitch(Step::E, -1, 5),
                                    Pitch(Step::F, 1, 5), Pitch(Step::A, 0, 4)});
    CHECK(pitches(1) == std::vector{Pitch(Step::B, -1, 4), Pitch(Step::C, -1, 5),
                                    Pitch(Step::B, 1, 4), Pitch(Step::G, 0, 4)});
}

TEST_CASE("Guitar Pro: a bar whose clef differs from the bar before changes it",
          "[io][guitarpro][clef]") {
    // ADR-0087: the change keeps the staff's octave (the guitar's treble clef
    // sounds an octave down, and so does its bass clef); a neutral clef on a
    // pitched staff is dropped.
    const std::string beat = R"(<Beat id="0"><Rhythm ref="0"/><Notes>0</Notes></Beat>)";
    const std::string whole = R"(<Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>)";
    std::string score = guitarScore(0, "0", beat, whole);
    const std::array clefs{"F4", "F4", "G2", "Neutral"};
    std::string masterBars;
    std::string bars;
    for (std::size_t m = 1; m <= clefs.size(); ++m) {
        masterBars += std::format("<MasterBar><Time>4/4</Time><Bars>{}</Bars></MasterBar>", m);
        bars += std::format(R"(<Bar id="{}"><Clef>{}</Clef><Voices>-1 -1 -1 -1</Voices></Bar>)", m,
                            clefs[m - 1]);
    }
    score.insert(score.find("</MasterBars>"), masterBars);
    score.insert(score.find("</Bars><Voices>"), bars);
    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    const core::Staff& staff = imported->song.track(0).staff(0);
    REQUIRE(imported->song.measureCount() == 5);
    CHECK(staff.clef() == core::Clef::Treble8vb);
    CHECK(staff.measure(0).clef == std::nullopt);
    CHECK(staff.measure(1).clef == core::Clef::Bass8vb);
    CHECK(staff.measure(2).clef == std::nullopt);
    CHECK(staff.measure(3).clef == core::Clef::Treble8vb);
    CHECK(staff.measure(4).clef == std::nullopt);
    CHECK(ghostnote::core::toStrings(imported->warnings) ==
          std::vector<std::string>{"Gtr: clef changes dropped (measure 5)"});
}

TEST_CASE("Guitar Pro: a master bar's TripletFeel is its triplet feel", "[io][guitarpro][feel]") {
    // ADR-0104; a feel Ghostnote does not know plays straight.
    const std::string beat = R"(<Beat id="0"><Rhythm ref="0"/><Notes>0</Notes></Beat>)";
    const std::string whole = R"(<Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>)";
    std::string score = guitarScore(0, "0", beat, whole);
    const std::array feels{"Triplet8th",  "Triplet16th",  "Dotted8th",     "Dotted16th",
                           "Scottish8th", "Scottish16th", "NoTripletFeel", "Quintuplet8th"};
    std::string masterBars;
    std::string bars;
    for (std::size_t m = 1; m <= feels.size(); ++m) {
        masterBars += std::format(
            "<MasterBar><Time>4/4</Time><Bars>{}</Bars><TripletFeel>{}</TripletFeel></MasterBar>",
            m, feels[m - 1]);
        bars += std::format(R"(<Bar id="{}"><Clef>G2</Clef><Voices>-1 -1 -1 -1</Voices></Bar>)", m);
    }
    score.insert(score.find("</MasterBars>"), masterBars);
    score.insert(score.find("</Bars><Voices>"), bars);
    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.measureCount() == 9);
    using core::TripletFeel;
    const std::array expected{TripletFeel::None,
                              TripletFeel::Eighth,
                              TripletFeel::Sixteenth,
                              TripletFeel::DottedEighth,
                              TripletFeel::DottedSixteenth,
                              TripletFeel::ScottishEighth,
                              TripletFeel::ScottishSixteenth,
                              TripletFeel::None,
                              TripletFeel::None};
    for (std::size_t m = 0; m < expected.size(); ++m) {
        CAPTURE(m);
        CHECK(imported->song.measureHeader(m).tripletFeel == expected[m]);
    }
    CHECK(ghostnote::core::toStrings(imported->warnings) ==
          std::vector<std::string>{"triplet feel dropped (measure 9)"});
}

TEST_CASE("Guitar Pro: a master bar's fermatas hold the beats at their offsets",
          "[io][guitarpro]") {
    // ADR-0276: fermatas stand over every track at an offset in quarter
    // notes, on the beats that start there, or on those holding it when none
    // does; Medium is a normal fermata, and two on one beat keep the longer.
    const ImportResult result = load("fermatas.gp");
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"fermatas on no beat dropped (measure 2)"});
    CHECK(core::validate(result.song).empty());
    using core::Fermata;
    const auto held = [&](std::size_t track, std::size_t m) {
        std::vector<Fermata> found;
        for (const core::Beat& beat :
             result.song.track(track).staff(0).measure(m).voices[0].beats) {
            found.push_back(beat.effects.fermata);
        }
        return found;
    };
    CHECK(held(0, 0) == std::vector{Fermata::Short, Fermata::None, Fermata::None, Fermata::Long});
    CHECK(held(1, 0) == std::vector{Fermata::Short, Fermata::Normal, Fermata::None, Fermata::None,
                                    Fermata::None, Fermata::None, Fermata::Long, Fermata::None});
    CHECK(held(0, 1) == std::vector{Fermata::Normal, Fermata::None});
    CHECK(held(1, 1) == std::vector{Fermata::Normal});
}

TEST_CASE("Guitar Pro: a beat's Legato is its slur", "[io][guitarpro]") {
    // ADR-0086: a beat a slur leaves (origin) is slurred to the next one.
    const ImportResult result = load("slurs.gp");
    CHECK(result.warnings.empty());
    const core::Staff& staff = result.song.track(0).staff(0);
    const auto slurred = [&](std::size_t m) {
        std::vector<bool> found;
        for (const core::Beat& beat : staff.measure(m).voices[0].beats) {
            found.push_back(beat.effects.slur);
        }
        return found;
    };
    CHECK(slurred(0) == std::vector{true, true, false, false});
    CHECK(slurred(1) == std::vector{true, false});
}

TEST_CASE("Guitar Pro: a harmonic's kind is read in whatever case", "[io][guitarpro]") {
    // Other programs write HType in lower case; a feedback harmonic and a kind
    // no program writes are dropped, each with its own warning.
    const ImportResult result = load("harmonic-case.gp");
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"Guitar: feedback harmonics dropped (measure 2)",
                                   "Guitar: unknown harmonics dropped (measure 2)"});
    const core::Staff& staff = result.song.track(0).staff(0);
    using core::HarmonicKind;
    const auto harmonic = [&](std::size_t m, std::size_t b) {
        return staff.measure(m).voices[0].beats.at(b).notes.at(0).effects.harmonic;
    };
    CHECK(harmonic(0, 0) == core::Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 120});
    CHECK(harmonic(0, 1) == core::Harmonic{.kind = HarmonicKind::Artificial, .fretTenths = 170});
    CHECK(harmonic(0, 2) == core::Harmonic{.kind = HarmonicKind::Pinch, .fretTenths = 190});
    CHECK(harmonic(0, 3) == core::Harmonic{.kind = HarmonicKind::Tapped, .fretTenths = 140});
    CHECK(harmonic(1, 0) == core::Harmonic{.kind = HarmonicKind::Semi, .fretTenths = 150});
    for (std::size_t b = 1; b < 4; ++b) {
        CHECK(harmonic(1, b).kind == HarmonicKind::None);
    }
}

TEST_CASE("Guitar Pro: a rasgueado is a strum finger by finger", "[io][guitarpro]") {
    // ADR-0478: whichever fingers the file names, downwards unless it says so.
    const ImportResult strummed = load("rasgueado.gp");
    CHECK(strummed.warnings.empty());
    const auto& beats = strummed.song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == 2);
    CHECK(beats[0].notes == beats[1].notes);
    CHECK(beats[0].effects.strum == core::Strum::Down);
    CHECK(beats[0].effects.strumStyle == core::StrumStyle::Rasgueado);
    CHECK(beats[1].effects == core::BeatEffects{});
}

TEST_CASE("Guitar Pro: the marks of a beat are read, whoever carries them", "[io][guitarpro]") {
    // ADR-0478: fades, a golpe and how a strum goes are the beat's in the file
    // too; a scrape of the pick and a tap with the fretting hand are a note's.
    const auto beat = [](int id, int note, std::string_view inside) {
        return std::format(R"(<Beat id="{}"><Rhythm ref="0"/><Notes>{}</Notes>{}</Beat>)", id, note,
                           inside);
    };
    const auto note = [](int id, std::string_view property) {
        return std::format(R"(<Note id="{}"><Properties><Property name="Fret"><Fret>5</Fret>)"
                           R"(</Property><Property name="String"><String>1</String></Property>)"
                           R"({}</Properties></Note>)",
                           id, property);
    };
    const std::string beats =
        beat(0, 0, "<Fadding>FadeIn</Fadding><Golpe>Finger</Golpe>") +
        beat(1, 0, "<Fadding>FadeOut</Fadding>") + beat(2, 0, "<Fadding>VolumeSwell</Fadding>") +
        beat(3, 0,
             R"(<Arpeggio>Up</Arpeggio><XProperties><XProperty id="687935489"><Int>240</Int>)"
             R"(</XProperty></XProperties>)") +
        beat(
            4, 0,
            R"(<Properties><Property name="Brush"><Direction>Up</Direction></Property>)"
            R"(<Property name="VibratoWTremBar"><Strength>Wide</Strength></Property></Properties>)") +
        beat(5, 1, "") + beat(6, 2, "") + beat(7, 3, "");
    std::string score = guitarScore(0, "0 1 2 3 4 5 6 7", beats,
                                    R"(<Rhythm id="0"><NoteValue>Eighth</NoteValue></Rhythm>)");
    score.insert(score.find("</Notes><Rhythms>"),
                 note(1, R"(<Property name="Slide"><Flags>64</Flags></Property>)") +
                     note(2, R"(<Property name="Slide"><Flags>128</Flags></Property>)") +
                     note(3, R"(<Property name="LeftHandTapped"><Enable /></Property>)"));
    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    CHECK(core::validate(imported->song).empty());
    const auto& read = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(read.size() == 8);
    CHECK(read[0].effects.fade == core::Fade::In);
    CHECK(read[0].effects.golpe);
    CHECK(read[1].effects.fade == core::Fade::Out);
    CHECK_FALSE(read[1].effects.golpe);
    CHECK(read[2].effects.fade == core::Fade::Swell);
    CHECK(read[3].effects.strum == core::Strum::Down);
    CHECK(read[3].effects.strumStyle == core::StrumStyle::Arpeggio);
    CHECK(read[3].effects.strumTiming == core::StrumTiming{.ticks = 240}); // as GP5's speed 5
    CHECK(read[4].effects.strum == core::Strum::Up);
    CHECK(read[4].effects.strumStyle == core::StrumStyle::Brush);
    CHECK(read[4].effects.barVibrato == core::Vibrato::Wide);
    CHECK(read[4].notes.at(0).effects.vibrato == core::Vibrato::None);
    CHECK(read[5].effects.pickScrape == core::PickScrape::Down);
    CHECK(read[6].effects.pickScrape == core::PickScrape::Up);
    CHECK(read[6].notes.at(0).effects.slideOut == core::SlideOut::None);
    CHECK(read[7].effects.bassTechnique == core::BassTechnique::LeftTap);
}

TEST_CASE("Guitar Pro: the wah pedal's marks are read, from beats and from mix tables",
          "[io][guitarpro][wah]") {
    using core::Wah;
    // Guitar Pro 7 (ADR-0429): <Wah> on a beat, a rest's too; a word that is
    // not Open or Closed leaves the beat without a mark.
    const ImportResult seven = load("wah-beats.gp");
    CHECK(seven.warnings.empty());
    const auto& bar1 = seven.song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(bar1.size() == 4);
    CHECK(bar1[0].effects.wah == Wah::Open);
    CHECK(bar1[1].effects.wah == Wah::Closed);
    CHECK(bar1[2].isRest());
    CHECK(bar1[2].effects.wah == Wah::Open);
    CHECK(bar1[3].effects.wah == Wah::None);
    const auto& bar2 = seven.song.track(0).staff(0).measure(1).voices[0].beats;
    REQUIRE(bar2.size() == 3);
    for (const core::Beat& beat : bar2) {
        CHECK(beat.effects.wah == Wah::None);
    }
    // Guitar Pro 5, a mix table's wah: closed (0), open (100), off (-2, which
    // the model does not keep), and a table without one.
    const ImportResult five = load("wah.gp5");
    CHECK(five.warnings.empty());
    const auto& beats = five.song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == 4);
    CHECK(beats[0].effects.wah == Wah::Closed);
    CHECK(beats[1].effects.wah == Wah::Open);
    CHECK(beats[2].effects.wah == Wah::None);
    CHECK(beats[3].effects.wah == Wah::None);
}

TEST_CASE("Guitar Pro: a simile mark makes a measure repeat", "[io][guitarpro][simile]") {
    // ADR-0102: Simple repeats the bar before, FirstOfDouble and
    // SecondOfDouble the two bars before; the bar's own beats (Guitar Pro
    // keeps a rest there) are dropped, and so is a mark it does not know.
    const std::string beat = R"(<Beat id="0"><Rhythm ref="0"/><Notes>0</Notes></Beat>)";
    const std::string whole = R"(<Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>)";
    std::string score = guitarScore(0, "0", beat, whole);
    const std::array marks{"Simple", "Simple", "FirstOfDouble", "SecondOfDouble", "Triple"};
    std::string masterBars;
    std::string bars;
    for (std::size_t m = 1; m <= marks.size(); ++m) {
        masterBars += std::format("<MasterBar><Time>4/4</Time><Bars>{}</Bars></MasterBar>", m);
        bars += std::format(R"(<Bar id="{}"><Clef>G2</Clef><SimileMark>{}</SimileMark>)"
                            "<Voices>0 -1 -1 -1</Voices></Bar>",
                            m, marks[m - 1]);
    }
    score.insert(score.find("</MasterBars>"), masterBars);
    score.insert(score.find("</Bars><Voices>"), bars);
    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    const core::Staff& staff = imported->song.track(0).staff(0);
    REQUIRE(imported->song.measureCount() == 6);
    using core::MeasureRepeat;
    CHECK(staff.measure(0).repeat == MeasureRepeat::None);
    CHECK(staff.measure(1).repeat == MeasureRepeat::One);
    CHECK(staff.measure(2).repeat == MeasureRepeat::One);
    CHECK(staff.measure(3).repeat == MeasureRepeat::TwoFirst);
    CHECK(staff.measure(4).repeat == MeasureRepeat::TwoSecond);
    CHECK(staff.measure(5).repeat == MeasureRepeat::None);
    for (std::size_t m = 1; m <= 4; ++m) {
        CHECK(staff.measure(m).isEmpty());
        CHECK(core::repeatSource(imported->song, staff, m) == 0);
    }
    CHECK_FALSE(staff.measure(5).isEmpty()); // the unknown mark keeps the bar's beats
    CHECK(ghostnote::core::toStrings(imported->warnings) ==
          std::vector<std::string>{"Gtr: simile marks dropped (measure 6)"});
}

TEST_CASE("Guitar Pro: a tenuto note is held, with a staccato portato", "[io][guitarpro]") {
    // ADR-0088: the Accent flags of a GPIF note: 1 staccato, 16 tenuto.
    const std::string beat = R"(<Beat id="0"><Rhythm ref="0"/><Notes>0</Notes></Beat>)";
    const std::string whole = R"(<Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>)";
    for (const auto& [flags, staccato] : {std::pair(16, false), std::pair(17, true)}) {
        CAPTURE(flags);
        std::string score = guitarScore(0, "0", beat, whole);
        score.insert(score.find(R"(<Note id="0">)") + 13,
                     std::format("<Accent>{}</Accent>", flags));
        const auto imported = importGpif(score);
        REQUIRE(imported.has_value());
        const core::NoteEffects& fx =
            imported->song.track(0).staff(0).measure(0).voices[0].beats.at(0).notes.at(0).effects;
        CHECK(fx.tenuto);
        CHECK(fx.staccato == staccato);
        CHECK(imported->warnings.empty());
    }
}

TEST_CASE("Guitar Pro: a beat's Ottavia is its octave line", "[io][guitarpro]") {
    // ADR-0089: 8va, 8vb, 15ma and 15mb; the notes keep their pitches.
    const std::string quarter = R"(<Rhythm id="0"><NoteValue>Quarter</NoteValue></Rhythm>)";
    const std::array names{"8va", "8vb", "15ma", "15mb"};
    std::string beats;
    for (std::size_t b = 0; b < names.size(); ++b) {
        beats += std::format(
            R"(<Beat id="{}"><Rhythm ref="0"/><Ottavia>{}</Ottavia><Notes>0</Notes></Beat>)", b,
            names[b]);
    }
    const auto imported = importGpif(guitarScore(0, "0 1 2 3", beats, quarter));
    REQUIRE(imported.has_value());
    const auto& played = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(played.size() == 4);
    using enum core::Ottava;
    CHECK(played[0].effects.ottava == Alta);
    CHECK(played[1].effects.ottava == Bassa);
    CHECK(played[2].effects.ottava == QuindicesimaAlta);
    CHECK(played[3].effects.ottava == QuindicesimaBassa);
    CHECK(played[0].notes.at(0).pitch == played[3].notes.at(0).pitch);
    CHECK(imported->warnings.empty());
}

TEST_CASE("Guitar Pro: a tapped note taps its beat", "[io][guitarpro]") {
    // ADR-0060: the model taps beats, Guitar Pro notes, with either hand.
    const std::string beats = R"(<Beat id="0"><Rhythm ref="0"/><Notes>1</Notes></Beat>)"
                              R"(<Beat id="1"><Rhythm ref="0"/><Notes>0</Notes></Beat>)"
                              R"(<Beat id="2"><Rhythm ref="0"/><Notes>2</Notes></Beat>)"
                              R"(<Beat id="3"><Rhythm ref="0"/><Notes>0</Notes></Beat>)";
    const std::string quarter = R"(<Rhythm id="0"><NoteValue>Quarter</NoteValue></Rhythm>)";
    const auto tappedNote = [](int id, const char* property) {
        return std::format(R"(<Note id="{}"><Properties><Property name="Fret"><Fret>12</Fret>)"
                           R"(</Property><Property name="String"><String>5</String></Property>)"
                           R"(<Property name="{}"><Enable /></Property></Properties></Note>)",
                           id, property);
    };
    std::string score = guitarScore(0, "0 1 2 3", beats, quarter);
    score.insert(score.find("</Notes><Rhythms>"),
                 tappedNote(1, "Tapped") + tappedNote(2, "LeftHandTapped"));
    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    const auto& read = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(read.size() == 4);
    CHECK(read[0].effects.bassTechnique == core::BassTechnique::Tap);
    CHECK(read[0].notes.at(0).position == core::FretPosition{.string = 1, .fret = 12});
    CHECK(read[1].effects.bassTechnique == core::BassTechnique::None);
    CHECK(read[2].effects.bassTechnique == core::BassTechnique::LeftTap);
    CHECK(read[3].effects.bassTechnique == core::BassTechnique::None);
}

TEST_CASE("Guitar Pro: a note's Trill names the key of its other note", "[io][guitarpro]") {
    // ADR-0090: fret 5 on the top string (A4, 69) trilled with B4 (71), in
    // sixteenths as Guitar Pro plays them.
    const std::string beats = R"(<Beat id="0"><Rhythm ref="0"/><Notes>1</Notes></Beat>)"
                              R"(<Beat id="1"><Rhythm ref="0"/><Notes>0</Notes></Beat>)";
    const std::string half = R"(<Rhythm id="0"><NoteValue>Half</NoteValue></Rhythm>)";
    std::string score = guitarScore(0, "0 1", beats, half);
    score.insert(score.find("</Notes><Rhythms>"),
                 R"(<Note id="1"><Trill>71</Trill><Properties><Property name="Fret"><Fret>5</Fret>)"
                 R"(</Property><Property name="String"><String>5</String></Property>)"
                 R"(</Properties></Note>)");
    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    const auto& read = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(read.size() == 2);
    REQUIRE(read[0].notes.at(0).pitch.midiNumber() == 69);
    CHECK(read[0].notes[0].effects.trill ==
          core::Trill{.semitones = 2, .speed = core::NoteValue::Sixteenth});
    CHECK(!read[1].notes.at(0).effects.trill.isTrill());
}

TEST_CASE("Guitar Pro: a note's Ornament is its mordent or turn", "[io][guitarpro]") {
    // ADR-0091: Guitar Pro's lower mordent is the plain one.
    std::string beats;
    std::string notes;
    std::string ids;
    constexpr std::array<std::string_view, 5> kKinds{"LowerMordent", "UpperMordent", "Turn",
                                                     "InvertedTurn", "Shake"};
    for (std::size_t i = 0; i < kKinds.size(); ++i) {
        beats +=
            std::format(R"(<Beat id="{}"><Rhythm ref="0"/><Notes>{}</Notes></Beat>)", i, i + 1);
        notes += std::format(
            R"(<Note id="{}"><Ornament>{}</Ornament><Properties><Property name="Fret">)"
            R"(<Fret>5</Fret></Property><Property name="String"><String>5</String></Property>)"
            R"(</Properties></Note>)",
            i + 1, kKinds[i]);
        ids += std::format("{}{}", i == 0 ? "" : " ", i);
    }
    const std::string sixteenth = R"(<Rhythm id="0"><NoteValue>16th</NoteValue></Rhythm>)";
    std::string score = guitarScore(0, ids, beats, sixteenth);
    score.insert(score.find("</Notes><Rhythms>"), notes);
    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    const auto& read = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(read.size() >= 5); // then rests to the end of the measure
    CHECK(read[0].notes.at(0).effects.ornament == core::Ornament::Mordent);
    CHECK(read[1].notes.at(0).effects.ornament == core::Ornament::UpperMordent);
    CHECK(read[2].notes.at(0).effects.ornament == core::Ornament::Turn);
    CHECK(read[3].notes.at(0).effects.ornament == core::Ornament::InvertedTurn);
    CHECK(read[4].notes.at(0).effects.ornament == core::Ornament::None);
    CHECK(std::ranges::count_if(ghostnote::core::toStrings(imported->warnings),
                                [](const std::string& warning) {
                                    return warning.find("ornaments dropped") != std::string::npos;
                                }) == 1);
}

TEST_CASE("Guitar Pro: beats keep their free text", "[io][guitarpro]") {
    // ADR-0081: the text as written; an empty one is none.
    const std::string beats =
        R"(<Beat id="0"><Rhythm ref="0"/><Notes>0</Notes><FreeText><![CDATA[let ring]]></FreeText></Beat>)"
        R"(<Beat id="1"><Rhythm ref="0"/><FreeText><![CDATA[]]></FreeText></Beat>)";
    const std::string half = R"(<Rhythm id="0"><NoteValue>Half</NoteValue></Rhythm>)";
    const auto imported = importGpif(guitarScore(0, "0 1", beats, half));
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    const auto& read = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(read.size() == 2);
    REQUIRE(read[0].text);
    CHECK(*read[0].text == "let ring");
    CHECK_FALSE(read[1].text);
}

TEST_CASE("Guitar Pro: beats keep the syllables Guitar Pro dispatched to them", "[io][guitarpro]") {
    // ADR-0084: once dispatched, the beats hold the lyrics and the track's text
    // is not placed again.
    const std::string lyrics =
        R"(<Lyrics dispatched="true"><Line><Text><![CDATA[not this]]></Text><Offset>0</Offset>)"
        R"(</Line></Lyrics><InstrumentSet>)";
    const std::string beats =
        R"(<Beat id="0"><Rhythm ref="0"/><Notes>0</Notes><Lyrics><Line><![CDATA[be-]]></Line>)"
        R"(<Line><![CDATA[]]></Line><Line><![CDATA[low]]></Line><Line><![CDATA[]]></Line>)"
        R"(</Lyrics></Beat>)"
        R"(<Beat id="1"><Rhythm ref="0"/><Notes>0</Notes><Lyrics><Line><![CDATA[hind]]></Line>)"
        R"(<Line><![CDATA[]]></Line></Lyrics></Beat>)";
    const std::string half = R"(<Rhythm id="0"><NoteValue>Half</NoteValue></Rhythm>)";
    std::string score = guitarScore(0, "0 1", beats, half);
    score.replace(score.find("<InstrumentSet>"), 15, lyrics);
    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    const auto& read = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(read.size() == 2);
    using Verses = std::vector<core::Syllable>;
    REQUIRE(read[0].lyrics);
    CHECK(*read[0].lyrics ==
          Verses{{.text = "be", .hyphen = true}, {}, {.text = "low", .hyphen = false}});
    REQUIRE(read[1].lyrics);
    CHECK(*read[1].lyrics == Verses{{.text = "hind", .hyphen = false}});
}

TEST_CASE("Guitar Pro: lyrics not yet dispatched go on the beats with notes", "[io][guitarpro]") {
    // ADR-0084: past the rests, from the bar of each line (Offset 0 for the
    // first). This score has one bar: "late", from the second, finds no beat,
    // and neither does "three".
    const std::string lyrics =
        R"(<Lyrics><Line><Text><![CDATA[[Intro] one two three]]></Text><Offset>0</Offset></Line>)"
        R"(<Line><Text><![CDATA[late]]></Text><Offset>1</Offset></Line></Lyrics><InstrumentSet>)";
    const std::string beats = R"(<Beat id="0"><Rhythm ref="0"/><Notes>0</Notes></Beat>)"
                              R"(<Beat id="1"><Rhythm ref="0"/></Beat>)";
    const std::string quarter = R"(<Rhythm id="0"><NoteValue>Quarter</NoteValue></Rhythm>)";
    std::string score = guitarScore(0, "0 1 0 1", beats, quarter);
    score.replace(score.find("<InstrumentSet>"), 15, lyrics);
    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    CHECK(ghostnote::core::toStrings(imported->warnings) ==
          std::vector<std::string>{"Gtr: lyrics after the last note dropped"});
    const auto& read = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(read.size() == 4);
    using Verses = std::vector<core::Syllable>;
    REQUIRE(read[0].lyrics);
    CHECK(*read[0].lyrics == Verses{{.text = "one", .hyphen = false}});
    CHECK_FALSE(read[1].lyrics);
    REQUIRE(read[2].lyrics);
    CHECK(*read[2].lyrics == Verses{{.text = "two", .hyphen = false}});
    CHECK_FALSE(read[3].lyrics);
}

TEST_CASE("Guitar Pro: tempo changes sit at their share of the bar", "[io][guitarpro]") {
    const std::string beat = R"(<Beat id="0"><Rhythm ref="0"/></Beat>)";
    const std::string whole = R"(<Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>)";
    const std::string tempos =
        "<Automation><Type>Tempo</Type><Bar>0</Bar><Position>0</Position><Value>72.5 2</Value>"
        "</Automation><Automation><Type>Tempo</Type><Bar>0</Bar><Position>0.75</Position>"
        "<Value>50 4</Value></Automation>";
    const auto imported = importGpif(guitarScore(0, "0", beat, whole, tempos));
    REQUIRE(imported.has_value());
    CHECK(imported->song.startTempo() == core::Tempo(72.5));
    const auto& changes = imported->song.measureHeader(0).tempoChanges;
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].offset == core::Fraction(3, 4));
    CHECK(changes[0].tempo == core::Tempo(50, Duration(NoteValue::Half)));
}

TEST_CASE("Guitar Pro: a linear tempo point moves to the next one", "[io][guitarpro]") {
    // ADR-0082: Guitar Pro repeats the tempo in force at the linear point;
    // the next point's tempo is reached where it stands.
    const std::string beat = R"(<Beat id="0"><Rhythm ref="0"/></Beat>)";
    const std::string whole = R"(<Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>)";
    const std::string tempos =
        "<Automation><Type>Tempo</Type><Linear>false</Linear><Bar>0</Bar><Position>0</Position>"
        "<Value>72 2</Value></Automation><Automation><Type>Tempo</Type><Linear>true</Linear>"
        "<Bar>0</Bar><Position>0.5</Position><Value>72 2</Value></Automation>"
        "<Automation><Type>Tempo</Type><Linear>false</Linear><Bar>0</Bar>"
        "<Position>0.75</Position><Value>80 2</Value></Automation>";
    const auto imported = importGpif(guitarScore(0, "0", beat, whole, tempos));
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    CHECK(imported->song.startTempo() == core::Tempo(72));
    const auto& changes = imported->song.measureHeader(0).tempoChanges;
    REQUIRE(changes.size() == 2);
    CHECK(changes[0] == core::TempoChange{.offset = core::Fraction(1, 2),
                                          .tempo = core::Tempo(72),
                                          .gradual = true});
    CHECK(changes[1] ==
          core::TempoChange{.offset = core::Fraction(3, 4), .tempo = core::Tempo(80)});

    // A linear point at the very start is a gradual change there.
    const std::string fromStart =
        "<Automation><Type>Tempo</Type><Linear>true</Linear><Bar>0</Bar><Position>0</Position>"
        "<Value>72 2</Value></Automation>";
    const auto started = importGpif(guitarScore(0, "0", beat, whole, fromStart));
    REQUIRE(started.has_value());
    CHECK(started->song.startTempo() == core::Tempo(72));
    REQUIRE(started->song.measureHeader(0).tempoChanges.size() == 1);
    CHECK(started->song.measureHeader(0).tempoChanges[0].gradual);
}

TEST_CASE("Guitar Pro: a tempo out of range is clamped, as every format does", "[io][guitarpro]") {
    // ADR-0393: clamped to 10-999 bpm and said, no longer dropped; one that is
    // no speed is dropped. A linear point read after a sudden one at the start
    // makes the start gradual, at the last tempo read there.
    const std::string beat = R"(<Beat id="0"><Rhythm ref="0"/></Beat>)";
    const std::string whole = R"(<Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>)";
    const std::string tempos =
        "<Automation><Type>Tempo</Type><Linear>false</Linear><Bar>0</Bar><Position>0</Position>"
        "<Value>80 2</Value></Automation><Automation><Type>Tempo</Type><Linear>true</Linear>"
        "<Bar>0</Bar><Position>0</Position><Value>5 2</Value></Automation>"
        "<Automation><Type>Tempo</Type><Bar>0</Bar><Position>0.5</Position>"
        "<Value>1500 2</Value></Automation><Automation><Type>Tempo</Type><Bar>0</Bar>"
        "<Position>0.75</Position><Value>0 2</Value></Automation>";
    const auto imported = importGpif(guitarScore(0, "0", beat, whole, tempos));
    REQUIRE(imported.has_value());
    CHECK(
        ghostnote::core::toStrings(imported->warnings) ==
        std::vector<std::string>{"tempos outside 10-999 bpm clamped (2 times, first in measure 1)",
                                 "tempos without a speed dropped (measure 1)"});
    CHECK(imported->song.startTempo() == core::Tempo(core::Tempo::kMinBpm));
    CHECK(
        imported->song.measureHeader(0).tempoChanges ==
        std::vector{core::TempoChange{.tempo = core::Tempo(core::Tempo::kMinBpm), .gradual = true},
                    core::TempoChange{.offset = core::Fraction(1, 2),
                                      .tempo = core::Tempo(core::Tempo::kMaxBpm)}});
}

TEST_CASE("Guitar Pro: other versions and damaged files are errors with a reason",
          "[io][guitarpro]") {
    const auto error = [](std::span<const std::uint8_t> bytes) {
        const auto imported = importGuitarPro(bytes);
        REQUIRE_FALSE(imported.has_value());
        return imported.error().message;
    };
    CHECK(error(bytesOf("\x18"
                        "FICHIER GUITAR PRO v5.00")) ==
          "Guitar Pro: damaged file: it ends early (byte 25)");
    CHECK(error(bytesOf("BCFZ....")) ==
          "Guitar Pro: damaged Guitar Pro 6 file: it claims more than 64 MB");
    CHECK(error(bytesOf("hello")) == "Guitar Pro: not a Guitar Pro file");
    CHECK(error(zipOf({{"other.txt", "x"}})) ==
          "Guitar Pro: no Content/score.gpif in the archive (not a Guitar Pro 7 or 8 file)");
    CHECK(error(zipOf({{"Content/score.gpif", "<GPIF><Score>"}}))
              .starts_with("Guitar Pro: damaged score: "));

    const std::string missingRhythm = R"(<Beat id="0"><Rhythm ref="9"/></Beat>)";
    const auto imported = importGpif(guitarScore(0, "0", missingRhythm, ""));
    REQUIRE_FALSE(imported.has_value());
    CHECK(imported.error().message == "Guitar Pro: measure 1 refers to missing rhythm 9");
}

TEST_CASE("Guitar Pro: the result does not depend on the number of threads", "[io][guitarpro]") {
    for (const char* name : {"band.gp", "guitar-techniques.gp", "duet.gpx"}) {
        const auto one = importGuitarProFile(corpusDir() / name, {.threads = 1});
        const auto many = importGuitarProFile(corpusDir() / name, {.threads = 8});
        REQUIRE(one.has_value());
        REQUIRE(many.has_value());
        CHECK(one->song == many->song);
        CHECK(one->warnings == many->warnings);
    }

    // Two tracks, two measures: the second track's first bar and the first
    // track's second bar name missing voices. The first in reading order wins.
    const std::string damaged =
        R"(<GPIF><Score /><Tracks><Track id="0"><Name>A</Name></Track>)"
        R"(<Track id="1"><Name>B</Name></Track></Tracks><MasterBars>)"
        "<MasterBar><Time>4/4</Time><Bars>0 1</Bars></MasterBar>"
        "<MasterBar><Time>4/4</Time><Bars>2 3</Bars></MasterBar></MasterBars><Bars>"
        R"(<Bar id="0"><Voices>0 -1 -1 -1</Voices></Bar><Bar id="1"><Voices>9</Voices></Bar>)"
        R"(<Bar id="2"><Voices>8</Voices></Bar><Bar id="3"><Voices>0</Voices></Bar></Bars>)"
        R"(<Voices><Voice id="0"><Beats>0</Beats></Voice></Voices><Beats><Beat id="0">)"
        R"(<Rhythm ref="0"/></Beat></Beats><Rhythms><Rhythm id="0"><NoteValue>Whole</NoteValue>)"
        "</Rhythm></Rhythms></GPIF>";
    for (const unsigned threads : {1U, 2U}) {
        const auto imported = importGpif(damaged, {.threads = threads});
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message == "Guitar Pro: measure 1 refers to missing voice 9");
    }
}

// ADR-0208: a Sound automation after the start names one of the track's
// sounds, whose program the track plays from there.
TEST_CASE("Guitar Pro: Sound automations are the track's sound changes", "[io][guitarpro][mix]") {
    const ImportResult result = load("sound-change.gp");
    const core::Song& song = result.song;
    // The kit keeps the stroke change without a melodic program change.
    CHECK(result.warnings.empty());
    REQUIRE(song.trackCount() == 2);
    REQUIRE(song.track(1).rigChanges().size() == 1);
    REQUIRE(song.track(1).rigs().size() == 2);
    CHECK(song.track(1).rigs()[1].name == "Brushes");
    CHECK(core::validate(song).empty());
    REQUIRE(song.trackCount() == 2);
    // The one at the start is the instrument's sound; the one naming no sound
    // of the track is left out.
    CHECK(song.track(0).instrument().midiProgram == 27);
    using core::MixParameter;
    CHECK(song.track(0).mixChanges() ==
          std::vector<core::MixChange>{{.measure = 1,
                                        .offset = core::Fraction(1, 2),
                                        .parameter = MixParameter::Program,
                                        .value = 29},
                                       {.measure = 2,
                                        .offset = core::Fraction(1, 2),
                                        .parameter = MixParameter::Program,
                                        .value = 27}});
    CHECK(song.track(1).mixChanges().empty());
}

// ADR-0191: a channel strip's later volume and pan automations are the
// track's mix changes; a linear one is gradual, one the strip bypasses is
// left out, and of two at one place the last one counts.
TEST_CASE("Guitar Pro: volume and pan automations are the track's mix changes",
          "[io][guitarpro][mix]") {
    const auto open = [](const std::string& automations, const std::string& bypassed) {
        std::string score = trackScore(27);
        const auto put = [&score](const std::string& after, const std::string& text) {
            const auto at = score.find(after);
            REQUIRE(at != std::string::npos);
            score.insert(at + after.size(), text);
        };
        put("<Name><![CDATA[T]]></Name>",
            "<RSE><ChannelStrip><Parameters>0 0 0 0 0 0 0 0 0 0 0 0.25 0.7</Parameters>"
            "<Automations>" +
                automations + "</Automations><ByPassedAutomations>" + bypassed +
                "</ByPassedAutomations></ChannelStrip></RSE>");
        put("<Bars>0</Bars></MasterBar>", "<MasterBar><Time>3/4</Time><Bars>1</Bars></MasterBar>");
        put("<Voices>0 -1 -1 -1</Voices></Bar>",
            R"(<Bar id="1"><Clef>G2</Clef><Voices>-1 -1 -1 -1</Voices></Bar>)");
        const auto imported = importGuitarPro(zipOf({{"Content/score.gpif", score}}));
        REQUIRE(imported.has_value());
        for (const std::string& warning : ghostnote::core::toStrings(imported->warnings)) {
            CHECK(warning.find("volume") == std::string::npos);
        }
        return imported->song;
    };
    const auto automation = [](int parameter, int bar, double position, double value,
                               bool linear = false) {
        return "<Automation><Type>DSPParam_" + std::to_string(parameter) + "</Type><Linear>" +
               (linear ? "true" : "false") + "</Linear><Bar>" + std::to_string(bar) +
               "</Bar><Position>" + std::to_string(position) + "</Position><Value>" +
               std::to_string(value) + "</Value></Automation>";
    };
    using core::MixParameter;
    const std::string automations =
        automation(12, 0, 0.0, 0.5, true) + // the fader, and a swell from there
        automation(12, 1, 0.5, 0.25) +      // halfway through the 3/4 measure
        automation(11, 1, 0.0, 1.0) + automation(11, 1, 0.0, 0.0) + // the last one counts
        automation(13, 1, 0.0, 0.9);                                // not the volume or pan

    const core::Song song = open(automations, "");
    CHECK(song.track(0).mix() == core::TrackMix{.volume = 0.5, .pan = -0.5});
    CHECK(song.track(0).mixChanges() ==
          std::vector<core::MixChange>{
              {.measure = 0, .parameter = MixParameter::Volume, .value = 0.5, .gradual = true},
              {.measure = 1, .parameter = MixParameter::Pan, .value = -1.0},
              {.measure = 1,
               .offset = core::Fraction(3, 8),
               .parameter = MixParameter::Volume,
               .value = 0.25}});

    // A bypassed volume plays as the strip's fader, without its changes.
    const core::Song bypassed = open(automations, "DSPParam_12");
    CHECK(bypassed.track(0).mix() == core::TrackMix{.volume = 0.7, .pan = -0.5});
    CHECK(bypassed.track(0).mixChanges() ==
          std::vector<core::MixChange>{
              {.measure = 1, .parameter = MixParameter::Pan, .value = -1.0}});

    // One at the very end of a measure is at the start of the next; at the end
    // of the song, it changes nothing.
    const core::Song ends = open(automation(12, 0, 1.0, 0.25) + automation(11, 1, 1.0, 1.0), "");
    CHECK(ends.track(0).mixChanges() ==
          std::vector<core::MixChange>{
              {.measure = 1, .parameter = MixParameter::Volume, .value = 0.25}});
}

TEST_CASE("Guitar Pro: what other importers are reported to lose is kept",
          "[io][guitarpro][losses]") {
    const ImportResult result = load("reported-losses.gp");
    const core::Song& song = result.song;
    CHECK(result.warnings.empty());
    CHECK(core::validate(song).empty());
    CHECK(song.info().title == "Corpus P\xc3\xa9rdidas");
    CHECK(song.info().subtitle == "Canci\xc3\xb3n del \xc3\xb1"
                                  "and\xc3\xba");
    CHECK(song.info().album == "\xc3\x89t\xc3\xa9");
    CHECK(song.measureHeader(0).section == "Introducci\xc3\xb3n");
    CHECK(song.track(0).name() == "Guitarra r\xc3\xadtmica");

    // Four bends one after the other on the same string, each its own and each
    // picked: a full bend twice, a bend and release, a pre-bend.
    const core::Staff& staff = song.track(0).staff(0);
    const auto& bar1 = staff.measure(0).voices[0].beats;
    REQUIRE(bar1.size() == 4);
    const core::BendCurve full({{.position = 0, .cents = 0}, {.position = 100, .cents = 200}});
    CHECK(bar1[0].notes.at(0).effects.bend == full);
    CHECK(bar1[1].notes.at(0).effects.bend == full);
    CHECK(bar1[2].notes.at(0).effects.bend == core::BendCurve({{.position = 0, .cents = 0},
                                                               {.position = 30, .cents = 200},
                                                               {.position = 60, .cents = 200},
                                                               {.position = 100, .cents = 0}}));
    CHECK(core::bendForm(bar1[3].notes.at(0).effects.bend) == core::BendForm::PreBend);
    for (const core::Beat& beat : bar1) {
        CHECK_FALSE(beat.notes.at(0).effects.tiedFromPrevious);
        CHECK_FALSE(beat.notes.at(0).effects.legatoFromPrevious);
    }

    // Harmonics with vibrato keep both.
    const auto& bar2 = staff.measure(1).voices[0].beats;
    REQUIRE(bar2.size() == 2);
    CHECK(bar2[0].notes.at(0).effects.harmonic ==
          core::Harmonic{.kind = core::HarmonicKind::Natural, .fretTenths = 120});
    CHECK(bar2[0].notes.at(0).effects.vibrato == core::Vibrato::Slight);
    CHECK(bar2[1].notes.at(0).effects.harmonic ==
          core::Harmonic{.kind = core::HarmonicKind::Artificial, .fretTenths = 120});
    CHECK(bar2[1].notes.at(0).effects.vibrato == core::Vibrato::Wide);

    // Tenuto, portato (tenuto and staccato), an accent with a tenuto, nothing.
    const auto& bar3 = staff.measure(2).voices[0].beats;
    REQUIRE(bar3.size() == 4);
    const auto marks = [&](std::size_t i) {
        const core::NoteEffects& fx = bar3[i].notes.at(0).effects;
        return std::tuple(fx.tenuto, fx.staccato, fx.accent);
    };
    // Parenthesized so Catch::Decomposer avoids libstdc++ std::tuple operator<=> under Clang 20.
    CHECK((marks(0) == std::tuple(true, false, core::Accent::None)));
    CHECK((marks(1) == std::tuple(true, true, core::Accent::None)));
    CHECK((marks(2) == std::tuple(true, false, core::Accent::Accent)));
    CHECK((marks(3) == std::tuple(false, false, core::Accent::None)));
}

TEST_CASE("Guitar Pro: the whammy bar of Guitar Pro 6 to 8 is the beat's", "[io][guitarpro]") {
    // ADR-0275: Guitar Pro 7-8 write a beat's <Whammy>, 6 its WhammyBar
    // properties, values in hundredths of a tone; an offset left out is at its
    // default. Vibrato with the bar is the beat's as well (ADR-0478).
    using Points = std::vector<core::BendPoint>;
    const auto curve = [](Points points) {
        return core::BendCurve(std::move(points));
    };
    {
        const ImportResult result = load("whammy-bar.gp");
        CHECK(result.warnings.empty());
        CHECK(core::validate(result.song).empty());
        const core::Staff& staff = result.song.track(0).staff(0);
        const auto& bar1 = staff.measure(0).voices[0].beats;
        REQUIRE(bar1.size() == 4);
        CHECK(bar1[0].effects.whammyBar == curve({{.position = 0, .cents = 0},
                                                  {.position = 50, .cents = -200},
                                                  {.position = 100, .cents = 0}}));
        CHECK(bar1[1].effects.whammyBar == curve({{.position = 0, .cents = 0},
                                                  {.position = 35, .cents = -500},
                                                  {.position = 100, .cents = -1000}}));
        CHECK(bar1[2].effects.whammyBar == curve({{.position = 0, .cents = -200},
                                                  {.position = 50, .cents = -200},
                                                  {.position = 100, .cents = 0}}));
        CHECK(bar1[3].effects.whammyBar == curve({{.position = 0, .cents = 0},
                                                  {.position = 30, .cents = 100},
                                                  {.position = 60, .cents = 100},
                                                  {.position = 100, .cents = 0}}));
        for (const core::Beat& beat : bar1) {
            CHECK(beat.notes.at(0).effects.bend.isEmpty());
        }
        const auto& bar2 = staff.measure(1).voices[0].beats;
        REQUIRE(bar2.size() == 3);
        REQUIRE(bar2[0].notes.size() == 2);
        CHECK(bar2[0].effects.barVibrato == core::Vibrato::Wide);
        CHECK(bar2[0].notes[0].effects.vibrato == core::Vibrato::None);
        CHECK(bar2[0].notes[1].effects.vibrato == core::Vibrato::None);
        CHECK(bar2[0].effects.whammyBar.isEmpty());
        CHECK(bar2[1].notes.at(0).effects.vibrato == core::Vibrato::Wide); // its own
        CHECK(bar2[2].notes.at(0).effects.vibrato == core::Vibrato::None);
    }
    {
        const ImportResult result = load("whammy-bar-v6.gpx");
        CHECK(result.warnings.empty());
        const core::Staff& staff = result.song.track(0).staff(0);
        const auto& bar1 = staff.measure(0).voices[0].beats;
        REQUIRE(bar1.size() == 4);
        // No offsets: the middle half-way.
        CHECK(bar1[0].effects.whammyBar == curve({{.position = 0, .cents = 0},
                                                  {.position = 50, .cents = -200},
                                                  {.position = 100, .cents = 0}}));
        // Middle offsets without a middle value name no point.
        CHECK(bar1[1].effects.whammyBar ==
              curve({{.position = 0, .cents = -200}, {.position = 100, .cents = 0}}));
        CHECK(bar1[2].effects.whammyBar == curve({{.position = 0, .cents = -200},
                                                  {.position = 25, .cents = -600},
                                                  {.position = 51, .cents = -600},
                                                  {.position = 75, .cents = 0}}));
        // A note's bend keeps its middle without offsets too.
        CHECK(bar1[3].effects.whammyBar.isEmpty());
        CHECK(bar1[3].notes.at(0).effects.bend == curve({{.position = 0, .cents = 0},
                                                         {.position = 50, .cents = 200},
                                                         {.position = 100, .cents = 100}}));
        CHECK(staff.measure(1).voices[0].beats.at(0).effects.barVibrato == core::Vibrato::Wide);
    }
}

TEST_CASE("Guitar Pro: a note's fingerings are both hands' fingers", "[io][guitarpro]") {
    // ADR-0093: LeftFingering names the fretting hand's finger, RightFingering
    // the plucking hand's, P, I, M, A and C from the thumb to the little finger.
    const ImportResult result = load("fingers.gp");
    CHECK(result.warnings.empty());
    CHECK(core::validate(result.song).empty());
    const core::Staff& staff = result.song.track(0).staff(0);
    using core::Finger;
    // The fingers of the note on `string` (1 the highest) in beat `b` of measure `m`.
    const auto fingers = [&](std::size_t m, std::size_t b, int string) {
        const std::vector<core::Note>& notes = staff.measure(m).voices[0].beats.at(b).notes;
        const auto found = std::ranges::find_if(notes, [&](const core::Note& note) {
            return note.position && note.position->string == string;
        });
        REQUIRE(found != notes.end());
        return std::pair(found->effects.fingering, found->effects.pluck);
    };
    CHECK(fingers(0, 0, 5) == std::pair(Finger::Index, Finger::Thumb));
    CHECK(fingers(0, 1, 5) == std::pair(Finger::Middle, Finger::Index));
    CHECK(fingers(0, 2, 5) == std::pair(Finger::Ring, Finger::Middle));
    CHECK(fingers(0, 3, 5) == std::pair(Finger::Little, Finger::Ring));
    // A C major chord, the open G plucked only.
    CHECK(fingers(1, 0, 5) == std::pair(Finger::Ring, Finger::Thumb));
    CHECK(fingers(1, 0, 4) == std::pair(Finger::Middle, Finger::Index));
    CHECK(fingers(1, 0, 3) == std::pair(Finger::None, Finger::Middle));
    CHECK(fingers(1, 0, 2) == std::pair(Finger::Index, Finger::Ring));
    // The thumb over the neck, then a note with no fingering.
    CHECK(fingers(1, 1, 6) == std::pair(Finger::Thumb, Finger::None));
    CHECK(fingers(1, 2, 1) == std::pair(Finger::None, Finger::None));
}

TEST_CASE("Guitar Pro: per-note Velocity element and property are read beside dynamic",
          "[io][guitarpro][velocity]") {
    using core::Dynamic;
    using core::NoteVelocity;
    using core::VelocityMode;

    const std::string score =
        R"(<GPIF><Score /><MasterTrack><Tracks>0</Tracks></MasterTrack><Tracks>)"
        R"(<Track id="0"><Name><![CDATA[Gtr]]></Name><Sounds><Sound><MIDI><Program>27</Program>)"
        R"(</MIDI></Sound></Sounds><Staves><Staff><Properties>)"
        R"(<Property name="Tuning"><Pitches>40 45 50 55 59 64</Pitches></Property>)"
        R"(</Properties></Staff></Staves></Track></Tracks><MasterBars><MasterBar>)"
        R"(<Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars><Bars><Bar id="0">)"
        R"(<Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar></Bars><Voices><Voice id="0">)"
        R"(<Beats>0 1 2 3 4 5 6 7 8</Beats></Voice></Voices><Beats>)"
        R"(<Beat id="0"><Rhythm ref="0"/><GraceNotes>BeforeBeat</GraceNotes><Dynamic>PP</Dynamic><Notes>0</Notes></Beat>)"
        R"(<Beat id="1"><Rhythm ref="0"/><Dynamic>PP</Dynamic><Notes>1</Notes></Beat>)"
        R"(<Beat id="2"><Rhythm ref="0"/><Dynamic>F</Dynamic><Notes>2</Notes></Beat>)"
        R"(<Beat id="3"><Rhythm ref="0"/><Notes>3</Notes></Beat>)"
        R"(<Beat id="4"><Rhythm ref="0"/><Notes>4</Notes></Beat>)"
        R"(<Beat id="5"><Rhythm ref="0"/><Notes>5</Notes></Beat>)"
        R"(<Beat id="6"><Rhythm ref="0"/><Notes>6</Notes></Beat>)"
        R"(<Beat id="7"><Rhythm ref="0"/><Notes>7</Notes></Beat>)"
        R"(<Beat id="8"><Rhythm ref="0"/><Notes>8</Notes></Beat></Beats><Notes>)"
        // 0: grace note direct <Velocity>110</Velocity>
        R"(<Note id="0"><Velocity>110</Velocity><Properties><Property name="Fret"><Fret>2</Fret></Property><Property name="String"><String>0</String></Property></Properties></Note>)"
        // 1: direct <Velocity>95</Velocity> beside beat Dynamic PP
        R"(<Note id="1"><Velocity>95</Velocity><Properties><Property name="Fret"><Fret>0</Fret></Property><Property name="String"><String>0</String></Property></Properties></Note>)"
        // 2: <Property name="Velocity"><Int>55</Int></Property>
        R"(<Note id="2"><Properties><Property name="Fret"><Fret>0</Fret></Property><Property name="String"><String>0</String></Property><Property name="Velocity"><Int>55</Int></Property></Properties></Note>)"
        // 3: <Property name="Velocity"><Float>105.6</Float></Property> -> 106
        R"(<Note id="3"><Properties><Property name="Fret"><Fret>0</Fret></Property><Property name="String"><String>0</String></Property><Property name="Velocity"><Float>105.6</Float></Property></Properties></Note>)"
        // 4: clamped above 127
        R"(<Note id="4"><Velocity>200</Velocity><Properties><Property name="Fret"><Fret>0</Fret></Property><Property name="String"><String>0</String></Property></Properties></Note>)"
        // 5: -1 sentinel ignored
        R"(<Note id="5"><Velocity>-1</Velocity><Properties><Property name="Fret"><Fret>0</Fret></Property><Property name="String"><String>0</String></Property></Properties></Note>)"
        // 6: 0 ignored
        R"(<Note id="6"><Properties><Property name="Fret"><Fret>0</Fret></Property><Property name="String"><String>0</String></Property><Property name="Velocity"><Int>0</Int></Property></Properties></Note>)"
        // 7: empty ignored
        R"(<Note id="7"><Velocity>   </Velocity><Properties><Property name="Fret"><Fret>0</Fret></Property><Property name="String"><String>0</String></Property></Properties></Note>)"
        // 8: non-numeric ignored
        R"(<Note id="8"><Velocity>abc</Velocity><Properties><Property name="Fret"><Fret>0</Fret></Property><Property name="String"><String>0</String></Property></Properties></Note>)"
        R"(</Notes><Rhythms><Rhythm id="0"><NoteValue>Eighth</NoteValue></Rhythm></Rhythms></GPIF>)";

    const auto imported = importGpif(score);
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    CHECK(core::validate(imported->song).empty());

    const auto& beats = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == 8);
    REQUIRE(beats[0].graces.size() == 1);
    CHECK(beats[0].graces[0].notes[0].effects.dynamic == Dynamic::PP);
    CHECK(beats[0].graces[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 110});

    CHECK(beats[0].notes[0].effects.dynamic == Dynamic::PP);
    CHECK(beats[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 95});

    CHECK(beats[1].notes[0].effects.dynamic == Dynamic::F);
    CHECK(beats[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 55});

    CHECK(beats[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 106});
    CHECK(beats[3].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(beats[4].notes[0].effects.velocity == NoteVelocity{});
    CHECK(beats[5].notes[0].effects.velocity == NoteVelocity{});
    CHECK(beats[6].notes[0].effects.velocity == NoteVelocity{});
    CHECK(beats[7].notes[0].effects.velocity == NoteVelocity{});
}
