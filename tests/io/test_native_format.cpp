// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/version.hpp>
#include <ghostnote/io/native_format.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using ghostnote::io::decodeNative;
using ghostnote::io::encodeNative;
using ghostnote::io::loadNative;
using ghostnote::io::saveNative;
using ghostnote::io::songFromJson;
using ghostnote::io::songToJson;

namespace {

core::Beat beat(const char* duration, std::vector<core::Note> notes = {}) {
    return core::Beat{.duration = *core::Duration::parse(duration), .notes = std::move(notes)};
}

core::Track preset(const char* id) {
    return core::Track::fromPreset(*core::findInstrumentPreset(id));
}

// A song that uses every part of the model with non-default values.
core::Song richSong() {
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

std::filesystem::path tempFile(const char* name) {
    return ghostnote::testing::temporaryPath(name);
}

} // namespace

TEST_CASE("An empty song survives a JSON round trip", "[io][native]") {
    const auto json = songToJson(core::Song{});
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == core::Song{});
    CHECK(json.find(R"("format":"ghostnote","formatVersion":1)") != std::string::npos);
}

TEST_CASE("Every part of the model survives a JSON round trip", "[io][native]") {
    const core::Song song = richSong();
    const auto loaded = songFromJson(songToJson(song));
    REQUIRE(loaded.has_value());
    CHECK(loaded->info() == song.info());
    CHECK(loaded->startTempo() == song.startTempo());
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        CHECK(loaded->measureHeader(m) == song.measureHeader(m));
    }
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        CHECK(loaded->track(t) == song.track(t));
    }
    CHECK(*loaded == song);
}

TEST_CASE("Beats naming the same chord share one symbol once read", "[io][native]") {
    core::Song song = richSong();
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats[1].chord = core::SharedOptional(*beats[0].chord); // equal, not shared
    REQUIRE(&*beats[1].chord != &*beats[0].chord);
    const auto loaded = songFromJson(songToJson(song));
    REQUIRE(loaded.has_value());
    const auto& read = loaded->track(0).staff(0).measure(0).voices[0].beats;
    CHECK(&*read[1].chord == &*read[0].chord);
    CHECK_FALSE(read[4].chord);
    CHECK(*loaded == song);
}

TEST_CASE("Chord diagrams outside the neck are rejected", "[io][native]") {
    const std::string bad = songToJson(richSong());
    for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{
             {R"("firstFret":1)", R"("firstFret":0)"},
             {R"("frets":[0,3,1,0,2,0])", R"("frets":[0,3,1,0,2,-2])"},
             {R"("frets":[0,3,1,0,2,0])", R"("frets":[])"}}) {
        std::string json = bad;
        json.replace(json.find(from), from.size(), to);
        CHECK_FALSE(songFromJson(json).has_value());
    }
}

TEST_CASE("song.json uses text forms and omits defaults", "[io][native]") {
    const auto json = songToJson(richSong());
    CHECK(json.find(R"("timeSignature":"6/8","keySignature":"C minor")") != std::string::npos);
    CHECK(json.find(R"("tuning":"D2 A2 D3 G3 B3 E4","capo":2)") != std::string::npos);
    CHECK(json.find(R"({"duration":"4."})") != std::string::npos); // a rest
    CHECK(json.find(R"("clef":"treble-8vb")") != std::string::npos);
    CHECK(
        json.find(
            R"("clef":"bass","clefs":[{"measure":1,"clef":"treble"},{"measure":4,"clef":"tenor"}],)") !=
        std::string::npos);
    CHECK(json.find(R"("clefs":[])") == std::string::npos);
    CHECK(json.find(R"("tunings":[{"measure":4,"tuning":"A0 E1 A1 D2 G2"}])") != std::string::npos);
    CHECK(json.find(R"("tunings":[])") == std::string::npos);
    CHECK(json.find(R"("repeats":[{"measure":4,"repeat":"one"}])") != std::string::npos);
    CHECK(
        json.find(
            R"("repeats":[{"measure":3,"repeat":"two-first"},{"measure":4,"repeat":"two-second"}])") !=
        std::string::npos);
    CHECK(json.find(R"("repeats":[])") == std::string::npos);
    CHECK(json.find(R"("slideIn":"from-below")") != std::string::npos);
    CHECK(json.find(R"("trill":{"semitones":2,"speed":"16"})") != std::string::npos);
    CHECK(json.find(R"("ornament":"inverted-turn")") != std::string::npos);
    CHECK(json.find(R"("fingering":"index","pluck":"ring")") != std::string::npos);
    CHECK(json.find(R"("staccatissimo":true)") != std::string::npos);
    CHECK(json.find(R"("hairpin":"crescendo")") != std::string::npos);
    CHECK(json.find(R"("hairpin":"diminuendo")") != std::string::npos);
    CHECK(json.find(R"("hairpin":"none")") == std::string::npos);
    CHECK(json.find(R"("fermata":"long","slur":true)") != std::string::npos);
    CHECK(json.find(R"("slur":false)") == std::string::npos);
    CHECK(json.find(R"({"duration":"4","effects":{"fermata":"short"}})") != std::string::npos);
    CHECK(json.find(R"("fermata":"none")") == std::string::npos);
    CHECK(json.find(R"("effects":{"ottava":"15ma"})") != std::string::npos);
    CHECK(json.find(R"("effects":{"ottava":"8vb","pedal":"change","breath":"caesura"})") !=
          std::string::npos);
    CHECK(json.find(R"("pedal":"none")") == std::string::npos);
    CHECK(json.find(R"("ottava":"none")") == std::string::npos);
    CHECK(json.find(R"("dynamic":"mf")") == std::string::npos); // the default
    CHECK(json.find(R"("tiedFromPrevious":false)") == std::string::npos);
    CHECK(
        json.find(
            R"({"duration":"16..","graces":[{"duration":"16","notes":[{"pitch":"F3","string":4,"fret":1,"effects":{"slideOut":"legato"}}]},{"duration":"16*3:2","notes":[{"pitch":"F#3","string":4,"fret":2,"effects":{"deadNote":true}}],"onBeat":true}],"notes":)") !=
        std::string::npos);
    CHECK(json.find(R"("graces":[])") == std::string::npos);
    CHECK(
        json.find(
            R"({"duration":"8","chord":{"name":"E7","diagram":{"firstFret":1,"frets":[0,3,1,0,2,0]}},)") !=
        std::string::npos);
    CHECK(json.find(R"({"duration":"2","room":-0.75,"chord":{"name":"N.C."}})") !=
          std::string::npos);
    CHECK(json.find(R"({"duration":"2","room":1.5,"text":"let ring"})") != std::string::npos);
    CHECK(json.find(R"("lyrics":["be-","","low_"])") != std::string::npos);
    CHECK(json.find(R"("onBeat":false)") == std::string::npos);
    CHECK(json.find(R"("repeatStart":true)") != std::string::npos);
    CHECK(json.find(R"("repeatTimes":3,"alternateEndings":[1,2],"section":"Chorus"})") !=
          std::string::npos);
    CHECK(json.find(R"("section":"")") == std::string::npos);
    CHECK(json.find(R"({"alternateEndings":[3]})") != std::string::npos);
    CHECK(json.find(R"({"doubleBar":true})") != std::string::npos);
    CHECK(json.find(R"("doubleBar":false)") == std::string::npos);
    CHECK(json.find(R"("tripletFeel":"dotted-sixteenth","segno":true)") != std::string::npos);
    CHECK(json.find(R"("tripletFeel":"none")") == std::string::npos);
    CHECK(json.find(R"("repeatStart":false)") == std::string::npos);
    CHECK(json.find(R"("segno":true,"segnoSegno":true,"coda":true,"doubleCoda":true})") !=
          std::string::npos);
    CHECK(
        json.find(
            R"("repeatStart":true,"fine":true,"toCoda":true,"toDoubleCoda":true,"jump":"dal-segno-segno","jumpThen":"al-double-coda"})") !=
        std::string::npos);
    CHECK(json.find(R"("segno":false)") == std::string::npos);
    CHECK(json.find(R"("mix":{"volume":0.65,"pan":-0.5,"solo":true})") != std::string::npos);
    CHECK(json.find(R"("mix":{"volume":1,"mute":true})") != std::string::npos);
    CHECK(json.find(R"("mute":false)") == std::string::npos);
    // The bass and the piano keep the default mix: no "mix" at all.
    std::size_t mixes = 0;
    for (auto at = json.find(R"("mix":)"); at != std::string::npos;
         at = json.find(R"("mix":)", at + 1)) {
        ++mixes;
    }
    CHECK(mixes == 2);
}

TEST_CASE("song.json escapes text as JSON and keeps UTF-8 as it is", "[io][native]") {
    core::Song song = richSong();
    song.info().title = "A \"quoted\" back\\slash/,\ttab,\nline,\r\b\f \x01\x1F\x7F "
                        "\xC3\xA9t\xC3\xA9 \xE2\x99\xAA \xF0\x9F\x8E\xB8";
    song.track(0).setMix(
        core::TrackMix{.volume = 0.1, .pan = 1.0 / 3.0, .mute = false, .solo = false});
    const auto json = songToJson(song);
    // Quotes, backslashes and control characters are escaped (\u00XX unless
    // they have a short form); "/", DEL and multi-byte UTF-8 are not.
    const std::string title =
        R"("title":"A \"quoted\" back\\slash/,\ttab,\nline,\r\b\f \u0001\u001F)"
        "\x7F \xC3\xA9t\xC3\xA9 \xE2\x99\xAA \xF0\x9F\x8E\xB8\"";
    CHECK(json.find(title) != std::string::npos);
    // Numbers as the shortest text that reads back the same.
    CHECK(json.find(R"("mix":{"volume":0.1,"pan":0.3333333333333333})") != std::string::npos);
    const auto read = songFromJson(json);
    REQUIRE(read.has_value());
    CHECK(*read == song);

    // Text that is not UTF-8 cannot be written: a lone continuation byte, an
    // overlong form, a surrogate, a code point past U+10FFFF, a cut sequence.
    for (const std::string_view bad :
         {"\x80", "\xC0\xAF", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xE2\x99"}) {
        song.info().title = std::string("x") + std::string(bad);
        CHECK_THROWS(songToJson(song));
        CHECK_THROWS(encodeNative(song));
    }
}

TEST_CASE("Reading song.json reports what is wrong and where", "[io][native]") {
    const auto error = [](std::string_view json) {
        const auto result = songFromJson(json);
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    CHECK_FALSE(error("{not json").empty());
    CHECK(error(R"({"format":"ghostnote","formatVersion":2})").find("newer") != std::string::npos);
    CHECK(error(R"({"format":"midi","formatVersion":1})").find("not a Ghostnote song") !=
          std::string::npos);
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{"timeSignature":"5/3"}]})")
              .starts_with("measures[0].timeSignature:"));
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{},{"repeatTimes":1}]})")
              .starts_with("measures[1].repeatTimes:"));
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{"alternateEndings":[9]}]})")
              .starts_with("measures[0].alternateEndings[0]:"));
    CHECK(
        error(R"({"format":"ghostnote","formatVersion":1,"measures":[{"alternateEndings":[2,1]}]})")
            .starts_with("measures[0].alternateEndings[1]:"));

    // A pitch that does not exist, deep in a staff.
    std::string json = songToJson(richSong());
    const auto at = json.find(R"("pitch":"C5")");
    REQUIRE(at != std::string::npos);
    json.replace(at, 12, R"("pitch":"H5")");
    CHECK(error(json).starts_with("tracks[2].staves[0].measures[2][0][0].notes[0].pitch:"));

    // A volume past full.
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"tracks":[{"name":"x",
        "instrument":{"kind":"pitched"},"mix":{"volume":1.5},"staves":[{"clef":"treble"}]}]})")
              .starts_with("tracks[0].mix.volume:"));
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"tracks":[{"name":"x",
        "instrument":{"kind":"pitched"},"mix":{"pan":"left"},"staves":[{"clef":"treble"}]}]})")
              .starts_with("tracks[0].mix.pan:"));

    // A clef change past the song's end, or to no clef Ghostnote knows.
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"name":"x",
        "instrument":{"kind":"pitched"},"staves":[{"clef":"treble","clefs":[{"measure":1,"clef":"bass"}]}]}]})")
              .starts_with("tracks[0].staves[0].clefs[0].measure:"));
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"name":"x",
        "instrument":{"kind":"pitched"},"staves":[{"clef":"treble","clefs":[{"measure":0,"clef":"soprano"}]}]}]})")
              .starts_with("tracks[0].staves[0].clefs[0].clef:"));

    // A tuning change on a staff without strings or to another number of
    // strings (ADR-0201).
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{},{}],"tracks":[{"name":"x",
        "instrument":{"kind":"pitched"},"staves":[{"clef":"treble","tunings":[{"measure":1,"tuning":"D2 A2 D3 G3 B3 E4"}]}]}]})")
              .starts_with("tracks[0].staves[0].tunings:"));
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{},{}],"tracks":[{"name":"x",
        "instrument":{"kind":"fretted"},"staves":[{"clef":"treble","tuning":"E2 A2 D3 G3 B3 E4","tunings":[{"measure":1,"tuning":"D2 A2 D3 G3"}]}]}]})")
              .starts_with("tracks[0].staves[0].tunings[0].tuning:"));

    // A measure repeat past the song's end, or of no kind Ghostnote knows.
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"name":"x",
        "instrument":{"kind":"pitched"},"staves":[{"clef":"treble","repeats":[{"measure":1,"repeat":"one"}]}]}]})")
              .starts_with("tracks[0].staves[0].repeats[0].measure:"));
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"name":"x",
        "instrument":{"kind":"pitched"},"staves":[{"clef":"treble","repeats":[{"measure":0,"repeat":"three"}]}]}]})")
              .starts_with("tracks[0].staves[0].repeats[0].repeat:"));

    // More measures in a staff than in the song.
    CHECK(error(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"name":"x",
        "instrument":{"kind":"pitched"},"staves":[{"clef":"treble","measures":[[],[]]}]}]})")
              .starts_with("tracks[0].staves[0].measures:"));
}

TEST_CASE("Measure layouts are written as the measures that differ, in each scope",
          "[io][native]") {
    // A11.
    const auto json = songToJson(richSong());
    CHECK(
        json.find(
            R"("layout":[{"measure":2,"break":"system"},{"measure":4,"break":"page","spacing":120}],"tracks":[)") !=
        std::string::npos);
    CHECK(json.find(R"("layout":[{"measure":3,"break":"keep"}],"staves":[)") != std::string::npos);
    std::size_t scopes = 0; // the other tracks hold none: no "layout" at all
    for (auto at = json.find(R"("layout":)"); at != std::string::npos;
         at = json.find(R"("layout":)", at + 1)) {
        ++scopes;
    }
    CHECK(scopes == 2);

    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    const core::LayoutScope bass = core::LayoutScope::ofTrack(1);
    CHECK(loaded->measureLayout(core::LayoutScope::song(), 4) ==
          core::MeasureLayout{.breakBefore = core::Break::Page, .spacing = 120});
    CHECK(loaded->measureLayout(bass, 3).breakBefore == core::Break::Keep);
    CHECK_FALSE(loaded->measureLayouts(core::LayoutScope::ofTrack(0)));
    CHECK(*loaded == richSong());
}

TEST_CASE("A song without measure layouts is written and read as before", "[io][native]") {
    core::Song song = richSong();
    song.setMeasureLayouts(core::LayoutScope::song(), {});
    song.setMeasureLayouts(core::LayoutScope::ofTrack(1), {});
    const auto json = songToJson(song);
    CHECK(json.find(R"("layout")") == std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK_FALSE(loaded->measureLayouts(core::LayoutScope::song()));
    CHECK(*loaded == song);

    // An empty "layout", or one of default entries only, holds none.
    const auto empty = songFromJson(
        R"({"format":"ghostnote","formatVersion":1,"measures":[{},{}],"layout":[{"measure":1}]})");
    REQUIRE(empty.has_value());
    CHECK_FALSE(empty->measureLayouts(core::LayoutScope::song()));
}

TEST_CASE("Measure layouts are checked as they are read", "[io][native]") {
    const auto error = [](std::string_view layout) {
        const auto result = songFromJson(std::format(
            R"({{"format":"ghostnote","formatVersion":1,"measures":[{{}},{{}}],"layout":{}}})",
            layout));
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    CHECK(error(R"([{"measure":2,"break":"system"}])").starts_with("layout[0].measure:"));
    CHECK(error(R"([{"break":"system"}])") == R"(layout[0]: missing "measure")");
    CHECK(error(R"([{"measure":1,"break":"line"}])").starts_with("layout[0].break:"));
    CHECK(error(R"([{"measure":1,"spacing":20}])").starts_with("layout[0].spacing:"));
    CHECK(error(R"([3])").starts_with("layout[0]:"));
    CHECK(error(R"({"measure":1})").starts_with("layout:"));

    const auto track = songFromJson(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],
        "tracks":[{"name":"x","instrument":{"kind":"pitched"},"layout":[{"measure":1}],
        "staves":[{"clef":"treble"}]}]})");
    REQUIRE_FALSE(track.has_value());
    CHECK(track.error().message.starts_with("tracks[0].layout[0].measure:"));
}

TEST_CASE("Layout settings are written as the ones that differ", "[io][native]") {
    // A11.
    const auto json = songToJson(richSong());
    CHECK(
        json.find(
            R"("layoutSettings":{"paperWidth":215.9,"paperHeight":279.4,"density":120,"lastSystemFill":0.8},"measures":[)") !=
        std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(loaded->layoutSettings() == richSong().layoutSettings());

    // None differs: no "layoutSettings", and a file without it reads the defaults.
    core::Song song = richSong();
    song.setLayoutSettings({});
    CHECK(songToJson(song).find("layoutSettings") == std::string::npos);
    const auto plain = songFromJson(R"({"format":"ghostnote","formatVersion":1})");
    REQUIRE(plain.has_value());
    CHECK(plain->layoutSettings() == core::LayoutSettings{});
}

TEST_CASE("Layout settings are checked as they are read", "[io][native]") {
    const auto error = [](std::string_view settings) {
        const auto result = songFromJson(std::format(
            R"({{"format":"ghostnote","formatVersion":1,"layoutSettings":{}}})", settings));
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    CHECK(error(R"({"density":200})").starts_with("layoutSettings.density:"));
    CHECK(error(R"({"staffSpace":"big"})").starts_with("layoutSettings.staffSpace:"));
    CHECK(error(R"({"lastSystemFill":2})").starts_with("layoutSettings.lastSystemFill:"));
    // A margin over a third of A4's width: wrong only against the paper.
    CHECK(error(R"({"margin":90})").starts_with("layoutSettings: layout settings: the margin"));
    CHECK(error("[]").starts_with("layoutSettings:"));
}

TEST_CASE("Room is written in staff spaces and checked as it is read", "[io][native]") {
    // A11.
    const auto json = songToJson(richSong());
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(loaded->track(0).staff(0).measure(0).voices[2].beats[0].room == 6);
    CHECK(loaded->track(0).staff(0).measure(0).voices[2].beats[1].room == -3);

    const auto error = [](std::string_view room) {
        const auto result = songFromJson(std::format(
            R"({{"format":"ghostnote","formatVersion":1,"measures":[{{}}],"tracks":[{{"name":"x",
            "instrument":{{"kind":"pitched"}},"staves":[{{"clef":"treble",
            "measures":[[[{{"duration":"1","room":{}}}]]]}}]}}]}})",
            room));
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    const std::string path = "tracks[0].staves[0].measures[0][0][0].room:";
    CHECK(error("1.3").starts_with(path));
    CHECK(error("10.25").starts_with(path));
    CHECK(error("-2.25").starts_with(path));
    CHECK(error(R"("wide")").starts_with(path));
}

TEST_CASE("Unknown keys are ignored for forward compatibility", "[io][native]") {
    const auto loaded = songFromJson(
        R"({"format":"ghostnote","formatVersion":1,"futureFeature":{"x":1},"info":{"title":"T","mood":"calm"}})");
    REQUIRE(loaded.has_value());
    CHECK(loaded->info().title == "T");
}

TEST_CASE("A song saved by a newer Ghostnote opens with a warning", "[io][native]") {
    const auto read = [](std::string_view generator) {
        return ghostnote::io::readSongJson(std::format(
            R"({{"format":"ghostnote","formatVersion":1,"generator":"{}","info":{{"title":"T"}}}})",
            generator));
    };
    const auto newer = read("Ghostnote 99.0.0");
    REQUIRE(newer.has_value());
    CHECK(newer->song.info().title == "T");
    REQUIRE(newer->warnings.size() == 1);
    CHECK(newer->warnings[0] ==
          std::format("saved by Ghostnote 99.0.0, newer than this one ({}): what it added is not "
                      "shown, and saving here leaves it out",
                      core::version()));
    const auto later = read("Ghostnote 99.0.0-beta.2");
    REQUIRE(later.has_value());
    CHECK(later->warnings.size() == 1);

    // This version, an older one and a generator without a version say nothing.
    const std::string self = std::format("Ghostnote {}", core::version());
    for (const std::string_view generator :
         {std::string_view(self), std::string_view("Ghostnote 0.0.0"),
          std::string_view("Ghostnote"), std::string_view("Ghostnote 99.1"),
          std::string_view("Ghostnote x.y.z"), std::string_view("Another 99.0.0"),
          std::string_view("")}) {
        INFO(generator);
        const auto quiet = read(generator);
        REQUIRE(quiet.has_value());
        CHECK(quiet->warnings.empty());
    }
    const auto written = ghostnote::io::readSongJson(songToJson(richSong()));
    REQUIRE(written.has_value());
    CHECK(written->song == richSong());
    CHECK(written->warnings.empty());
    CHECK(ghostnote::io::readNative(encodeNative(richSong()))->warnings.empty());
}

TEST_CASE("A native file is a zip with a mimetype and song.json", "[io][native]") {
    const core::Song song = richSong();
    const std::vector<std::uint8_t> bytes = encodeNative(song);
    REQUIRE(bytes.size() > 60);
    CHECK(bytes[0] == 'P');
    CHECK(bytes[1] == 'K');
    // The first entry is the uncompressed mimetype, readable at a fixed offset.
    const std::string head(bytes.begin() + 30, bytes.begin() + 38);
    CHECK(head == "mimetype");
    const std::string mime(bytes.begin() + 38, bytes.begin() + 38 + 34);
    CHECK(mime == "application/vnd.ghostnote.song+zip");

    const auto loaded = decodeNative(bytes);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);

    std::vector<std::uint8_t> broken = bytes;
    broken.resize(broken.size() / 2);
    CHECK_FALSE(decodeNative(broken).has_value());
    CHECK_FALSE(decodeNative(std::vector<std::uint8_t>{1, 2, 3}).has_value());
}

TEST_CASE("Text with escapes reads back the same from a native file", "[io][native]") {
    // song.json is read where it was inflated, its escapes undone in place.
    core::Song song = richSong();
    song.info().title = "A \"quoted\" back\\slash,\ttab,\nline, \x01, "
                        "\xC3\xA9t\xC3\xA9 \xF0\x9F\x8E\xB8 end";
    song.info().artist = std::string(3000, '\\');
    const auto decoded = decodeNative(encodeNative(song));
    REQUIRE(decoded.has_value());
    CHECK(*decoded == song);

    const auto path = tempFile("ghostnote-test-native-escapes.ghost");
    const ghostnote::testing::RemovedAfter removed(path);
    saveNative(song, path);
    const auto opened = ghostnote::io::openNative(path);
    std::filesystem::remove(path);
    REQUIRE(opened.has_value());
    CHECK(opened->song == song);
}

TEST_CASE("Native files are saved atomically and loaded back", "[io][native]") {
    const auto path = tempFile("ghostnote-test-native.ghost");
    const ghostnote::testing::RemovedAfter removed(path);
    std::filesystem::remove(path);

    saveNative(richSong(), path);
    auto loaded = loadNative(path);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == richSong());

    // Saving again replaces the file and leaves no temporary file behind.
    core::Song other;
    other.info().title = "Replaced";
    saveNative(other, path);
    loaded = loadNative(path);
    REQUIRE(loaded.has_value());
    CHECK(loaded->info().title == "Replaced");
    auto temporary = path;
    temporary += ".saving";
    CHECK_FALSE(std::filesystem::exists(temporary));
    std::filesystem::remove(path);

    // A temporary file a crash left behind, longer than the new one, is
    // replaced whole.
    {
        std::ofstream stale(temporary, std::ios::binary);
        stale << std::string(std::size_t{1} << 20U, 'x');
    }
    saveNative(other, path);
    loaded = loadNative(path);
    REQUIRE(loaded.has_value());
    CHECK(loaded->info().title == "Replaced");
    CHECK(std::filesystem::file_size(path) < (1U << 16U));
    CHECK_FALSE(std::filesystem::exists(temporary));
    std::filesystem::remove(path);

    CHECK_FALSE(loadNative(tempFile("ghostnote-test-missing.ghost")).has_value());
    CHECK_THROWS_AS(saveNative(other, tempFile("ghostnote-no-such-dir") / "x" / "song.ghost"),
                    std::runtime_error);
}

TEST_CASE("A leading retuning and coalescing loop ranges survive a native round trip",
          "[io][native][integrity]") {
    using namespace core;
    Song song;
    song.addTrack(preset("electric-guitar"));
    song.appendMeasures(4);
    Staff& staff = song.track(0).staff(0);
    staff.measure(1).tuning = SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));
    staff.measure(1).voices[0].beats.push_back(beat("1", {staff.frettedNoteAt(1, 6, 0)}));
    song.setLoops({{.name = "Z", .first = 0, .last = 3}, {.name = "A", .first = 1, .last = 3}});
    Document doc(std::move(song));
    doc.execute(std::make_unique<RemoveMeasures>(0, 1));
    const Song saved = doc.song();
    const auto loaded = decodeNative(encodeNative(saved));
    REQUIRE(loaded.has_value());
    CHECK(*loaded == saved);
    REQUIRE(saved.loops().size() == 2);
    CHECK(saved.loops()[0].name == "A");
    doc.markSaved();
    doc.execute(std::make_unique<RemoveMeasures>(1, 1));
    doc.undo();
    CHECK_FALSE(doc.isModified());
    CHECK(doc.song() == saved);
}

TEST_CASE("The native reader recovers a tuning written at measure zero",
          "[io][native][integrity]") {
    using namespace core;
    const auto song = songFromJson(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],
        "tracks":[{"name":"Guitar","instrument":{"kind":"fretted"},"staves":[{"clef":"treble",
        "tuning":"E2 A2 D3 G3 B3 E4","tunings":[{"measure":0,"tuning":"D2 A2 D3 G3 B3 E4"}],
        "measures":[[[{"duration":"1","notes":[{"pitch":"D2","string":6,"fret":0}]}]]]}]}]})");
    REQUIRE(song.has_value());
    const Staff& staff = song->track(0).staff(0);
    CHECK(staff.tuning() == Tuning::preset("guitar-drop-d"));
    CHECK_FALSE(staff.measure(0).tuning);
    CHECK(staff.measure(0).voices[0].beats[0].notes[0] == staff.frettedNoteAt(0, 6, 0));
    CHECK(songToJson(*song).find("\"tunings\"") == std::string::npos);
}

TEST_CASE("Named loops are written with their names and measures", "[io][native]") {
    core::Song song;
    song.addTrack(preset("piano"));
    song.appendMeasures(6);
    song.setLoops(
        {{.name = "Solo", .first = 3, .last = 5}, {.name = "Intro", .first = 0, .last = 1}});
    const std::string json = songToJson(song);
    CHECK(json.find(R"("loops":[{"name":"Intro","first":0,"last":1},)"
                    R"({"name":"Solo","first":3,"last":5}])") != std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(loaded->loops() == song.loops());
    CHECK(songToJson(core::Song{}).find("loops") == std::string::npos);

    const auto error = [](std::string_view loops) {
        const std::string text =
            std::string(R"({"format":"ghostnote","formatVersion":1,"measures":[{},{}],"loops":)") +
            std::string(loops) + "}";
        const auto result = songFromJson(text);
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    CHECK(error(R"([{"name":"A","first":0,"last":2}])").starts_with("loops[0].last:"));
    CHECK(error(R"([{"first":0,"last":1}])").starts_with("loops[0]:"));
    CHECK(error(R"([{"name":"A","first":1,"last":0}])").starts_with("loops:"));
    CHECK(error(R"([{"name":"A","first":0,"last":0},{"name":"A","first":1,"last":1}])")
              .starts_with("loops:"));
}

TEST_CASE("Mix changes are written by measure, offset and the key of what they set",
          "[io][native]") {
    core::Song song;
    song.addTrack(preset("piano"));
    song.appendMeasures(3);
    song.setMixChanges(
        0, {{.measure = 0, .offset = core::Fraction(1, 2), .value = 0.5, .gradual = true},
            {.measure = 2, .parameter = core::MixParameter::Pan, .value = 1.0}});
    const std::string json = songToJson(song);
    CHECK(json.find(R"("mixChanges":[{"measure":0,"offset":"1/2","volume":0.5,"gradual":true},)"
                    R"({"measure":2,"pan":1}])") != std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(loaded->track(0).mixChanges() == song.track(0).mixChanges());

    const auto error = [](std::string_view changes) {
        const std::string text =
            std::string(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[)") +
            R"({"name":"P","instrument":{"kind":"pitched"},"mixChanges":)" + std::string(changes) +
            R"(,"staves":[{"clef":"treble"}]}]})";
        const auto result = songFromJson(text);
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    CHECK(error(R"([{"measure":1,"volume":0.5}])").starts_with("tracks[0].mixChanges[0].measure:"));
    CHECK(error(R"([{"measure":0}])").find("either") != std::string::npos);
    CHECK(error(R"([{"measure":0,"volume":0.5,"pan":0}])").find("either") != std::string::npos);
    CHECK(error(R"([{"measure":0,"pan":-2}])").starts_with("tracks[0].mixChanges[0].pan:"));
    CHECK(
        error(R"([{"measure":0,"offset":"1","volume":0.5}])").starts_with("tracks[0].mixChanges:"));
    CHECK(error(R"([{"measure":0,"volume":0.5},{"measure":0,"volume":1}])")
              .find("two volume changes") != std::string::npos);
}

TEST_CASE("Program changes are written apart from the volume and pan changes", "[io][native]") {
    core::Song song;
    song.addTrack(preset("piano"));
    song.appendMeasures(3);
    song.setMixChanges(0, {{.measure = 1, .offset = core::Fraction(1, 4), .value = 0.5},
                           {.measure = 1,
                            .offset = core::Fraction(1, 4),
                            .parameter = core::MixParameter::Program,
                            .value = 6},
                           {.measure = 2, .parameter = core::MixParameter::Program, .value = 0}});
    const std::string json = songToJson(song);
    // A reader that knows only "mixChanges" opens the song without them (ADR-0208).
    CHECK(json.find(R"("mixChanges":[{"measure":1,"offset":"1/4","volume":0.5}],)"
                    R"("programChanges":[{"measure":1,"offset":"1/4","program":6},)"
                    R"({"measure":2,"program":0}])") != std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(loaded->track(0).mixChanges() == song.track(0).mixChanges());

    // Program changes alone.
    song.setMixChanges(0, {{.measure = 2, .parameter = core::MixParameter::Program, .value = 6}});
    const std::string alone = songToJson(song);
    CHECK(alone.find("mixChanges") == std::string::npos);
    const auto reloaded = songFromJson(alone);
    REQUIRE(reloaded.has_value());
    CHECK(reloaded->track(0).mixChanges() == song.track(0).mixChanges());

    const auto error = [](std::string_view kind, std::string_view changes) {
        const std::string text =
            std::string(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[)") +
            R"({"name":"P","instrument":{"kind":")" + std::string(kind) +
            R"("},"programChanges":)" + std::string(changes) +
            R"(,"staves":[{"clef":"treble"}]}]})";
        const auto result = songFromJson(text);
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    CHECK(error("pitched", R"([{"measure":0,"program":128}])")
              .starts_with("tracks[0].programChanges[0].program:"));
    CHECK(error("pitched", R"([{"measure":0}])") ==
          R"(tracks[0].programChanges[0]: missing "program")");
    CHECK(error("pitched", R"([3])").starts_with("tracks[0].programChanges[0]:"));
    CHECK(error("percussion", R"([{"measure":0,"program":3}])")
              .starts_with("tracks[0].programChanges:"));
}

TEST_CASE("Per-note velocity is omitted in dynamic mode and checked on read", "[io][native]") {
    using namespace core;
    // Dynamic mode writes no "velocity" key so existing files stay unchanged.
    Song plain;
    plain.addTrack(preset("piano"));
    plain.appendMeasures(1);
    plain.track(0).staff(0).measure(0).voices[0].beats = {
        beat("1", {Note{.pitch = Pitch(Step::C, 0, 4)}})};
    const std::string plainJson = songToJson(plain);
    CHECK(plainJson.find("velocity") == std::string::npos);

    // Offset (+15, -10, +0) and Value (1..127) round-trip on beat notes and grace notes.
    Song custom = plain;
    Note& mainNote = custom.track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
    mainNote.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = 15};
    Note graceNote{.pitch = Pitch(Step::D, 0, 4)};
    graceNote.effects.velocity = NoteVelocity{.mode = VelocityMode::Value, .value = 105};
    custom.track(0).staff(0).measure(0).voices[0].beats[0].graces = {
        Grace{.duration = Duration(NoteValue::Eighth), .notes = {graceNote}}};

    const std::string customJson = songToJson(custom);
    CHECK(customJson.find(R"("velocity":{"mode":"offset","value":15})") != std::string::npos);
    CHECK(customJson.find(R"("velocity":{"mode":"value","value":105})") != std::string::npos);
    const auto loaded = songFromJson(customJson);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == custom);

    // Zero offset is still custom and round-trips cleanly.
    mainNote.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = 0};
    const auto zeroOffset = songFromJson(songToJson(custom));
    REQUIRE(zeroOffset.has_value());
    CHECK(*zeroOffset == custom);

    // Explicit dynamic mode with value 0 reads back cleanly as Dynamic.
    const auto explicitDynamic = songFromJson(
        R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"name":"P",
        "instrument":{"kind":"pitched"},"staves":[{"clef":"treble","measures":[[[{"duration":"1",
        "notes":[{"pitch":"C4","effects":{"velocity":{"mode":"dynamic","value":0}}}]}]]]}]}]})");
    REQUIRE(explicitDynamic.has_value());
    CHECK(explicitDynamic->track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.velocity == NoteVelocity{});

    // Invalid "velocity" payloads fail with FormatError.
    const auto error = [](std::string_view velocityJson) {
        const auto result = songFromJson(std::format(
            R"({{"format":"ghostnote","formatVersion":1,"measures":[{{}}],"tracks":[{{"name":"P",
            "instrument":{{"kind":"pitched"}},"staves":[{{"clef":"treble",
            "measures":[[[{{"duration":"1","notes":[{{"pitch":"C4",
            "effects":{{"velocity":{}}}}}]}}]]]}}]}}]}})",
            velocityJson));
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    const std::string path = "tracks[0].staves[0].measures[0][0][0].notes[0].effects.velocity";
    CHECK(error("123").starts_with(path + ":"));
    CHECK(error("{}").starts_with(path + ":"));
    CHECK(error(R"({"mode":"curve","value":10})").starts_with(path + ".mode:"));
    CHECK(error(R"({"mode":"offset"})").starts_with(path + ":"));
    CHECK(error(R"({"mode":"value"})").starts_with(path + ":"));
    CHECK(error(R"({"mode":"offset","value":"10"})").starts_with(path + ".value:"));
    CHECK(error(R"({"mode":"offset","value":10.5})").starts_with(path + ".value:"));
    CHECK(error(R"({"mode":"dynamic","value":1})").starts_with(path + ".value:"));
    CHECK(error(R"({"mode":"offset","value":128})").starts_with(path + ".value:"));
    CHECK(error(R"({"mode":"offset","value":-128})").starts_with(path + ".value:"));
    CHECK(error(R"({"mode":"value","value":0})").starts_with(path + ".value:"));
    CHECK(error(R"({"mode":"value","value":128})").starts_with(path + ".value:"));
}

TEST_CASE("Played note timing is omitted when default and checked on read", "[io][native]") {
    using namespace core;
    Song plain;
    plain.addTrack(preset("piano"));
    plain.appendMeasures(1);
    plain.track(0).staff(0).measure(0).voices[0].beats = {
        beat("1", {Note{.pitch = Pitch(Step::C, 0, 4)}})};
    const std::string plainJson = songToJson(plain);
    CHECK(plainJson.find("timing") == std::string::npos);

    Song custom = plain;
    Note& mainNote = custom.track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
    mainNote.effects.timing = NoteTiming{.startOffset = -120, .playedLength = 480};
    Note graceNote{.pitch = Pitch(Step::D, 0, 4)};
    graceNote.effects.timing = NoteTiming{.startOffset = 60, .playedLength = 120};
    custom.track(0).staff(0).measure(0).voices[0].beats[0].graces = {
        Grace{.duration = Duration(NoteValue::Eighth), .notes = {graceNote}}};

    const std::string customJson = songToJson(custom);
    CHECK(customJson.find(R"("timing":{"startOffset":-120,"playedLength":480})") !=
          std::string::npos);
    CHECK(customJson.find(R"("timing":{"startOffset":60,"playedLength":120})") !=
          std::string::npos);
    const auto loaded = songFromJson(customJson);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == custom);

    // Start offset only and played length only omit the default zero field.
    mainNote.effects.timing = NoteTiming{.startOffset = 240, .playedLength = 0};
    const std::string startOnly = songToJson(custom);
    CHECK(startOnly.find(R"("timing":{"startOffset":240})") != std::string::npos);
    CHECK(songFromJson(startOnly) == custom);

    mainNote.effects.timing = NoteTiming{.startOffset = 0, .playedLength = 960};
    const std::string lengthOnly = songToJson(custom);
    CHECK(lengthOnly.find(R"("timing":{"playedLength":960})") != std::string::npos);
    CHECK(songFromJson(lengthOnly) == custom);

    // Explicit zeros read back cleanly as default NoteTiming{}.
    const auto explicitZero = songFromJson(
        R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"name":"P",
        "instrument":{"kind":"pitched"},"staves":[{"clef":"treble","measures":[[[{"duration":"1",
        "notes":[{"pitch":"C4","effects":{"timing":{"startOffset":0,"playedLength":0}}}]}]]]}]}]})");
    REQUIRE(explicitZero.has_value());
    CHECK(explicitZero->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.timing ==
          NoteTiming{});

    const auto error = [](std::string_view timingJson) {
        const auto result = songFromJson(std::format(
            R"({{"format":"ghostnote","formatVersion":1,"measures":[{{}}],"tracks":[{{"name":"P",
            "instrument":{{"kind":"pitched"}},"staves":[{{"clef":"treble",
            "measures":[[[{{"duration":"1","notes":[{{"pitch":"C4",
            "effects":{{"timing":{}}}}}]}}]]]}}]}}]}})",
            timingJson));
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    const std::string path = "tracks[0].staves[0].measures[0][0][0].notes[0].effects.timing";
    CHECK(error("123").starts_with(path + ":"));
    CHECK(error(R"({"unknown":1})").starts_with(path + ":"));
    CHECK(error(R"({"startOffset":"10"})").starts_with(path + ".startOffset:"));
    CHECK(error(R"({"startOffset":10.5})").starts_with(path + ".startOffset:"));
    CHECK(error(R"({"startOffset":7681})").starts_with(path + ".startOffset:"));
    CHECK(error(R"({"startOffset":-7681})").starts_with(path + ".startOffset:"));
    CHECK(error(R"({"playedLength":"480"})").starts_with(path + ".playedLength:"));
    CHECK(error(R"({"playedLength":-1})").starts_with(path + ".playedLength:"));
    CHECK(error(R"({"playedLength":61441})").starts_with(path + ".playedLength:"));
    CHECK(error(R"({"startOffset":1,"startOffset":2})").starts_with(path + ".startOffset:"));
}

TEST_CASE("Attached recording round-trips in native format and is omitted when absent",
          "[io][native]") {
    using namespace core;

    // Without a recording, "recording" is omitted completely so existing output is unchanged.
    Song plain;
    plain.addTrack(preset("piano"));
    plain.appendMeasures(2);
    const std::string plainJson = songToJson(plain);
    CHECK(plainJson.find("recording") == std::string::npos);

    // Full recording attachment with SHA-256, mix/tuning, and sync points round-trips via JSON
    // and zip archive.
    Song withRec = plain;
    RecordingAttachment rec;
    rec.path = "takes/Étude take 1.wav";
    for (std::size_t i = 0; i < rec.sha256.size(); ++i) {
        rec.sha256[i] = static_cast<std::uint8_t>(i * 7U + 1U);
    }
    rec.volume = 1.35;
    rec.muted = true;
    rec.referenceA4Hz = 432.5;
    rec.syncPoints = {
        {.measure = 0, .recordingSeconds = 0.25},
        {.measure = 2, .recordingSeconds = 8.5},
    };
    withRec.setRecording(rec);

    const std::string recJson = songToJson(withRec);
    CHECK(recJson.find(R"("recording":{"path":"takes/Étude take 1.wav","sha256":")") !=
          std::string::npos);
    CHECK(recJson.find(R"("volume":1.35,"muted":true,"referenceA4Hz":432.5,)"
                       R"("syncPoints":[{"measure":0,"seconds":0.25},)"
                       R"({"measure":2,"seconds":8.5}]})") != std::string::npos);

    const auto loadedJson = songFromJson(recJson);
    REQUIRE(loadedJson.has_value());
    CHECK(*loadedJson == withRec);

    const auto loadedNative = decodeNative(encodeNative(withRec));
    REQUIRE(loadedNative.has_value());
    CHECK(*loadedNative == withRec);

    // Zero SHA-256 and empty syncPoints are omitted from serialized JSON.
    Song minimal = plain;
    minimal.setRecording(RecordingAttachment{.path = "backing.ogg"});
    const std::string minimalJson = songToJson(minimal);
    CHECK(minimalJson.find(R"("recording":{"path":"backing.ogg","volume":0.8,"muted":false,)"
                           R"("referenceA4Hz":440})") != std::string::npos);
    CHECK(minimalJson.find("sha256") == std::string::npos);
    CHECK(minimalJson.find("syncPoints") == std::string::npos);
    const auto loadedMinimal = songFromJson(minimalJson);
    REQUIRE(loadedMinimal.has_value());
    CHECK(*loadedMinimal == minimal);

    // Hand-authored JSON with omitted optional fields, uppercase hex SHA-256, and unknown keys.
    const std::string upperHex(64, 'A');
    const auto handAuthored = songFromJson(std::format(
        R"({{"format":"ghostnote","formatVersion":1,"measures":[{{}}],"recording":{{"path":"a.wav",)"
        R"("sha256":"{}","futureFlag":true,"syncPoints":[{{"measure":0,"seconds":0.5,"extra":1}}]}}}})",
        upperHex));
    REQUIRE(handAuthored.has_value());
    REQUIRE(handAuthored->recording().has_value());
    CHECK(handAuthored->recording()->path == "a.wav");
    CHECK(handAuthored->recording()->volume == 0.8);
    CHECK_FALSE(handAuthored->recording()->muted);
    CHECK(handAuthored->recording()->referenceA4Hz == 440.0);
    CHECK(handAuthored->recording()->sha256 ==
          std::array<std::uint8_t, 32>{0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
                                       0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
                                       0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
                                       0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA});
    CHECK(handAuthored->recording()->syncPoints ==
          std::vector<RecordingSyncAnchor>{{.measure = 0, .recordingSeconds = 0.5}});

    const auto error = [](std::string_view recordingJson) {
        const std::string text = std::format(
            R"({{"format":"ghostnote","formatVersion":1,"measures":[{{}},{{}}],"recording":{}}})",
            recordingJson);
        const auto result = songFromJson(text);
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };

    CHECK(error("123").starts_with("recording:"));
    CHECK(error("{}").starts_with("recording:"));
    CHECK(error(R"({"path":""})").starts_with("recording.path:"));
    CHECK(error(R"({"path":42})").starts_with("recording.path:"));
    {
        std::string badUtf8 =
            R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"recording":{"path":")";
        badUtf8.push_back(static_cast<char>(0xFF));
        badUtf8 += R"("}})";
        const auto result = songFromJson(badUtf8);
        REQUIRE_FALSE(result.has_value());
        CHECK_FALSE(result.error().message.empty());

        Song badPath = plain;
        badPath.setRecording(RecordingAttachment{.path = "bad\x80.wav"});
        CHECK_THROWS(songToJson(badPath));
        CHECK_THROWS(encodeNative(badPath));
    }
    CHECK(error(R"({"path":"a.wav","sha256":"abcd"})").starts_with("recording.sha256:"));
    CHECK(error(std::format(R"({{"path":"a.wav","sha256":"{}"}})", std::string(64, 'z')))
              .starts_with("recording.sha256:"));
    CHECK(error(R"({"path":"a.wav","sha256":123})").starts_with("recording.sha256:"));
    CHECK(error(R"({"path":"a.wav","volume":-0.1})").starts_with("recording.volume:"));
    CHECK(error(R"({"path":"a.wav","volume":2.1})").starts_with("recording.volume:"));
    CHECK(error(R"({"path":"a.wav","volume":"0.8"})").starts_with("recording.volume:"));
    CHECK(error(R"({"path":"a.wav","muted":"yes"})").starts_with("recording.muted:"));
    CHECK(
        error(R"({"path":"a.wav","referenceA4Hz":414.9})").starts_with("recording.referenceA4Hz:"));
    CHECK(
        error(R"({"path":"a.wav","referenceA4Hz":466.1})").starts_with("recording.referenceA4Hz:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":{}})").starts_with("recording.syncPoints:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[1]})").starts_with("recording.syncPoints[0]:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"seconds":0.0}]})")
              .starts_with("recording.syncPoints[0]:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":0}]})")
              .starts_with("recording.syncPoints[0]:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":3,"seconds":1.0}]})")
              .starts_with("recording.syncPoints[0].measure:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":-1,"seconds":1.0}]})")
              .starts_with("recording.syncPoints[0].measure:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":0,"seconds":-0.1}]})")
              .starts_with("recording.syncPoints[0].seconds:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":0,"seconds":1.0},)"
                R"({"measure":0,"seconds":2.0}]})")
              .starts_with("recording.syncPoints[1].measure:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":1,"seconds":2.0},)"
                R"({"measure":0,"seconds":3.0}]})")
              .starts_with("recording.syncPoints[1].measure:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":0,"seconds":2.0},)"
                R"({"measure":1,"seconds":2.0}]})")
              .starts_with("recording.syncPoints[1].seconds:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":0,"seconds":2.0},)"
                R"({"measure":1,"seconds":1.0}]})")
              .starts_with("recording.syncPoints[1].seconds:"));

    // Overly large syncPoints arrays fail against the import budget before reserving.
    {
        std::string tooMany = R"({"format":"ghostnote","formatVersion":1,"measures":[],)"
                              R"("recording":{"path":"a.wav","syncPoints":[)";
        for (std::size_t i = 0; i < 100'002; ++i) {
            if (i > 0) {
                tooMany += ',';
            }
            tooMany += R"({"measure":0,"seconds":0})";
        }
        tooMany += "]}}";
        const auto result = songFromJson(tooMany);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().message.starts_with("recording.syncPoints:"));
    }
}
