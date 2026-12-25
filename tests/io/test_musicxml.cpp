// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>

#include "../temporary_path.hpp"
#include "musicxml_parts.hpp"
#include <catch2/catch_test_macros.hpp>
#include <miniz.h>
#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using ghostnote::io::exportMusicXml;
using ghostnote::io::importMusicXml;
using ghostnote::io::importMusicXmlBytes;
using ghostnote::io::importMusicXmlFile;
using ghostnote::io::ImportResult;

namespace {

std::filesystem::path corpusDir() {
    return std::filesystem::path(GHOSTNOTE_CORPUS_DIR) / "musicxml";
}

ImportResult load(const char* name) {
    auto result = importMusicXmlFile(corpusDir() / name);
    if (!result) {
        FAIL(result.error().message);
    }
    return std::move(*result);
}

ImportResult parse(std::string_view xml) {
    auto result = importMusicXml(xml);
    if (!result) {
        FAIL(result.error().message);
    }
    return std::move(*result);
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// "4=C4 8*3:2=B2 2=C5+E5 4=r": duration, then the pitches of each beat.
std::string summary(const core::Voice& voice) {
    std::string text;
    for (const core::Beat& beat : voice.beats) {
        if (!text.empty()) {
            text += ' ';
        }
        text += beat.duration.toString() + '=';
        if (beat.isRest()) {
            text += 'r';
        }
        for (std::size_t n = 0; n < beat.notes.size(); ++n) {
            text += (n > 0 ? "+" : "") + beat.notes[n].pitch.toString();
        }
    }
    return text;
}

// The verses sung on each beat, spelled as in song.json: "be-" joins the next
// syllable, "low_" is held over the notes after it, "" sings nothing.
std::vector<std::vector<std::string>> lyricsOf(const core::Voice& voice) {
    std::vector<std::vector<std::string>> out;
    for (const core::Beat& beat : voice.beats) {
        std::vector<std::string>& verses = out.emplace_back();
        if (beat.lyrics) {
            for (const core::Syllable& syllable : *beat.lyrics) {
                verses.push_back(syllable.text + (syllable.hyphen ? "-" : "") +
                                 (syllable.extend ? "_" : ""));
            }
        }
    }
    return out;
}

const core::Voice& voiceOf(const core::Song& song, std::size_t track, std::size_t staff,
                           std::size_t measure, std::size_t voice = 0) {
    return song.track(track).staff(staff).measure(measure).voices.at(voice);
}

const core::Note& noteOf(const core::Song& song, std::size_t measure, std::size_t beat) {
    return voiceOf(song, 0, 0, measure).beats.at(beat).notes.at(0);
}

bool hasWarning(const ImportResult& result, std::string_view feature, std::string_view where) {
    return std::ranges::any_of(ghostnote::core::toStrings(result.warnings),
                               [&](const std::string& warning) {
                                   return warning.find(feature) != std::string::npos &&
                                          warning.find(where) != std::string::npos;
                               });
}

// A one-part score with the given measures (after a 4/4, divisions 4 header).
std::string onePart(std::string_view measures) {
    return std::string(R"(<score-partwise version="4.0"><part-list>)"
                       R"(<score-part id="P1"><part-name>Test</part-name></score-part>)"
                       R"(</part-list><part id="P1"><measure number="1"><attributes>)"
                       R"(<divisions>4</divisions><time><beats>4</beats><beat-type>4</beat-type>)"
                       R"(</time></attributes>)") +
           std::string(measures) + "</measure></part></score-partwise>";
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

} // namespace

TEST_CASE("MusicXML: a melody keeps its info, measure headers, tempo and notes", "[musicxml]") {
    const ImportResult result = load("melody.musicxml");
    const core::Song& song = result.song;
    CHECK(result.warnings.empty());

    CHECK(song.info().title == "Corpus Melody");
    CHECK(song.info().music == "Ghost in the Groove");
    CHECK(song.info().copyright == "CC0 1.0");

    REQUIRE(song.trackCount() == 1);
    const core::Track& track = song.track(0);
    CHECK(track.name() == "Flute");
    CHECK(track.instrument().kind == core::InstrumentKind::Pitched);
    CHECK(track.instrument().midiProgram == 73);
    CHECK(track.instrument().writtenOffset == 0);
    REQUIRE(track.staffCount() == 1);
    CHECK(track.staff(0).clef() == core::Clef::Treble);
    CHECK_FALSE(track.staff(0).isFretted());

    REQUIRE(song.measureCount() == 4);
    CHECK(song.measureHeader(0).timeSignature == core::TimeSignature(4, 4));
    CHECK(song.measureHeader(0).keySignature == core::KeySignature());
    CHECK(song.measureHeader(1).timeSignature == core::TimeSignature(4, 4));
    CHECK(song.measureHeader(2).timeSignature == core::TimeSignature(3, 4));
    CHECK(song.measureHeader(2).keySignature == core::KeySignature(1, core::KeyMode::Major));
    CHECK(song.measureHeader(3).timeSignature == core::TimeSignature(3, 4));
    CHECK(song.startTempo() == core::Tempo(100));
    CHECK(song.measureHeader(0).tempoChanges.empty());

    CHECK(summary(voiceOf(song, 0, 0, 0)) == "4=C4 4=D4 8=E4 8=F#4 4=G4");
    CHECK(summary(voiceOf(song, 0, 0, 1)) == "2=A4 4=r 4=Bb4");
    CHECK(summary(voiceOf(song, 0, 0, 2)) == "4.=B4 8=A4 4=G4");
    CHECK(voiceOf(song, 0, 0, 3).isEmpty()); // whole-measure rest
}

TEST_CASE("MusicXML: a guitar's TAB staff is merged into one fretted staff", "[musicxml]") {
    const ImportResult result = load("guitar-tab.musicxml");
    const core::Song& song = result.song;
    CHECK(result.warnings.empty());

    REQUIRE(song.trackCount() == 1);
    const core::Track& track = song.track(0);
    CHECK(track.name() == "Electric Guitar");
    CHECK(track.instrument().kind == core::InstrumentKind::Fretted);
    CHECK(track.instrument().midiProgram == 27);
    CHECK(track.instrument().writtenOffset == 12); // like the electric-guitar preset
    REQUIRE(track.staffCount() == 1);
    const core::Staff& staff = track.staff(0);
    CHECK(staff.clef() == core::Clef::Treble8vb);
    CHECK(staff.tuning() == core::Tuning::preset("guitar-drop-d"));
    CHECK(staff.capo() == 2);
    CHECK(song.measureHeader(0).keySignature == core::KeySignature(2, core::KeyMode::Major));

    CHECK(summary(voiceOf(song, 0, 0, 0)) == "4=E2 8*3:2=B2 8*3:2=C#3 8*3:2=E3 4=B3 4=C#5");
    CHECK(voiceOf(song, 0, 0, 0, 1).isEmpty()); // the TAB voice is not a second voice
    const std::vector<core::FretPosition> expected{{6, 0}, {5, 0}, {5, 2}, {4, 0}, {3, 2}, {2, 12}};
    for (std::size_t b = 0; b < expected.size(); ++b) {
        CAPTURE(b);
        CHECK(noteOf(song, 0, b).position == expected[b]);
    }

    // Measure 2 has string and fret on the TAB staff only.
    CHECK(summary(voiceOf(song, 0, 0, 1)) == "2=A4 4=A4 4=E2");
    CHECK(noteOf(song, 1, 0).position == core::FretPosition{1, 3});
    CHECK(noteOf(song, 1, 1).position == core::FretPosition{1, 3});
    CHECK(noteOf(song, 1, 2).position == core::FretPosition{6, 0});
}

TEST_CASE("MusicXML: a TAB staff gives its grace notes' frets and its own marks", "[musicxml]") {
    const auto note = [](std::string_view lead, char step, int octave, std::string_view length,
                         bool tab, std::string_view technical = "") {
        return std::format("<note>{}<pitch><step>{}</step><octave>{}</octave></pitch>{}"
                           "<voice>{}</voice><type>{}</type><staff>{}</staff>{}</note>",
                           lead, step, octave, length == "eighth" ? "" : "<duration>16</duration>",
                           tab ? 5 : 1, length, tab ? 2 : 1,
                           technical.empty() ? ""
                                             : std::format("<notations><technical>{}</technical>"
                                                           "</notations>",
                                                           technical));
    };
    const auto at = [](int string, int fret, std::string_view marks = "") {
        return std::format("<string>{}</string><fret>{}</fret>{}", string, fret, marks);
    };
    std::string staves =
        "<attributes><staves>2</staves><clef number=\"1\"><sign>G</sign><line>2</line></clef>"
        "<clef number=\"2\"><sign>TAB</sign><line>5</line></clef><staff-details number=\"2\">";
    int line = 0;
    for (const std::string_view open : {"E2", "A2", "D3", "G3", "B3", "E4"}) {
        staves += std::format("<staff-tuning line=\"{}\"><tuning-step>{}</tuning-step>"
                              "<tuning-octave>{}</tuning-octave></staff-tuning>",
                              ++line, open.substr(0, 1), open.substr(1));
    }
    staves += "</staff-details></attributes>";
    const std::string backup = "<backup><duration>16</duration></backup>";

    // Two graces, one of two notes, before a chord whose marks repeat on each
    // note; the first note of the TAB's chord is not written on the other staff.
    const ImportResult result = parse(
        onePart(staves + note("<grace/>", 'F', 4, "eighth", false) +
                note("<grace/>", 'F', 4, "eighth", false) +
                note("<grace/><chord/>", 'A', 4, "eighth", false) +
                note("", 'G', 4, "whole", false) + note("<chord/>", 'B', 4, "whole", false) +
                backup + note("<grace/>", 'F', 4, "eighth", true, at(4, 15)) +
                note("<grace/>", 'F', 4, "eighth", true, at(3, 10, "<fingering>1</fingering>")) +
                note("<grace/><chord/>", 'A', 4, "eighth", true, at(2, 10)) +
                note("", 'C', 4, "whole", true, at(5, 15, "<up-bow/>")) +
                note("<chord/>", 'G', 4, "whole", true,
                     at(3, 12, "<tap/><fingering>2</fingering><pluck>p</pluck>")) +
                note("<chord/>", 'B', 4, "whole", true, at(2, 12, "<tap/><golpe/>"))));
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"Test: TAB notes without a matching note dropped (measure 1)"});
    const core::Beat& beat = voiceOf(result.song, 0, 0, 0).beats.at(0);
    REQUIRE(beat.graces.size() == 2);
    CHECK(beat.graces[0].notes.at(0).position == core::FretPosition{4, 15});
    CHECK(beat.graces[1].notes.at(0).position == core::FretPosition{3, 10});
    CHECK(beat.graces[1].notes.at(0).effects.fingering == core::Finger::Index);
    CHECK(beat.graces[1].notes.at(1).position == core::FretPosition{2, 10});
    REQUIRE(beat.notes.size() == 2);
    CHECK(beat.notes[0].position == core::FretPosition{3, 12});
    CHECK(beat.notes[0].effects.fingering == core::Finger::Middle);
    CHECK(beat.notes[0].effects.pluck == core::Finger::Thumb);
    CHECK(beat.effects.bassTechnique == core::BassTechnique::Tap);
    CHECK(beat.effects.golpe);
    CHECK(beat.effects.pickStroke == core::PickStroke::None); // its note was dropped

    // A grace the other staff does not have is dropped, and said.
    const ImportResult alone = parse(onePart(staves + note("", 'G', 4, "whole", false) + backup +
                                             note("<grace/>", 'F', 4, "eighth", true, at(3, 10)) +
                                             note("", 'G', 4, "whole", true, at(3, 12))));
    CHECK(voiceOf(alone.song, 0, 0, 0).beats.at(0).graces.empty());
    CHECK(hasWarning(alone, "TAB notes without a matching note dropped", "measure 1"));

    // Two voices that the TAB writes as one chord, the voice without graces first.
    const ImportResult voices =
        parse(onePart(staves + note("<grace/>", 'F', 4, "eighth", false) +
                      note("", 'G', 4, "whole", false) + backup +
                      "<note><pitch><step>C</step><octave>3</octave></pitch><duration>16</duration>"
                      "<voice>2</voice><type>whole</type><staff>1</staff></note>" +
                      backup + note("<grace/>", 'F', 4, "eighth", true, at(3, 10)) +
                      note("", 'C', 3, "whole", true, at(5, 3)) +
                      note("<chord/>", 'G', 4, "whole", true, at(3, 12))));
    CHECK(voices.warnings.empty());
    const core::Beat& upper = voiceOf(voices.song, 0, 0, 0).beats.at(0);
    CHECK(upper.graces.at(0).notes.at(0).position == core::FretPosition{3, 10});
    CHECK(upper.notes.at(0).position == core::FretPosition{3, 12});
}

TEST_CASE("MusicXML: a TAB staff alone takes its clef from its highest string", "[musicxml]") {
    // The open strings lowest first, as staff-tuning lines.
    const auto clefOf = [](std::string_view strings) {
        const core::Tuning tuning = core::Tuning::parse(strings).value();
        std::string lines;
        for (int line = 1; line <= tuning.stringCount(); ++line) {
            const core::Pitch open = tuning.openString(tuning.stringCount() + 1 - line);
            const std::string name = open.toString(); // natural strings only
            lines += "<staff-tuning line=\"" + std::to_string(line) + "\"><tuning-step>" +
                     name.substr(0, 1) + "</tuning-step><tuning-octave>" + name.substr(1) +
                     "</tuning-octave></staff-tuning>";
        }
        const ImportResult result = parse(onePart(
            "<attributes><clef><sign>TAB</sign><line>5</line></clef><staff-details>" + lines +
            "</staff-details></attributes><note><pitch><step>E</step><octave>4</octave></pitch>"
            "<duration>4</duration><type>quarter</type></note>"));
        return result.song.track(0).staff(0).clef();
    };
    CHECK(clefOf("B1 E2 A2 D3 G3 B3 E4") == core::Clef::Treble8vb); // seven strings
    CHECK(clefOf("B1 E2 A2 D3 F3 B3") == core::Clef::Treble8vb);    // baritone
    CHECK(clefOf("E1 A1 D2 G2") == core::Clef::Bass8vb);
    CHECK(clefOf("B0 E1 A1 D2 G2 C3 F3") == core::Clef::Bass8vb); // a seven-string bass
}

TEST_CASE("MusicXML: guitar notations become note effects", "[musicxml]") {
    const core::Song song = load("guitar-tab.musicxml").song;

    CHECK(noteOf(song, 0, 0).effects.staccato);
    CHECK(noteOf(song, 0, 0).effects.slideOut == core::SlideOut::Legato);
    CHECK_FALSE(noteOf(song, 0, 1).effects.legatoFromPrevious);
    CHECK(noteOf(song, 0, 2).effects.legatoFromPrevious); // hammer-on
    CHECK(noteOf(song, 0, 3).effects.accent == core::Accent::Accent);
    CHECK(noteOf(song, 0, 4).effects.bend == core::BendCurve::bendRelease(200));
    CHECK(noteOf(song, 0, 5).effects.harmonic ==
          core::Harmonic{.kind = core::HarmonicKind::Natural, .fretTenths = 120});

    CHECK_FALSE(noteOf(song, 1, 0).effects.tiedFromPrevious);
    CHECK(noteOf(song, 1, 1).effects.tiedFromPrevious);
    CHECK(noteOf(song, 1, 2).effects.deadNote);
    // The ff comes after the first note of measure 2.
    CHECK(noteOf(song, 0, 0).effects.dynamic == core::Dynamic::MF);
    CHECK(noteOf(song, 1, 0).effects.dynamic == core::Dynamic::MF);
    CHECK(noteOf(song, 1, 1).effects.dynamic == core::Dynamic::FF);
    CHECK(noteOf(song, 1, 2).effects.dynamic == core::Dynamic::FF);
}

TEST_CASE("MusicXML: voices are renumbered per staff and late voices padded", "[musicxml]") {
    const ImportResult result = load("piano-voices.musicxml");
    const core::Song& song = result.song;

    CHECK(song.info().title == "Corpus Piano");
    REQUIRE(song.trackCount() == 1);
    const core::Track& track = song.track(0);
    CHECK(track.instrument().kind == core::InstrumentKind::Keyboard);
    CHECK(track.instrument().midiProgram == 0);
    REQUIRE(track.staffCount() == 2);
    CHECK(track.staff(0).clef() == core::Clef::Treble);
    CHECK(track.staff(1).clef() == core::Clef::Bass);

    REQUIRE(song.measureCount() == 2);
    CHECK(song.measureHeader(0).keySignature == core::KeySignature(-1, core::KeyMode::Major));
    CHECK(song.measureHeader(1).timeSignature == core::TimeSignature(6, 8));
    CHECK(song.startTempo() == core::Tempo());
    CHECK(song.measureHeader(1).tempoChanges ==
          std::vector<core::TempoChange>{{.offset = 0, .tempo = core::Tempo(80)}});

    CHECK(summary(voiceOf(song, 0, 0, 0, 0)) == "2=C5+E5 2=F5");
    CHECK(summary(voiceOf(song, 0, 0, 0, 1)) == "2=r 2=A4"); // starts after a forward
    CHECK(summary(voiceOf(song, 0, 1, 0, 0)) == "1=F3");     // voice 5 -> staff 2, voice 1
    CHECK(summary(voiceOf(song, 0, 0, 1, 0)) == "4.=C5 4.=r");
    CHECK(voiceOf(song, 0, 0, 1, 1).isEmpty());
    CHECK(summary(voiceOf(song, 0, 1, 1, 0)) == "2.=F3");
    CHECK(voiceOf(song, 0, 1, 1, 0).beats[0].graces.size() == 1); // ADR-0079
}

TEST_CASE("MusicXML: what the model cannot hold yet is reported, not lost silently", "[musicxml]") {
    const ImportResult result = load("piano-voices.musicxml");
    CHECK_FALSE(hasWarning(result, "chord symbol", "measure 1"));
    const core::Beat& first = voiceOf(result.song, 0, 0, 0).beats[0];
    REQUIRE(first.chord);
    CHECK(first.chord->name == "F");

    // Words are the beat's text (ADR-0081), lyrics its syllables (ADR-0084).
    CHECK_FALSE(hasWarning(result, "text", "measure 2"));
    REQUIRE(voiceOf(result.song, 0, 0, 1).beats.at(0).text);
    CHECK(*voiceOf(result.song, 0, 0, 1).beats[0].text == "Calmer");
    CHECK_FALSE(hasWarning(result, "lyric", "measure 2"));
    CHECK(lyricsOf(voiceOf(result.song, 0, 0, 1)) ==
          std::vector<std::vector<std::string>>{{"la"}, {}});
}

TEST_CASE("MusicXML: words are the text of the beat they start on", "[musicxml]") {
    // ADR-0081: words of one direction join; two directions on one beat join
    // with a space; words next to a tempo name it; words between beats split
    // the beat they fall in (ADR-0096).
    const std::string quarter =
        R"(<duration>4</duration><voice>1</voice><type>quarter</type></note>)";
    const ImportResult result = parse(onePart(
        R"(<direction placement="above"><direction-type><words>let </words></direction-type>)"
        R"(<direction-type><words>ring</words></direction-type></direction>)"
        R"(<note><pitch><step>A</step><octave>4</octave></pitch>)" +
        quarter +
        R"(<direction><direction-type><words>Allegro</words></direction-type>)"
        R"(<direction-type><metronome><beat-unit>quarter</beat-unit><per-minute>132</per-minute>)"
        R"(</metronome></direction-type></direction>)"
        R"(<direction placement="below"><direction-type><words>dolce</words></direction-type></direction>)"
        R"(<note><pitch><step>B</step><octave>4</octave></pitch>)" +
        quarter + R"(<note><rest/>)" + quarter +
        R"(<direction><direction-type><words>late</words></direction-type><offset>2</offset></direction>)"
        R"(<note><pitch><step>C</step><octave>5</octave></pitch>)" +
        quarter));
    const auto& beats = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(beats.size() == 5);
    REQUIRE(beats[0].text);
    CHECK(*beats[0].text == "let ring");
    REQUIRE(beats[1].text);
    CHECK(*beats[1].text == "Allegro dolce");
    CHECK(result.song.tempoAt(0, core::Fraction(1, 4)) == core::Tempo(132));
    CHECK_FALSE(beats[2].text);
    CHECK_FALSE(beats[3].text);
    REQUIRE(beats[4].text);
    CHECK(*beats[4].text == "late");
    CHECK(beats[4].notes.at(0).effects.tiedFromPrevious);
    CHECK_FALSE(hasWarning(result, "text directions dropped", "measure 1"));
}

// A quarter note of voice 1 in octave 4 with what follows its type.
std::string quarterNote(std::string_view step, std::string_view rest) {
    return std::format("<note><pitch><step>{}</step><octave>4</octave></pitch>"
                       "<duration>4</duration><voice>1</voice><type>quarter</type>{}</note>",
                       step, rest);
}

TEST_CASE("MusicXML: breath marks and caesuras go after their beats", "[musicxml]") {
    // ADR-0095: on any note of the beat; a caesura wins over a breath mark.
    const auto marked = [](std::string_view step, std::string_view marks) {
        return quarterNote(step, std::format("<notations><articulations>{}</articulations>"
                                             "</notations>",
                                             marks));
    };
    const ImportResult result =
        parse(onePart(marked("C", "<breath-mark/>") + marked("D", "<caesura/>") +
                      marked("E", "<breath-mark/><caesura/>") + quarterNote("F", "")));
    const std::vector<core::Beat>& beats = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(beats.size() == 4);
    CHECK(beats[0].effects.breath == core::Breath::Comma);
    CHECK(beats[1].effects.breath == core::Breath::Caesura);
    CHECK(beats[2].effects.breath == core::Breath::Caesura);
    CHECK(beats[3].effects.breath == core::Breath::None);
    CHECK(result.warnings.empty());
}

TEST_CASE("MusicXML: the marks of a beat count on any note of its chord", "[musicxml]") {
    // Tremolo picking, an arpeggio, a pick stroke, a tap and a breath mark
    // belong to the beat, whichever note of the chord carries them.
    const auto chordOf = [](std::string_view notations) {
        return std::format(
            "<note><pitch><step>C</step><octave>4</octave></pitch><duration>4</duration>"
            "<voice>1</voice><type>quarter</type></note>"
            "<note><chord/><pitch><step>E</step><octave>4</octave></pitch><duration>4</duration>"
            "<voice>1</voice><type>quarter</type><notations>{}</notations></note>",
            notations);
    };
    const ImportResult result =
        parse(onePart(chordOf(R"(<ornaments><tremolo type="single">2</tremolo></ornaments>)") +
                      chordOf(R"(<arpeggiate direction="down"/><technical><up-bow/></technical>)") +
                      chordOf("<technical><tap/></technical>") +
                      chordOf("<articulations><breath-mark/></articulations>")));
    CHECK(result.warnings.empty());
    const std::vector<core::Beat>& beats = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(beats.size() == 4);
    for (const core::Beat& beat : beats) {
        CHECK(beat.notes.size() == 2);
    }
    CHECK(beats[0].effects.tremoloPicking == core::NoteValue::Sixteenth);
    CHECK(beats[1].effects.strum == core::Strum::Up);
    CHECK(beats[1].effects.strumStyle == core::StrumStyle::Arpeggio);
    CHECK(beats[1].effects.pickStroke == core::PickStroke::Up);
    CHECK(beats[2].effects.bassTechnique == core::BassTechnique::Tap);
    CHECK(beats[3].effects.breath == core::Breath::Comma);
    CHECK_FALSE(beats[3].effects.tremoloPicking.has_value());
}

TEST_CASE("MusicXML: staccatissimo is its own mark, spiccato a staccato", "[musicxml]") {
    // ADR-0094.
    const auto marked = [](std::string_view step, std::string_view marks) {
        return quarterNote(step, std::format("<notations><articulations>{}</articulations>"
                                             "</notations>",
                                             marks));
    };
    const ImportResult result =
        parse(onePart(marked("C", "<staccatissimo/>") + marked("D", "<spiccato/>") +
                      marked("E", "<staccatissimo/><tenuto/>") + quarterNote("F", "")));
    const std::vector<core::Beat>& beats = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(beats.size() == 4);
    const auto marks = [&](std::size_t b) {
        const core::NoteEffects& fx = beats[b].notes.at(0).effects;
        return std::tuple(fx.staccatissimo, fx.staccato, fx.tenuto);
    };
    // Parenthesized so Catch::Decomposer avoids libstdc++ std::tuple operator<=> under Clang 20.
    CHECK((marks(0) == std::tuple(true, false, false)));
    CHECK((marks(1) == std::tuple(false, true, false)));
    CHECK((marks(2) == std::tuple(true, false, true)));
    CHECK((marks(3) == std::tuple(false, false, false)));
    CHECK(result.warnings.empty());
}

TEST_CASE("MusicXML: tenuto marks hold their notes, detached-legato is portato", "[musicxml]") {
    // ADR-0088: a tenuto with a staccato, as one mark or two, is portato.
    const auto marked = [](std::string_view step, std::string_view marks) {
        return quarterNote(step, std::format("<notations><articulations>{}</articulations>"
                                             "</notations>",
                                             marks));
    };
    const ImportResult result =
        parse(onePart(marked("C", "<tenuto/>") + marked("D", "<detached-legato/>") +
                      marked("E", "<staccato/><tenuto/>") + quarterNote("F", "")));
    const std::vector<core::Beat>& beats = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(beats.size() == 4);
    const auto marks = [&](std::size_t b) {
        const core::NoteEffects& fx = beats[b].notes.at(0).effects;
        return std::pair(fx.tenuto, fx.staccato);
    };
    CHECK(marks(0) == std::pair(true, false));
    CHECK(marks(1) == std::pair(true, true));
    CHECK(marks(2) == std::pair(true, true));
    CHECK(marks(3) == std::pair(false, false));
    CHECK(result.warnings.empty());
}

TEST_CASE("MusicXML: mordents and turns are the notes' ornaments", "[musicxml]") {
    // ADR-0091: MusicXML's inverted mordent is the upper one; a delayed turn
    // is none of them.
    const auto marked = [](std::string_view ornaments) {
        return std::format("<note><pitch><step>E</step><octave>5</octave></pitch>"
                           "<duration>4</duration><voice>1</voice><type>quarter</type>"
                           "<notations><ornaments>{}</ornaments></notations></note>",
                           ornaments);
    };
    const ImportResult result =
        parse(onePart(marked("<mordent/>") + marked("<inverted-mordent/>") + marked("<turn/>") +
                      marked("<inverted-turn/><delayed-turn/>")));
    const std::vector<core::Beat>& beats = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(beats.size() == 4);
    const auto ornamentOf = [&](std::size_t b) {
        return beats[b].notes.at(0).effects.ornament;
    };
    CHECK(ornamentOf(0) == core::Ornament::Mordent);
    CHECK(ornamentOf(1) == core::Ornament::UpperMordent);
    CHECK(ornamentOf(2) == core::Ornament::Turn);
    CHECK(ornamentOf(3) == core::Ornament::InvertedTurn);
    REQUIRE(result.warnings.size() == 1);
    CHECK(toString(result.warnings[0]).find("ornaments dropped") != std::string::npos);
}

TEST_CASE("MusicXML: fingerings by the kind of instrument, and plucking fingers", "[musicxml]") {
    // ADR-0093: on a piano 1 is the thumb; on a guitar 1 is the index, T the
    // thumb and p, i, m, a, c the plucking fingers. A second fingering (a
    // substitution) and a text that names no finger warn.
    const auto fingered = [](std::string_view step, std::string_view technical) {
        return quarterNote(
            step, std::format("<notations><technical>{}</technical></notations>", technical));
    };
    const ImportResult piano = parse(onePart(
        fingered("C", "<fingering>1</fingering>") + fingered("D", "<fingering>5</fingering>") +
        fingered("E", "<fingering>3</fingering><fingering>1</fingering>") +
        fingered("F", "<fingering>3-1</fingering>")));
    const std::vector<core::Beat>& keys = voiceOf(piano.song, 0, 0, 0).beats;
    REQUIRE(keys.size() == 4);
    const auto fingerOf = [](const std::vector<core::Beat>& beats, std::size_t b) {
        return beats[b].notes.at(0).effects.fingering;
    };
    CHECK(fingerOf(keys, 0) == core::Finger::Thumb);
    CHECK(fingerOf(keys, 1) == core::Finger::Little);
    CHECK(fingerOf(keys, 2) == core::Finger::Middle);
    CHECK(fingerOf(keys, 3) == core::Finger::None);
    REQUIRE(piano.warnings.size() == 1);
    CHECK(toString(piano.warnings[0]).find("fingerings other than one finger dropped") !=
          std::string::npos);

    // A guitar part: its staff has a tuning.
    std::string tuning = "<staff-details><staff-lines>6</staff-lines>";
    constexpr std::array<std::pair<std::string_view, int>, 6> kStrings{
        {{"E", 2}, {"A", 2}, {"D", 3}, {"G", 3}, {"B", 3}, {"E", 4}}};
    for (std::size_t line = 0; line < kStrings.size(); ++line) {
        tuning += std::format("<staff-tuning line=\"{}\"><tuning-step>{}</tuning-step>"
                              "<tuning-octave>{}</tuning-octave></staff-tuning>",
                              line + 1, kStrings[line].first, kStrings[line].second);
    }
    tuning += "</staff-details>";
    std::string score = onePart(fingered("C", "<fingering>1</fingering><pluck>p</pluck>") +
                                fingered("D", "<fingering>T</fingering><pluck>a</pluck>") +
                                fingered("E", "<fingering>4</fingering><pluck>x</pluck>") +
                                fingered("F", "<fingering>5</fingering><pluck>q</pluck>"));
    score.insert(score.find("</attributes>"), tuning);
    const ImportResult guitar = parse(score);
    REQUIRE(guitar.song.track(0).instrument().kind == core::InstrumentKind::Fretted);
    const std::vector<core::Beat>& strings = voiceOf(guitar.song, 0, 0, 0).beats;
    REQUIRE(strings.size() == 4);
    const auto pluckOf = [&](std::size_t b) {
        return strings[b].notes.at(0).effects.pluck;
    };
    CHECK(fingerOf(strings, 0) == core::Finger::Index);
    CHECK(pluckOf(0) == core::Finger::Thumb);
    CHECK(fingerOf(strings, 1) == core::Finger::Thumb);
    CHECK(pluckOf(1) == core::Finger::Ring);
    CHECK(fingerOf(strings, 2) == core::Finger::Little);
    CHECK(pluckOf(2) == core::Finger::Little);
    CHECK(fingerOf(strings, 3) == core::Finger::None); // a fretting hand has four fingers
    CHECK(pluckOf(3) == core::Finger::None);
    REQUIRE(guitar.warnings.size() == 2);
    CHECK(toString(guitar.warnings[0]).find("fingerings other than one finger dropped") !=
          std::string::npos);
    CHECK(
        toString(guitar.warnings[1]).find("plucking fingers other than p, i, m, a and c dropped") !=
        std::string::npos);
}

TEST_CASE("MusicXML: trill marks trill to the next step of the key", "[musicxml]") {
    // ADR-0090: in D major E trills with F#, two semitones up, and C# with D,
    // one; an accidental mark changes the other note; the wavy line after a
    // trill mark is the trill's, not a vibrato.
    const auto trilled = [](std::string_view step, std::string_view alter,
                            std::string_view ornaments) {
        return std::format("<note><pitch><step>{}</step>{}<octave>5</octave></pitch>"
                           "<duration>4</duration><voice>1</voice><type>quarter</type>"
                           "<notations><ornaments>{}</ornaments></notations></note>",
                           step, alter, ornaments);
    };
    std::string xml = onePart(
        "<attributes><key><fifths>2</fifths></key></attributes>" +
        trilled("E", "", "<trill-mark/>") +
        trilled("C", "<alter>1</alter>", R"(<trill-mark/><wavy-line type="start"/>)") +
        trilled("C", "<alter>1</alter>", "<trill-mark/><accidental-mark>sharp</accidental-mark>") +
        trilled("G", "", "<schleifer/>"));
    const ImportResult result = parse(xml);
    const std::vector<core::Beat>& beats = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(beats.size() == 4);
    const auto trillOf = [&](std::size_t b) {
        return beats[b].notes.at(0).effects.trill;
    };
    CHECK(trillOf(0) == core::Trill{.semitones = 2, .speed = core::NoteValue::ThirtySecond});
    CHECK(trillOf(1).semitones == 1);
    CHECK(beats[1].notes.at(0).effects.vibrato == core::Vibrato::None);
    CHECK(trillOf(2).semitones == 2); // to D#
    CHECK(!trillOf(3).isTrill());
    REQUIRE(result.warnings.size() == 1);
    CHECK(toString(result.warnings[0]).find("ornaments dropped") != std::string::npos);
}

TEST_CASE("MusicXML: octave shifts become the octave lines of the beats under them", "[musicxml]") {
    // ADR-0089: "down" writes the notes an octave (size 15: two) lower than
    // their pitch, 8va; every voice's beats from the start to the stop take
    // the line, which carries on into the next measure; pitches stay.
    const auto shift = [](std::string_view attributes) {
        return std::format("<direction><direction-type><octave-shift {}/></direction-type>"
                           "</direction>",
                           attributes);
    };
    const std::string lowerVoice =
        "<backup><duration>16</duration></backup>"
        "<note><pitch><step>G</step><octave>3</octave></pitch><duration>8</duration>"
        "<voice>2</voice><type>half</type></note>"
        "<note><pitch><step>B</step><octave>3</octave></pitch><duration>8</duration>"
        "<voice>2</voice><type>half</type></note>";
    const ImportResult result = parse(
        onePart(quarterNote("C", "") + shift(R"(type="down" size="8")") + quarterNote("D", "") +
                quarterNote("E", "") + quarterNote("F", "") + lowerVoice +
                R"(</measure><measure number="2">)" + quarterNote("G", "") +
                shift(R"(type="stop" size="8")") + quarterNote("A", "") +
                shift(R"(type="up" size="15")") + quarterNote("B", "") + quarterNote("C", "")));
    const auto lines = [&](std::size_t measure, std::size_t voice) {
        std::vector<core::Ottava> found;
        for (const core::Beat& beat : voiceOf(result.song, 0, 0, measure, voice).beats) {
            found.push_back(beat.effects.ottava);
        }
        return found;
    };
    using enum core::Ottava;
    CHECK(lines(0, 0) == std::vector{None, Alta, Alta, Alta});
    CHECK(lines(0, 1) == std::vector{None, Alta});
    CHECK(lines(1, 0) == std::vector{Alta, None, QuindicesimaBassa, QuindicesimaBassa});
    CHECK(voiceOf(result.song, 0, 0, 0).beats[1].notes.at(0).pitch ==
          core::Pitch(core::Step::D, 0, 4));
    CHECK(result.warnings.empty());
}

TEST_CASE("MusicXML: pedal marks put the beats under them under the sustain pedal", "[musicxml]") {
    // ADR-0092: every voice's beats from a start to a stop take the pedal,
    // which carries on into the next measure; a change, or a stop and a start
    // together, changes it on the beat there. Sostenuto pedals warn.
    const auto pedal = [](std::string_view type) {
        return std::format(R"(<direction placement="below"><direction-type>)"
                           R"(<pedal type="{}" line="yes"/></direction-type></direction>)",
                           type);
    };
    const std::string lowerVoice =
        "<backup><duration>16</duration></backup>"
        "<note><pitch><step>G</step><octave>3</octave></pitch><duration>8</duration>"
        "<voice>2</voice><type>half</type></note>"
        "<note><pitch><step>B</step><octave>3</octave></pitch><duration>8</duration>"
        "<voice>2</voice><type>half</type></note>";
    const ImportResult result = parse(
        onePart(quarterNote("C", "") + pedal("start") + quarterNote("D", "") +
                quarterNote("E", "") + pedal("change") + quarterNote("F", "") + lowerVoice +
                R"(</measure><measure number="2">)" + quarterNote("G", "") + pedal("stop") +
                pedal("start") + quarterNote("A", "") + pedal("continue") + quarterNote("B", "") +
                pedal("stop") + quarterNote("C", "") + pedal("sostenuto")));
    const auto pedals = [&](std::size_t measure, std::size_t voice) {
        std::vector<core::Pedal> found;
        for (const core::Beat& beat : voiceOf(result.song, 0, 0, measure, voice).beats) {
            found.push_back(beat.effects.pedal);
        }
        return found;
    };
    using enum core::Pedal;
    CHECK(pedals(0, 0) == std::vector{None, Down, Down, Change});
    CHECK(pedals(0, 1) == std::vector{None, Down});
    CHECK(pedals(1, 0) == std::vector{Down, Change, Down, None});
    REQUIRE(result.warnings.size() == 1);
    CHECK(toString(result.warnings[0]).find("sostenuto pedal marks dropped") != std::string::npos);
}

TEST_CASE("MusicXML: marks the model has no place for are reported", "[musicxml]") {
    // ADR-0279: a mute and an open string are dropped with a warning each; the
    // levels, the accents on one note (ADR-0478), the words a dashed line
    // extends and the bow stay, and comments among the marks are not marks.
    const ImportResult result = load("unread-marks.musicxml");
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{
              "Violin: technical marks other than fingers, string and fret, hammer-ons, "
              "pull-offs, bends, harmonics, taps, golpes, wah marks and pick strokes dropped "
              "(measure 1)",
              "Violin: directions other than words, dynamics, tempos, hairpins, octave lines, "
              "pedals, rehearsal marks and signs dropped (measure 1)"});
    using enum core::Dynamic;
    CHECK(noteOf(result.song, 0, 0).effects.dynamic == P);
    CHECK(noteOf(result.song, 0, 1).effects.dynamic == P);
    CHECK(noteOf(result.song, 0, 2).effects.dynamic == P);
    CHECK(noteOf(result.song, 1, 0).effects.dynamic == PPP);
    const auto& beats = voiceOf(result.song, 0, 0, 0).beats;
    CHECK(beats[0].effects.pickStroke == core::PickStroke::Up);
    CHECK(beats[1].effects.stress == core::Stress::Sforzato);
    CHECK(beats[2].effects.stress == core::Stress::Fortepiano);
    REQUIRE(beats[2].text);
    CHECK(*beats[2].text == "cresc.");
}

TEST_CASE("MusicXML: lyrics give each beat a syllable per verse", "[musicxml]") {
    // ADR-0084: <lyric number> is the verse; begin and middle syllables join
    // the next one with a hyphen; elided syllables share the beat; <extend/>
    // holds the syllable over the notes after it.
    const ImportResult result = parse(onePart(
        quarterNote("C",
                    R"(<lyric number="1"><syllabic>begin</syllabic><text>be</text></lyric>)"
                    R"(<lyric number="2"><syllabic>single</syllabic><text>oh</text></lyric>)") +
        quarterNote("D", R"(<lyric number="1"><syllabic>end</syllabic><text>low</text>)"
                         R"(<extend type="start"/></lyric>)") +
        quarterNote("E", R"(<lyric number="1"><extend type="stop"/></lyric>)") +
        quarterNote("F",
                    R"(<lyric number="3"><syllabic>begin</syllabic><text>ti</text>)"
                    R"(<elision>‿</elision><syllabic>middle</syllabic><text>a</text></lyric>)")));
    CHECK(lyricsOf(voiceOf(result.song, 0, 0, 0)) ==
          std::vector<std::vector<std::string>>{{"be-", "oh"}, {"low_"}, {}, {"", "", "ti‿a-"}});
    CHECK(result.warnings.empty());
}

TEST_CASE("MusicXML: lyrics without a number, on chords, hidden or on grace notes", "[musicxml]") {
    // No number is verse 1; a chord note's syllable goes on the beat when its
    // verse has none there yet; a hyphen typed after the text joins the next
    // syllable; hidden lyrics are not sung.
    const ImportResult result = parse(onePart(
        quarterNote("C", R"(<lyric name="verse"><text>one</text></lyric>)") +
        quarterNote("D", R"(<lyric number="1"><text>two</text></lyric>)") +
        R"(<note><chord/><pitch><step>F</step><octave>4</octave></pitch><duration>4</duration>)"
        R"(<voice>1</voice><type>quarter</type><lyric number="1"><text>dos</text></lyric>)"
        R"(<lyric number="2"><syllabic>begin</syllabic><text>deux-</text></lyric></note>)" +
        quarterNote("E", R"(<lyric number="1" print-object="no"><text>hidden</text></lyric>)"
                         R"(<lyric number="17"><text>far</text></lyric>)") +
        R"(<note><grace/><pitch><step>A</step><octave>4</octave></pitch><voice>1</voice>)"
        R"(<type>eighth</type><lyric number="1"><text>la</text></lyric></note>)" +
        quarterNote("G", R"(<lyric number="1"><text>end-</text></lyric>)")));
    CHECK(lyricsOf(voiceOf(result.song, 0, 0, 0)) ==
          std::vector<std::vector<std::string>>{{"one"}, {"two", "deux-"}, {}, {"end-"}});
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"Test: verses after the 16th dropped (measure 1)",
                                   "Test: lyrics on grace notes dropped (measure 1)"});

    // Verses named instead of numbered follow the order the part names them in.
    const ImportResult named = parse(
        onePart(quarterNote("C", R"(<lyric number="v-a"><text>a</text></lyric>)"
                                 R"(<lyric number="v-b"><text>b</text></lyric>)") +
                quarterNote("D", R"(<lyric number="v-b"><text>c</text></lyric>)") +
                R"(<note><rest/><duration>8</duration><voice>1</voice><type>half</type></note>)"));
    CHECK(lyricsOf(voiceOf(named.song, 0, 0, 0)) ==
          std::vector<std::vector<std::string>>{{"a", "b"}, {"", "c"}, {}});
}

TEST_CASE("MusicXML: rit. and accel. make the tempo change there gradual", "[musicxml]") {
    // ADR-0082: the words start a ramp to the next tempo of the part, at the
    // tempo in force when they come alone; with no tempo before "a tempo", the
    // next ramp or the end, they stay the text of the beat.
    const auto half = [](std::string_view step) {
        return std::format(R"(<note><pitch><step>{}</step><octave>4</octave></pitch>)"
                           R"(<duration>8</duration><voice>1</voice><type>half</type></note>)",
                           step);
    };
    const auto metronome = [](int bpm) {
        return std::format(R"(<direction-type><metronome><beat-unit>quarter</beat-unit>)"
                           R"(<per-minute>{}</per-minute></metronome></direction-type>)",
                           bpm);
    };
    const auto words = [](std::string_view text) {
        return std::format(R"(<direction-type><words>{}</words></direction-type>)", text);
    };
    const auto measure = [](int number) {
        return std::format(R"(</measure><measure number="{}">)", number);
    };
    const std::string start = R"(<direction-type><dashes type="start"/></direction-type>)";
    const std::string stop = R"(<direction-type><dashes type="stop"/></direction-type>)";
    const ImportResult result = parse(onePart(
        "<direction>" + metronome(100) + "</direction>" + half("A") + "<direction>" +
        words("rit.") + start + "</direction>" + half("B") + measure(2) + "<direction>" + stop +
        metronome(60) + "</direction>" + half("C") + "<direction>" + metronome(80) +
        words("Accelerando") + "</direction>" + half("D") + measure(3) + "<direction>" +
        metronome(120) + "</direction>" + half("E") + "<direction>" + words("poco rall.") +
        "</direction>" + half("F") + measure(4) + "<direction>" + words("a tempo") +
        "</direction>" + half("G") + "<direction>" + metronome(90) + "</direction>" + half("A") +
        measure(5) + "<direction>" + words("rit.") + "</direction>" + half("B") + half("C")));

    CHECK(result.song.startTempo() == core::Tempo(100));
    const auto changes = [&](std::size_t m) {
        return result.song.measureHeader(m).tempoChanges;
    };
    REQUIRE(changes(0).size() == 1);
    CHECK(changes(0)[0] == core::TempoChange{.offset = core::Fraction(1, 2),
                                             .tempo = core::Tempo(100),
                                             .gradual = true});
    REQUIRE(changes(1).size() == 2);
    CHECK(changes(1)[0] == core::TempoChange{.tempo = core::Tempo(60)});
    CHECK(changes(1)[1] == core::TempoChange{.offset = core::Fraction(1, 2),
                                             .tempo = core::Tempo(80),
                                             .gradual = true});
    REQUIRE(changes(2).size() == 1);
    CHECK_FALSE(changes(2)[0].gradual);
    REQUIRE(changes(3).size() == 1);
    CHECK_FALSE(changes(3)[0].gradual);
    CHECK(changes(4).empty());

    const auto text = [&](std::size_t m, std::size_t b) {
        const auto& beat = voiceOf(result.song, 0, 0, m).beats.at(b);
        return beat.text ? std::string(*beat.text) : std::string("(none)");
    };
    CHECK(text(0, 1) == "(none)");
    CHECK(text(1, 1) == "(none)");
    CHECK(text(2, 1) == "poco rall.");
    CHECK(text(3, 0) == "a tempo");
    CHECK(text(4, 0) == "rit.");
}

TEST_CASE("MusicXML: a tempo out of range is clamped, as every format does", "[musicxml]") {
    // ADR-0393: clamped to 10-999 bpm and said, no longer dropped.
    const ImportResult result = parse(
        onePart(R"(<direction><direction-type><metronome><beat-unit>quarter</beat-unit>)"
                R"(<per-minute>2000</per-minute></metronome></direction-type></direction>)"
                R"(<note><pitch><step>C</step><octave>4</octave></pitch><duration>8</duration>)"
                R"(<voice>1</voice><type>half</type></note><sound tempo="5"/>)"
                R"(<note><pitch><step>D</step><octave>4</octave></pitch><duration>8</duration>)"
                R"(<voice>1</voice><type>half</type></note>)"));
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{
              "tempos outside 10-999 bpm clamped (2 times, first in measure 1)"});
    CHECK(result.song.startTempo() == core::Tempo(core::Tempo::kMaxBpm));
    CHECK(result.song.measureHeader(0).tempoChanges ==
          std::vector{core::TempoChange{.offset = core::Fraction(1, 2),
                                        .tempo = core::Tempo(core::Tempo::kMinBpm)}});
}

TEST_CASE("MusicXML: chord symbols are named by root, kind, degrees and bass", "[musicxml]") {
    // ADR-0080. A frame on a part without a tuning keeps its own strings.
    const ImportResult result = parse(onePart(R"(
<harmony><root><root-step>F</root-step><root-alter>1</root-alter></root><kind>minor-seventh</kind>
<frame><frame-strings>6</frame-strings><frame-frets>4</frame-frets><first-fret>2</first-fret>
<frame-note><string>1</string><fret>2</fret></frame-note><frame-note><string>2</string><fret>2</fret></frame-note>
<frame-note><string>3</string><fret>2</fret></frame-note><frame-note><string>4</string><fret>4</fret></frame-note>
<frame-note><string>6</string><fret>2</fret></frame-note></frame></harmony>
<note><pitch><step>A</step><octave>4</octave></pitch><duration>4</duration><voice>1</voice><type>quarter</type></note>
<harmony><root><root-step>B</root-step><root-alter>-1</root-alter></root><kind text="7">dominant</kind>
<bass><bass-step>D</bass-step></bass><degree><degree-value>9</degree-value><degree-alter>-1</degree-alter>
<degree-type>alter</degree-type></degree></harmony>
<note><pitch><step>D</step><octave>5</octave></pitch><duration>4</duration><voice>1</voice><type>quarter</type></note>
<harmony><root><root-step>C</root-step></root><kind>none</kind></harmony>
<note><rest/><duration>4</duration><voice>1</voice><type>quarter</type></note>
<harmony><root><root-step>G</root-step></root><kind>suspended-fourth</kind><offset>2</offset></harmony>
<harmony><numeral><numeral-root>5</numeral-root></numeral><kind>dominant</kind></harmony>
<note><pitch><step>G</step><octave>4</octave></pitch><duration>4</duration><voice>1</voice><type>quarter</type></note>)"));
    const auto& beats = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(beats.size() == 5); // the Gsus4 splits the last quarter (ADR-0096)
    REQUIRE(beats[0].chord);
    constexpr std::int8_t x = core::ChordDiagram::kMuted;
    CHECK(*beats[0].chord == core::ChordSymbol{.name = "F#m7",
                                               .diagram = core::ChordDiagram{
                                                   .firstFret = 2, .frets = {2, 2, 2, 4, x, 2}}});
    REQUIRE(beats[1].chord);
    CHECK(*beats[1].chord == core::ChordSymbol{.name = "Bb7b9/D", .diagram = {}});
    REQUIRE(beats[2].chord);
    CHECK(beats[2].chord->name == "N.C.");
    CHECK(beats[2].isRest());
    CHECK_FALSE(beats[3].chord);
    REQUIRE(beats[4].chord);
    CHECK(beats[4].chord->name == "Gsus4");
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"Test: chord symbols written as functions dropped (measure 1)"});
}

TEST_CASE("MusicXML: chord symbols over a measure rest write the rest out", "[musicxml]") {
    // ADR-0096: a lead sheet's intro names chords over measure rests. The
    // rest becomes a beat filling the measure, split where a chord changes;
    // a measure rest without marks stays one.
    const auto chord = [](std::string_view root) {
        return std::format("<harmony><root><root-step>{}</root-step></root>"
                           "<kind>major</kind></harmony>",
                           root);
    };
    const std::string rest =
        R"(<note><rest measure="yes"/><duration>16</duration><voice>1</voice></note>)";
    const ImportResult result = parse(
        onePart(chord("C") + rest + R"(<backup><duration>8</duration></backup>)" + chord("G") +
                R"(<forward><duration>8</duration></forward></measure><measure number="2">)" +
                rest + R"(</measure><measure number="3">)" + chord("F") + rest));
    CHECK(result.warnings.empty());
    const auto& intro = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(intro.size() == 2);
    CHECK(intro[0].isRest());
    CHECK(intro[1].isRest());
    CHECK(intro[0].duration == core::Duration(core::NoteValue::Half));
    REQUIRE(intro[0].chord);
    CHECK(intro[0].chord->name == "C");
    REQUIRE(intro[1].chord);
    CHECK(intro[1].chord->name == "G");
    CHECK(voiceOf(result.song, 0, 0, 1).beats.empty());
    const auto& held = voiceOf(result.song, 0, 0, 2).beats;
    REQUIRE(held.size() == 1);
    CHECK(held[0].duration == core::Duration(core::NoteValue::Whole));
    REQUIRE(held[0].chord);
    CHECK(held[0].chord->name == "F");
}

TEST_CASE("MusicXML: chord symbols under a held note split it into tied notes", "[musicxml]") {
    // ADR-0096: a lead sheet holds a note while the chords change. The beat
    // under the change splits into tied notes, so the symbol has a beat to go
    // on; the slur over it keeps its notes, and it plays as before.
    const auto chord = [](std::string_view root, std::string_view after) {
        return std::format("<harmony><root><root-step>{}</root-step></root>"
                           "<kind>major</kind>{}</harmony>",
                           root, after);
    };
    const ImportResult result = parse(onePart(
        chord("C", "") +
        R"(<note><pitch><step>E</step><octave>4</octave></pitch><duration>16</duration>)"
        R"(<voice>1</voice><type>whole</type></note><backup><duration>8</duration></backup>)" +
        chord("G", "") +
        R"(<forward><duration>8</duration></forward></measure><measure number="2">)" +
        chord("F", "") + quarterNote("C", R"(<notations><slur type="start"/></notations>)") +
        R"(<note><pitch><step>D</step><octave>4</octave></pitch><duration>8</duration>)"
        R"(<voice>1</voice><type>half</type></note>)" +
        quarterNote("E", R"(<notations><slur type="stop"/></notations>)") +
        chord("A", "<offset>-8</offset>"))); // half a measure back: the D's middle
    CHECK(result.warnings.empty());
    const auto& held = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(held.size() == 2);
    CHECK(held[0].duration == core::Duration(core::NoteValue::Half));
    CHECK(held[1].duration == core::Duration(core::NoteValue::Half));
    REQUIRE(held[0].chord);
    CHECK(held[0].chord->name == "C");
    REQUIRE(held[1].chord);
    CHECK(held[1].chord->name == "G");
    CHECK(held[1].notes.at(0).pitch == held[0].notes.at(0).pitch);
    CHECK(held[1].notes.at(0).effects.tiedFromPrevious);

    const auto& slurred = voiceOf(result.song, 0, 0, 1).beats;
    REQUIRE(slurred.size() == 4); // C, D, tied D, E
    REQUIRE(slurred[2].chord);
    CHECK(slurred[2].chord->name == "A");
    CHECK(slurred[2].notes.at(0).effects.tiedFromPrevious);
    CHECK(slurred[0].effects.slur);
    CHECK(slurred[1].effects.slur);
    CHECK(slurred[2].effects.slur); // still to the E
    CHECK_FALSE(slurred[3].effects.slur);
}

TEST_CASE("MusicXML: grace notes lead into the next note of their voice", "[musicxml]") {
    // A slashed eighth before the beat, an unslashed chord of sixteenths on
    // it, and one after the last note with nothing to lead into (ADR-0079).
    const ImportResult result = parse(R"(<score-partwise version="4.0">
<part-list><score-part id="P1"><part-name>Flute</part-name></score-part></part-list>
<part id="P1"><measure number="1">
<attributes><divisions>2</divisions><time><beats>4</beats><beat-type>4</beat-type></time></attributes>
<note><grace slash="yes"/><pitch><step>D</step><octave>5</octave></pitch><voice>1</voice><type>eighth</type></note>
<note><pitch><step>C</step><octave>5</octave></pitch><duration>4</duration><voice>1</voice><type>half</type></note>
<note><grace/><pitch><step>E</step><octave>5</octave></pitch><voice>1</voice><type>16th</type></note>
<note><grace/><chord/><pitch><step>G</step><octave>5</octave></pitch><voice>1</voice><type>16th</type></note>
<note><pitch><step>F</step><octave>5</octave></pitch><duration>4</duration><voice>1</voice><type>half</type></note>
<note><grace slash="yes"/><pitch><step>A</step><octave>5</octave></pitch><voice>1</voice><type>eighth</type></note>
</measure></part></score-partwise>)");
    const core::Voice& voice = voiceOf(result.song, 0, 0, 0, 0);
    CHECK(summary(voice) == "2=C5 2=F5");
    REQUIRE(voice.beats[0].graces.size() == 1);
    const core::Grace& before = voice.beats[0].graces[0];
    CHECK(before.duration == core::Duration(core::NoteValue::Eighth));
    CHECK_FALSE(before.onBeat);
    REQUIRE(before.notes.size() == 1);
    CHECK(before.notes[0].pitch.toString() == "D5");
    REQUIRE(voice.beats[1].graces.size() == 1);
    const core::Grace& on = voice.beats[1].graces[0];
    CHECK(on.duration == core::Duration(core::NoteValue::Sixteenth));
    CHECK(on.onBeat);
    REQUIRE(on.notes.size() == 2);
    CHECK(on.notes[1].pitch.toString() == "G5");
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{
              "Flute: grace notes after the last note of a voice dropped (measure 1)"});
}

// <midi-instrument> holds a part's playback volume, as a percentage, and its pan
// in degrees: -90 hard left, 90 hard right, beyond that behind the listener.
// The first instrument of a part sets the track's mix.
TEST_CASE("MusicXML: a part's MIDI volume and pan set its track's mix", "[musicxml]") {
    const auto part = [](int number) {
        return std::format(R"(<part id="P{}"><measure number="1"><attributes>)"
                           R"(<divisions>1</divisions><time><beats>4</beats>)"
                           R"(<beat-type>4</beat-type></time></attributes>)"
                           R"(<note><rest measure="yes"/><duration>4</duration></note>)"
                           R"(</measure></part>)",
                           number);
    };
    const std::string xml =
        std::string(R"(<score-partwise version="4.0"><part-list>)"
                    R"(<score-part id="P1"><part-name>Left</part-name>)"
                    R"(<midi-instrument id="P1-I1"><midi-program>1</midi-program>)"
                    R"(<volume>100</volume><pan>-90</pan></midi-instrument></score-part>)"
                    R"(<score-part id="P2"><part-name>Behind</part-name>)"
                    R"(<midi-instrument id="P2-I1"><volume>62.5</volume><pan>135</pan>)"
                    R"(</midi-instrument><midi-instrument id="P2-I2"><volume>10</volume>)"
                    R"(<pan>-45</pan></midi-instrument></score-part>)"
                    R"(<score-part id="P3"><part-name>Odd</part-name>)"
                    R"(<midi-instrument id="P3-I1"><volume>loud</volume><pan>-200</pan>)"
                    R"(</midi-instrument></score-part>)"
                    R"(<score-part id="P4"><part-name>Default</part-name></score-part>)"
                    R"(</part-list>)") +
        part(1) + part(2) + part(3) + part(4) + "</score-partwise>";
    const ImportResult result = parse(xml);
    CHECK(result.warnings.empty());
    const core::Song& song = result.song;
    REQUIRE(song.trackCount() == 4);
    CHECK(song.track(0).mix() == core::TrackMix{.volume = 1.0, .pan = -1.0});
    // 135 degrees is behind the right shoulder: as far right as 45 in front.
    CHECK(song.track(1).mix() == core::TrackMix{.volume = 0.625, .pan = 0.5});
    // A volume that is not a number keeps the default; -200 is out of range.
    CHECK(song.track(2).mix() == core::TrackMix{});
    CHECK(song.track(3).mix() == core::TrackMix{});
}

// A <sound> in the music, on its own or in a direction, sets a MIDI
// instrument's volume and pan from where it stands (ADR-0191): at the part's
// very start it is the track's mix, later a sudden mix change.
TEST_CASE("MusicXML: a later MIDI volume or pan in a part is a mix change of its track",
          "[musicxml]") {
    using core::MixChange;
    using core::MixParameter;
    const auto sound = [](std::string_view inside) {
        return std::format(R"(<sound><midi-instrument id="P1-I1">{}</midi-instrument></sound>)",
                           inside);
    };
    const auto note = [](int divisions) {
        return std::format(R"(<note><pitch><step>C</step><octave>4</octave></pitch>)"
                           R"(<duration>{}</duration></note>)",
                           divisions);
    };
    const std::string xml =
        std::string(R"(<score-partwise version="4.0"><part-list>)"
                    R"(<score-part id="P1"><part-name>Strings</part-name>)"
                    R"(<midi-instrument id="P1-I1"><volume>80</volume></midi-instrument>)"
                    R"(</score-part><score-part id="P2"><part-name>Still</part-name>)"
                    R"(</score-part></part-list><part id="P1"><measure number="1">)"
                    R"(<attributes><divisions>2</divisions><time><beats>4</beats>)"
                    R"(<beat-type>4</beat-type></time></attributes>)") +
        // At the very start: the track's volume, in place of the part list's.
        sound("<volume>50</volume>") + note(2) +
        // A sound's own offset counts over its direction's.
        R"(<direction><direction-type><words>Louder</words></direction-type>)"
        R"(<offset>4</offset><sound><midi-instrument id="P1-I1"><volume>100</volume>)"
        R"(</midi-instrument><offset>1</offset></sound></direction>)" +
        // Of two at one place the last counts; 135 degrees is 45 to the right.
        R"(<sound><midi-instrument id="P1-I1"><pan>-45</pan></midi-instrument>)"
        R"(<midi-instrument id="P1-I1"><pan>135</pan></midi-instrument></sound>)" +
        note(4) +
        // The volume in force already: no change. A volume that is no number.
        sound("<volume>100</volume>") + sound("<volume>loud</volume>") + note(2) +
        // At the end of a measure: the start of the next.
        sound("<pan>0</pan>") + R"(</measure><measure number="2">)" + note(8) +
        R"(<backup><duration>8</duration></backup><forward><duration>4</duration>)"
        R"(</forward>)" +
        sound("<volume>25</volume><pan>-90</pan>") +
        R"(<forward><duration>4</duration></forward></measure></part>)"
        R"(<part id="P2"><measure number="1"><attributes><divisions>1</divisions>)"
        R"(</attributes><note><rest measure="yes"/><duration>4</duration></note>)"
        R"(</measure><measure number="2"><note><rest measure="yes"/>)"
        R"(<duration>4</duration></note></measure></part></score-partwise>)";
    const ImportResult result = parse(xml);
    CHECK(result.warnings.empty());
    const core::Song& song = result.song;
    REQUIRE(song.trackCount() == 2);
    CHECK(song.track(0).mix() == core::TrackMix{.volume = 0.5});
    CHECK(song.track(0).mixChanges() ==
          std::vector<MixChange>{
              {.measure = 0,
               .offset = core::Fraction(1, 4),
               .parameter = MixParameter::Pan,
               .value = 0.5},
              {.measure = 0, .offset = core::Fraction(3, 8), .value = 1.0},
              {.measure = 1, .parameter = MixParameter::Pan, .value = 0.0},
              {.measure = 1, .offset = core::Fraction(1, 2), .value = 0.25},
              {.measure = 1,
               .offset = core::Fraction(1, 2),
               .parameter = MixParameter::Pan,
               .value = -1.0},
          });
    CHECK(song.track(1).mixChanges().empty());

    // A pickup ends its measure: a sound before its first note stays the start
    // mix, one after its last note moves with it to the end of the measure.
    const ImportResult pickup = parse(
        std::string(R"(<score-partwise version="4.0"><part-list><score-part id="P1">)"
                    R"(<part-name>Strings</part-name></score-part></part-list><part id="P1">)"
                    R"(<measure number="0" implicit="yes"><attributes><divisions>2</divisions>)"
                    R"(<time><beats>4</beats><beat-type>4</beat-type></time></attributes>)") +
        sound("<volume>40</volume>") + note(2) + sound("<pan>45</pan>") +
        R"(</measure><measure number="1">)" + note(8) + "</measure></part></score-partwise>");
    CHECK(pickup.song.track(0).mix() == core::TrackMix{.volume = 0.4});
    CHECK(pickup.song.track(0).mixChanges() ==
          std::vector<MixChange>{{.measure = 1, .parameter = MixParameter::Pan, .value = 0.5}});
}

TEST_CASE("MusicXML: a later MIDI program in a part is a sound change of its track", "[musicxml]") {
    // ADR-0208: a <sound>'s program (1 to 128) at the very start is the
    // instrument's, later it changes the sound; a drum part keeps its kit.
    using core::MixChange;
    using core::MixParameter;
    const auto sound = [](std::string_view part, int program) {
        return std::format(R"(<sound><midi-instrument id="{}-I1"><midi-program>{})"
                           R"(</midi-program></midi-instrument></sound>)",
                           part, program);
    };
    const std::string note = R"(<note><pitch><step>C</step><octave>4</octave></pitch>)"
                             R"(<duration>2</duration></note>)";
    const std::string drum = R"(<note><unpitched><display-step>C</display-step>)"
                             R"(<display-octave>5</display-octave></unpitched>)"
                             R"(<duration>2</duration></note>)";
    const std::string attributes = R"(<attributes><divisions>1</divisions><time><beats>4</beats>)"
                                   R"(<beat-type>4</beat-type></time></attributes>)";
    const std::string xml =
        std::string(R"(<score-partwise version="4.0"><part-list>)"
                    R"(<score-part id="P1"><part-name>Guitar</part-name>)"
                    R"(<midi-instrument id="P1-I1"><midi-program>25</midi-program>)"
                    R"(</midi-instrument></score-part>)"
                    R"(<score-part id="P2"><part-name>Drums</part-name>)"
                    R"(<midi-instrument id="P2-I1"><midi-channel>10</midi-channel>)"
                    R"(<midi-unpitched>39</midi-unpitched></midi-instrument>)"
                    R"(</score-part></part-list>)"
                    R"(<part id="P1"><measure number="1">)") +
        attributes + sound("P1", 28) + note + note + R"(</measure><measure number="2">)" +
        sound("P1", 28) + note + sound("P1", 30) + note +
        R"(</measure></part><part id="P2"><measure number="1">)" + attributes +
        R"(<clef><sign>percussion</sign></clef>)" + drum + drum +
        R"(</measure><measure number="2">)" + sound("P2", 41) + drum + drum +
        R"(</measure></part></score-partwise>)";
    const ImportResult result = parse(xml);
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"Drums: instrument changes dropped (measure 2)"});
    const core::Song& song = result.song;
    REQUIRE(song.trackCount() == 2);
    CHECK(song.track(0).instrument().midiProgram == 27); // the start's, not the part list's
    CHECK(song.track(0).mixChanges() == std::vector<MixChange>{{.measure = 1,
                                                                .offset = core::Fraction(1, 2),
                                                                .parameter = MixParameter::Program,
                                                                .value = 29}});
    CHECK(song.track(1).mixChanges().empty());
}

TEST_CASE("MusicXML: drum notes use the General MIDI keys of their instruments", "[musicxml]") {
    const core::Song song = load("drums.musicxml").song;
    REQUIRE(song.trackCount() == 1);
    const core::Track& track = song.track(0);
    CHECK(track.name() == "Drumset");
    CHECK(track.instrument().kind == core::InstrumentKind::Percussion);
    CHECK(track.staff(0).clef() == core::Clef::Percussion);

    const core::Voice& voice = voiceOf(song, 0, 0, 0);
    REQUIRE(voice.beats.size() == 4);
    const auto keys = [&](std::size_t beat) {
        std::vector<int> midi;
        for (const core::Note& note : voice.beats[beat].notes) {
            midi.push_back(note.pitch.midiNumber());
        }
        return midi;
    };
    CHECK(keys(0) == std::vector<int>{36}); // bass drum
    CHECK(keys(1) == std::vector<int>{38}); // snare
    CHECK(keys(2) == std::vector<int>{36, 38});
    CHECK(keys(3) == std::vector<int>{38});
}

TEST_CASE("MusicXML: a part with a piano's sound is a keyboard on one staff too", "[musicxml]") {
    const auto kindOf = [](std::string_view program) {
        const std::string text = std::format(
            R"(<?xml version="1.0"?><score-partwise version="4.0"><part-list>)"
            R"(<score-part id="P1"><part-name>Melody</part-name>)"
            R"(<midi-instrument id="P1-I1">{}</midi-instrument></score-part></part-list>)"
            R"(<part id="P1"><measure number="1"><note><rest/><duration>4</duration>)"
            R"(<type>whole</type></note></measure></part></score-partwise>)",
            program);
        const core::Song read = parse(text).song;
        // Written and read again, it is the same.
        CHECK(parse(exportMusicXml(read).data).song.track(0).instrument() ==
              read.track(0).instrument());
        return read.track(0).instrument().kind;
    };
    CHECK(kindOf("<midi-program>1</midi-program>") == core::InstrumentKind::Keyboard);
    CHECK(kindOf("<midi-program>74</midi-program>") == core::InstrumentKind::Pitched);
    // Nothing says what plays it.
    CHECK(kindOf("") == core::InstrumentKind::Pitched);
}

TEST_CASE("MusicXML: transposing parts keep sounding pitch, concert key and written offset",
          "[musicxml]") {
    const ImportResult result = load("transposing.musicxml");
    const core::Song& song = result.song;
    REQUIRE(song.trackCount() == 2);
    REQUIRE(song.measureCount() == 2);
    CHECK(song.measureHeader(0).timeSignature == core::TimeSignature(3, 4));
    CHECK(song.measureHeader(0).keySignature == core::KeySignature()); // written D, concert C

    const core::Track& clarinet = song.track(0);
    CHECK(clarinet.name() == "Clarinet in Bb");
    CHECK(clarinet.instrument().midiProgram == 71);
    CHECK(clarinet.instrument().writtenOffset == 2);
    CHECK(clarinet.staff(0).clef() == core::Clef::Treble);
    // The pickup is filled with leading rests: the model has no partial measures.
    CHECK(summary(voiceOf(song, 0, 0, 0)) == "2=r 4=D5");
    CHECK(summary(voiceOf(song, 0, 0, 1)) == "2=E5 4=C5");

    const core::Track& bass = song.track(1);
    CHECK(bass.instrument().kind == core::InstrumentKind::Pitched);
    CHECK(bass.instrument().midiProgram == 33);
    CHECK(bass.instrument().writtenOffset == 12);
    CHECK(bass.staff(0).clef() == core::Clef::Bass8vb);
    CHECK(summary(voiceOf(song, 1, 0, 0)) == "2=r 4=A1");
    CHECK(summary(voiceOf(song, 1, 0, 1)) == "2.=D2");

    CHECK(hasWarning(result, "pickup", "measure 1"));
}

TEST_CASE("MusicXML: notes after a transposition change sound by it", "[musicxml]") {
    // ADR-0278: an E-flat clarinet, then a B-flat one, then the E-flat one
    // again, all in concert B-flat major: each note and key is read with the
    // transposition written before it, and the track stays written for the first.
    const ImportResult result = load("transposition-change.musicxml");
    const core::Song& song = result.song;
    REQUIRE(song.measureCount() == 4);
    for (std::size_t measure = 0; measure < 4; ++measure) {
        CHECK(song.measureHeader(measure).keySignature ==
              core::KeySignature(-2, core::KeyMode::Major));
    }
    CHECK(song.track(0).instrument().writtenOffset == -3);
    CHECK(summary(voiceOf(song, 0, 0, 0)) == "4=Eb5 4=F5 4=G5 4=A5");
    CHECK(summary(voiceOf(song, 0, 0, 1)) == "4=C5 4=D5 4=Eb5 4=F5");
    CHECK(summary(voiceOf(song, 0, 0, 2)) == "1=Bb4");
    CHECK(summary(voiceOf(song, 0, 0, 3)) == "1=Bb4");
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"Clarinet: notes after a transposition change written in the "
                                   "first transposition (2 times, first in measure 2)"});
}

TEST_CASE("MusicXML: a transposition first written after notes leaves them as they are",
          "[musicxml]") {
    // A rest and a cue note do not count: the transposition after them still
    // opens the part. One written after a note is a change (ADR-0278).
    const std::string change = R"(<attributes><transpose><diatonic>-5</diatonic>)"
                               R"(<chromatic>-9</chromatic></transpose></attributes>)";
    const std::string whole =
        R"(<note><pitch><step>C</step><octave>5</octave></pitch><duration>16</duration>)"
        R"(<type>whole</type></note>)";
    const ImportResult later =
        parse(onePart(whole + R"(</measure><measure number="2">)" + change + whole));
    CHECK(summary(voiceOf(later.song, 0, 0, 0)) == "1=C5");
    CHECK(summary(voiceOf(later.song, 0, 0, 1)) == "1=Eb4");
    CHECK(hasWarning(later, "transposition change", "measure 2"));
    CHECK(later.song.track(0).instrument().writtenOffset == 0);

    const ImportResult opening = parse(
        onePart(R"(<note><rest measure="yes"/><duration>16</duration></note></measure>)"
                R"(<measure number="2"><note><cue/><pitch><step>C</step><octave>5</octave></pitch>)"
                R"(<duration>16</duration></note></measure><measure number="3">)" +
                change + whole));
    CHECK(summary(voiceOf(opening.song, 0, 0, 2)) == "1=Eb4");
    CHECK_FALSE(hasWarning(opening, "transposition change", "measure"));
}

TEST_CASE("MusicXML: a chord over two staves keeps all its notes at their time", "[musicxml]") {
    const auto note = [](char step, int octave, int duration, std::string_view type, int staff,
                         std::string_view lead = "") {
        return std::format(R"(<note>{}<pitch><step>{}</step><octave>{}</octave></pitch>)"
                           R"(<duration>{}</duration><voice>1</voice><type>{}</type>)"
                           R"(<staff>{}</staff></note>)",
                           lead, step, octave, duration, type, staff);
    };
    const std::string_view chord = "<chord/>";
    const std::string graces = R"(<note><grace/><pitch><step>D</step><octave>5</octave></pitch>)"
                               R"(<voice>1</voice><staff>1</staff></note>)"
                               R"(<note><grace/><chord/><pitch><step>D</step><octave>3</octave>)"
                               R"(</pitch><voice>1</voice><staff>2</staff></note>)";
    // Staff 2 already has an earlier beat when the B2 crosses to it.
    const ImportResult result = parse(
        onePart("<attributes><staves>2</staves></attributes>" + note('G', 2, 4, "quarter", 2) +
                graces + note('A', 5, 4, "quarter", 1) + note('B', 2, 4, "quarter", 2, chord) +
                note('E', 5, 8, "half", 1) + note('C', 3, 8, "half", 2, chord)));
    const core::Voice& upper = voiceOf(result.song, 0, 0, 0);
    CHECK(summary(upper) == "4=r 4=A5+B2 2=E5+C3");
    CHECK(summary(voiceOf(result.song, 0, 1, 0)) == "4=G2 4=r 2=r");
    REQUIRE(upper.beats.at(1).graces.size() == 1);
    CHECK(upper.beats.at(1).graces[0].notes.size() == 2);
    CHECK(hasWarning(result, "another staff", "measure 1"));
}

TEST_CASE("MusicXML: a let-ring tie is let ring", "[musicxml]") {
    const ImportResult result = parse(
        onePart(R"(<note><pitch><step>C</step><octave>4</octave></pitch><duration>16</duration>)"
                R"(<type>whole</type><notations><tied type="let-ring"/></notations></note>)"));
    CHECK(noteOf(result.song, 0, 0).effects.letRing);
    CHECK_FALSE(noteOf(result.song, 0, 0).effects.tiedFromPrevious);
}

TEST_CASE("MusicXML: every corpus file imports to a valid song that the native format keeps",
          "[musicxml]") {
    int files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(corpusDir())) {
        if (entry.path().extension() != ".musicxml") {
            continue;
        }
        ++files;
        CAPTURE(entry.path().filename().string());
        const core::Song song = load(entry.path().filename().string().c_str()).song;
        CHECK(core::validate(song).empty());
        const auto reread = ghostnote::io::songFromJson(ghostnote::io::songToJson(song));
        REQUIRE(reread.has_value());
        CHECK(*reread == song);
    }
    CHECK(files >= 5);
}

TEST_CASE("MusicXML: parts read on several threads give the same result as on one", "[musicxml]") {
    // Six parts; each drops something different, so warning order is checked too.
    constexpr std::array<std::string_view, 6> kExtras{
        "",
        "<harmony><numeral><numeral-root>5</numeral-root></numeral><kind>major</kind></harmony>",
        "<figured-bass><figure><figure-number>6</figure-number></figure></figured-bass>",
        "",
        R"(<direction><direction-type><octave-shift type="down" size="22"/></direction-type></direction>)",
        "<barline><fermata/></barline>"};
    std::string xml = R"(<score-partwise version="4.0"><part-list>)";
    for (std::size_t p = 0; p < kExtras.size(); ++p) {
        xml +=
            std::format(R"(<score-part id="P{0}"><part-name>Part {0}</part-name></score-part>)", p);
    }
    xml += "</part-list>";
    for (std::size_t p = 0; p < kExtras.size(); ++p) {
        xml += std::format(R"(<part id="P{}">)", p);
        for (int m = 0; m < 40; ++m) {
            xml += std::format(R"(<measure number="{}">)", m + 1);
            if (m == 0) {
                xml += "<attributes><divisions>1</divisions><time><beats>4</beats>"
                       "<beat-type>4</beat-type></time></attributes>";
            }
            if (m % 7 == 3) {
                xml += kExtras[p];
            }
            for (int b = 0; b < 4; ++b) {
                xml += std::format(R"(<note><pitch><step>{}</step><octave>{}</octave></pitch>)"
                                   "<duration>1</duration><type>quarter</type></note>",
                                   "CDEFGAB"[(m + b + static_cast<int>(p)) % 7], 3 + p % 3);
            }
            xml += "</measure>";
        }
        xml += "</part>";
    }
    xml += "</score-partwise>";

    const auto serial = importMusicXml(xml, {.threads = 1});
    if (!serial) {
        FAIL(serial.error().message);
    }
    CHECK(serial->song.trackCount() == kExtras.size());
    CHECK(serial->warnings.size() == 4);
    for (const unsigned threads : {2U, 3U, 8U}) {
        CAPTURE(threads);
        const auto parallel = importMusicXml(xml, {.threads = threads});
        REQUIRE(parallel.has_value());
        CHECK(parallel->song == serial->song);
        CHECK(parallel->warnings == serial->warnings);
    }
    for (const auto& entry : std::filesystem::directory_iterator(corpusDir())) {
        CAPTURE(entry.path().filename().string());
        const auto one = importMusicXmlFile(entry.path(), {.threads = 1});
        const auto many = importMusicXmlFile(entry.path(), {.threads = 4});
        REQUIRE((one.has_value() && many.has_value()));
        CHECK(one->song == many->song);
        CHECK(one->warnings == many->warnings);
    }
}

TEST_CASE("MusicXML: notes without a type and gaps are written as standard values", "[musicxml]") {
    // divisions 4: 6 = dotted quarter, then a 5-division rest (quarter + 16th)
    // and a 5-division forward gap before the last note.
    const ImportResult result =
        parse(onePart(R"(<note><pitch><step>C</step><octave>4</octave></pitch>)"
                      R"(<duration>6</duration></note>)"
                      R"(<note><rest/><duration>5</duration></note>)"
                      R"(<forward><duration>4</duration></forward>)"
                      R"(<note><pitch><step>D</step><octave>4</octave></pitch>)"
                      R"(<duration>1</duration><type>16th</type></note>)"));
    CHECK(summary(voiceOf(result.song, 0, 0, 0)) == "4.=C4 4=r 16=r 4=r 16=D4");
    CHECK(result.warnings.empty());
}

TEST_CASE("MusicXML: wedges become hairpins on the beats under them", "[musicxml]") {
    const auto note = [](const char* step, int duration) {
        return std::string(R"(<note><pitch><step>)") + step +
               R"(</step><octave>4</octave></pitch><duration>)" + std::to_string(duration) +
               "</duration></note>";
    };
    const auto wedge = [](const char* type) {
        return std::string(R"(<direction placement="below"><direction-type><wedge type=")") + type +
               R"("/></direction-type></direction>)";
    };
    // C D <E F | G> A2., then a crescendo stopped at the end of the last measure.
    const ImportResult result = parse(onePart(
        note("C", 4) + note("D", 4) + wedge("diminuendo") + note("E", 4) + note("F", 4) +
        R"(</measure><measure number="2">)" + note("G", 4) + wedge("stop") + note("A", 12) +
        R"(</measure><measure number="3">)" + wedge("crescendo") + note("B", 16) + wedge("stop")));
    CHECK(result.warnings.empty());
    const auto hairpins = [&result](std::size_t m) {
        std::vector<core::Hairpin> kinds;
        for (const core::Beat& beat : voiceOf(result.song, 0, 0, m).beats) {
            kinds.push_back(beat.effects.hairpin);
        }
        return kinds;
    };
    using enum core::Hairpin;
    CHECK(hairpins(0) == std::vector{None, None, Diminuendo, Diminuendo});
    CHECK(hairpins(1) == std::vector{Diminuendo, None});
    CHECK(hairpins(2) == std::vector{Crescendo});
}

TEST_CASE("MusicXML: fermatas hold their beats", "[musicxml]") {
    // ADR-0085: by shape, on any note of a chord, on a rest and on a whole
    // measure's rest, which becomes a rest of its length to carry it.
    const auto fermata = [](const char* shape) {
        return std::string(R"(<notations><fermata type="upright">)") + shape +
               "</fermata></notations>";
    };
    const ImportResult result = parse(onePart(
        R"(<note><pitch><step>C</step><octave>4</octave></pitch><duration>4</duration>)" +
        fermata("angled") + "</note>" +
        R"(<note><pitch><step>E</step><octave>4</octave></pitch><duration>4</duration></note>)"
        R"(<note><chord/><pitch><step>G</step><octave>4</octave></pitch><duration>4</duration>)" +
        fermata("") + "</note>" + R"(<note><rest/><duration>4</duration>)" + fermata("square") +
        "</note>" +
        R"(<note><pitch><step>D</step><octave>4</octave></pitch><duration>4</duration>)"
        R"(<notations><fermata type="inverted">curlew</fermata></notations></note>)"
        R"(</measure><measure number="2"><note><rest measure="yes"/><duration>16</duration>)" +
        fermata("double-square") + "</note>"));
    CHECK(result.warnings.empty());
    using enum core::Fermata;
    const auto& first = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(first.size() == 4);
    CHECK(first[0].effects.fermata == Short);
    CHECK(first[1].effects.fermata == Normal);
    CHECK(first[2].effects.fermata == Long);
    CHECK(first[2].isRest());
    CHECK(first[3].effects.fermata == Normal);
    const auto& second = voiceOf(result.song, 0, 0, 1).beats;
    REQUIRE(second.size() == 1);
    CHECK(second[0].isRest());
    CHECK(second[0].duration == core::Duration(core::NoteValue::Whole));
    CHECK(second[0].effects.fermata == Long);
}

TEST_CASE("MusicXML: slurs join the beats from their start to their stop", "[musicxml]") {
    // ADR-0086: every beat from a slur's start to the beat before its stop is
    // slurred to the next, across barlines; a note that ends one slur and
    // starts the next joins them, and a slur inside another adds nothing.
    const auto slurs = [](std::string_view marks) {
        return std::format("<notations>{}</notations>", marks);
    };
    const std::string start = R"(<slur type="start" number="1"/>)";
    const std::string stop = R"(<slur type="stop" number="1"/>)";
    const ImportResult result = parse(onePart(
        quarterNote("C", slurs(start)) + quarterNote("D", "") + quarterNote("E", slurs(stop)) +
        quarterNote("F", slurs(start)) + R"(</measure><measure number="2">)" +
        quarterNote("G", "") + quarterNote("A", slurs(stop)) + quarterNote("B", slurs(start)) +
        quarterNote("C", slurs(start + stop)) + R"(</measure><measure number="3">)" +
        quarterNote("D", slurs(stop)) + quarterNote("E", slurs(start)) +
        quarterNote("F", slurs(R"(<slur type="start" number="2" placement="below"/>)")) +
        quarterNote("G", slurs(R"(<slur type="stop" number="2"/>)")) +
        R"(</measure><measure number="4"><note><pitch><step>A</step><octave>4</octave></pitch>)"
        R"(<duration>16</duration><voice>1</voice><type>whole</type>)" +
        slurs(stop) + "</note>"));
    CHECK(result.warnings.empty());
    const auto slurred = [&](std::size_t m) {
        std::vector<bool> flags;
        for (const core::Beat& beat : voiceOf(result.song, 0, 0, m).beats) {
            flags.push_back(beat.effects.slur);
        }
        return flags;
    };
    CHECK(slurred(0) == std::vector{true, true, false, true});
    CHECK(slurred(1) == std::vector{true, false, true, true});
    CHECK(slurred(2) == std::vector{false, true, true, true});
    CHECK(slurred(3) == std::vector{false});
}

TEST_CASE("MusicXML: slurs from grace notes, between voices or without an end are dropped",
          "[musicxml]") {
    const ImportResult result = parse(onePart(
        R"(<note><grace slash="yes"/><pitch><step>B</step><octave>3</octave></pitch>)"
        R"(<voice>1</voice><type>eighth</type><notations><slur type="start"/></notations></note>)" +
        quarterNote("C", R"(<notations><slur type="stop"/></notations>)") +
        quarterNote("D", R"(<notations><slur type="start" number="3"/></notations>)") +
        quarterNote("E", "") + quarterNote("F", "") +
        R"(<backup><duration>16</duration></backup>)"
        R"(<note><pitch><step>C</step><octave>3</octave></pitch><duration>8</duration>)"
        R"(<voice>2</voice><type>half</type><notations><slur type="stop" number="3"/>)"
        R"(</notations></note><note><pitch><step>D</step><octave>3</octave></pitch>)"
        R"(<duration>8</duration><voice>2</voice><type>half</type><notations>)"
        R"(<slur type="start" number="4"/></notations></note>)"));
    CHECK(hasWarning(result, "slurs on grace notes dropped", "measure 1"));
    CHECK(hasWarning(result, "slurs between voices dropped", "measure 1"));
    CHECK(hasWarning(result, "slurs without an end dropped", "measure 1"));
    for (std::size_t v = 0; v < 2; ++v) {
        for (const core::Beat& beat : voiceOf(result.song, 0, 0, 0, v).beats) {
            CHECK_FALSE(beat.effects.slur);
        }
    }
}

TEST_CASE("MusicXML: clef changes hold from the measure they start", "[musicxml][clef]") {
    // ADR-0087: a change at a measure's start is its own; one after the
    // measure's notes, or in the middle of them (with a warning), goes to the
    // next measure.
    const auto clef = [](std::string_view sign, int line) {
        return std::format("<attributes><clef><sign>{}</sign><line>{}</line></clef></attributes>",
                           sign, line);
    };
    const std::string four =
        quarterNote("C", "") + quarterNote("D", "") + quarterNote("E", "") + quarterNote("F", "");
    const ImportResult result = parse(
        onePart(clef("G", 2) + four + R"(</measure><measure number="2">)" + clef("F", 4) + four +
                R"(</measure><measure number="3">)" + four + clef("C", 3) +
                R"(</measure><measure number="4">)" + quarterNote("G", "") + quarterNote("A", "") +
                clef("G", 2) + quarterNote("B", "") + quarterNote("C", "") +
                R"(</measure><measure number="5">)" + clef("G", 2) + four));
    const core::Staff& staff = result.song.track(0).staff(0);
    REQUIRE(result.song.measureCount() == 5);
    CHECK(staff.clef() == core::Clef::Treble);
    CHECK(staff.measure(0).clef == std::nullopt);
    CHECK(staff.measure(1).clef == core::Clef::Bass);
    CHECK(staff.measure(2).clef == std::nullopt);
    CHECK(staff.measure(3).clef == core::Clef::Alto);
    CHECK(staff.measure(4).clef == core::Clef::Treble);
    CHECK(staff.clefAt(2) == core::Clef::Bass);
    CHECK(result.warnings.size() == 1);
    CHECK(
        hasWarning(result, "clef changes inside a measure moved to the next measure", "measure 4"));
}

TEST_CASE("MusicXML: tuning changes retune the strings from the measure they start",
          "[musicxml][tuning]") {
    // ADR-0201: <staff-tuning> in a later measure's <staff-details> retunes
    // the staff from there, and its frets are read under the new tuning: A2
    // at the seventh fret of the dropped low string needs no correction. A
    // change after a measure's notes goes to the next measure, one in the
    // middle of them too (with a warning), and one of another number of
    // strings is dropped.
    const auto details = [](std::string_view low, int strings) {
        constexpr std::array<std::string_view, 5> kUpper{"A2", "D3", "G3", "B3", "E4"};
        std::string text = "<attributes><staff-details>";
        for (int line = 1; line <= strings; ++line) {
            const std::string_view open =
                line == 1 ? low : kUpper[static_cast<std::size_t>(line - 2)];
            text += std::format("<staff-tuning line=\"{}\"><tuning-step>{}</tuning-step>"
                                "<tuning-octave>{}</tuning-octave></staff-tuning>",
                                line, open.substr(0, 1), open.substr(1));
        }
        return text + "</staff-details></attributes>";
    };
    const auto a2 = [](int fret, std::string_view type = "whole") {
        return std::format("<note><pitch><step>A</step><octave>2</octave></pitch>"
                           "<duration>{}</duration><voice>1</voice><type>{}</type><notations>"
                           "<technical><string>6</string><fret>{}</fret></technical>"
                           "</notations></note>",
                           type == "whole" ? 16 : 8, type, fret);
    };
    const ImportResult result = parse(
        onePart(details("E2", 6) + a2(5) + R"(</measure><measure number="2">)" + details("D2", 6) +
                a2(7) + R"(</measure><measure number="3">)" + a2(7) + details("E2", 6) +
                R"(</measure><measure number="4">)" + a2(5) + R"(</measure><measure number="5">)" +
                a2(5, "half") + details("D2", 6) + a2(5, "half") +
                R"(</measure><measure number="6">)" + details("C2", 4) + a2(7)));
    REQUIRE(result.song.measureCount() == 6);
    const core::Staff& staff = result.song.track(0).staff(0);
    const core::Tuning standard = core::Tuning::standardGuitar();
    const core::Tuning dropD = core::Tuning::preset("guitar-drop-d").value();
    REQUIRE(staff.tuning() == standard);
    CHECK(!staff.measure(0).tuning);
    CHECK(*staff.measure(1).tuning == dropD);
    CHECK(!staff.measure(2).tuning);
    CHECK(*staff.measure(3).tuning == standard);
    CHECK(!staff.measure(4).tuning);
    CHECK(*staff.measure(5).tuning == dropD);
    const core::Note& dropped = staff.measure(1).voices[0].beats.at(0).notes.at(0);
    CHECK(dropped.pitch.toString() == "A2");
    CHECK(dropped.position->fret == 7);
    CHECK(core::validate(result.song).empty());
    CHECK(result.warnings.size() == 2);
    CHECK(hasWarning(result, "tuning changes inside a measure moved to the next measure",
                     "measure 5"));
    CHECK(hasWarning(result, "tuning changes to another number of strings dropped", "measure 6"));
}

TEST_CASE("MusicXML: a measure repeat style makes measure repeats", "[musicxml][simile]") {
    // ADR-0102: <measure-repeat type="start"> with the measures each repeat
    // holds, until type="stop" (the first measure shown again); the notes
    // written out under the sign are what the repeat plays, so they go.
    const auto style = [](std::string_view repeat) {
        return std::format("<attributes><measure-style>{}</measure-style></attributes>", repeat);
    };
    const std::string four =
        quarterNote("C", "") + quarterNote("D", "") + quarterNote("E", "") + quarterNote("F", "");
    const std::string other =
        quarterNote("G", "") + quarterNote("A", "") + quarterNote("B", "") + quarterNote("C", "");
    const ImportResult result = parse(onePart(
        four + R"(</measure><measure number="2">)" +
        style(R"(<measure-repeat type="start">1</measure-repeat>)") + four +
        R"(</measure><measure number="3">)" + four + R"(</measure><measure number="4">)" +
        style(R"(<measure-repeat type="stop"/>)") + other + R"(</measure><measure number="5">)" +
        style(R"(<measure-repeat type="start" slashes="2">2</measure-repeat>)") + four +
        R"(</measure><measure number="6">)" + other + R"(</measure><measure number="7">)" +
        style(R"(<measure-repeat type="stop"/>)") + four + R"(</measure><measure number="8">)" +
        style(R"(<measure-repeat type="start">3</measure-repeat>)") + four));
    const core::Staff& staff = result.song.track(0).staff(0);
    REQUIRE(result.song.measureCount() == 8);
    using core::MeasureRepeat;
    const std::array expected{MeasureRepeat::None,     MeasureRepeat::One,
                              MeasureRepeat::One,      MeasureRepeat::None,
                              MeasureRepeat::TwoFirst, MeasureRepeat::TwoSecond,
                              MeasureRepeat::None,     MeasureRepeat::None};
    for (std::size_t m = 0; m < expected.size(); ++m) {
        CAPTURE(m);
        CHECK(staff.measure(m).repeat == expected[m]);
        CHECK(staff.measure(m).isEmpty() == (expected[m] != MeasureRepeat::None));
    }
    CHECK(core::repeatSource(result.song, staff, 2) == 0);
    CHECK(core::repeatSource(result.song, staff, 5) == 3);
    CHECK(result.warnings.size() == 1);
    CHECK(hasWarning(result, "measure repeats of more than two measures dropped", "measure 8"));
}

TEST_CASE("MusicXML: swing is a triplet feel until the next one", "[musicxml][feel]") {
    // ADR-0104: in a <sound> on its own or in a direction; 2:1, 3:1 and 1:3
    // pairs of eighths or sixteenths, <straight/> ends it.
    const auto swing = [](std::string_view inside) {
        return std::format("<sound><swing>{}</swing></sound>", inside);
    };
    const auto ratio = [](int first, int second, std::string_view type) {
        return std::format("<first>{}</first><second>{}</second>{}", first, second,
                           type.empty() ? std::string()
                                        : std::format("<swing-type>{}</swing-type>", type));
    };
    const std::string whole =
        quarterNote("C", "") + quarterNote("D", "") + quarterNote("E", "") + quarterNote("F", "");
    const std::array<std::string, 8> opening{
        swing(ratio(2, 1, "")),
        "",
        R"(<direction><direction-type><words>Swing</words></direction-type>)" +
            swing(ratio(3, 1, "16th")) + "</direction>",
        swing(ratio(1, 3, "eighth")),
        swing("<straight/>"),
        swing(ratio(4, 2, "16th")),
        swing(ratio(3, 2, "eighth")),
        swing(ratio(2, 1, "quarter")),
    };
    std::string measures;
    for (std::size_t m = 0; m < opening.size(); ++m) {
        if (m > 0) {
            measures += std::format(R"(</measure><measure number="{}">)", m + 1);
        }
        measures += opening[m] + whole;
    }
    const ImportResult result = parse(onePart(measures));
    REQUIRE(result.song.measureCount() == opening.size());
    using core::TripletFeel;
    const std::array expected{
        TripletFeel::Eighth,         TripletFeel::Eighth,   TripletFeel::DottedSixteenth,
        TripletFeel::ScottishEighth, TripletFeel::None,     TripletFeel::Sixteenth,
        TripletFeel::Sixteenth,      TripletFeel::Sixteenth};
    for (std::size_t m = 0; m < expected.size(); ++m) {
        CAPTURE(m);
        CHECK(result.song.measureHeader(m).tripletFeel == expected[m]);
    }
    CHECK(result.warnings.size() == 1);
    CHECK(hasWarning(result, "unusual swing dropped", "2 times, first in measure 7"));
}

TEST_CASE("MusicXML: a light-light barline is a double barline", "[musicxml][barline]") {
    // ADR-0103: on the right of a measure, or on the left of the next; the
    // other styles change nothing.
    const auto barline = [](std::string_view location, std::string_view style) {
        return std::format(R"(<barline location="{}"><bar-style>{}</bar-style></barline>)",
                           location, style);
    };
    const std::string whole =
        quarterNote("C", "") + quarterNote("D", "") + quarterNote("E", "") + quarterNote("F", "");
    const ImportResult result = parse(
        onePart(whole + barline("right", "light-light") + R"(</measure><measure number="2">)" +
                whole + R"(</measure><measure number="3">)" + barline("left", "light-light") +
                whole + R"(</measure><measure number="4">)" + whole + barline("right", "dashed") +
                R"(</measure><measure number="5">)" + whole + barline("right", "light-heavy")));
    REQUIRE(result.song.measureCount() == 5);
    CHECK(result.warnings.empty());
    const std::array expected{true, true, false, false, false};
    for (std::size_t m = 0; m < expected.size(); ++m) {
        CAPTURE(m);
        CHECK(result.song.measureHeader(m).doubleBar == expected[m]);
    }
}

TEST_CASE("MusicXML: clef changes keep the staff's octave and its percussion", "[musicxml][clef]") {
    const auto part = [](std::string_view first, std::string_view change) {
        return parse(onePart(std::format("<attributes>{}</attributes>", first) +
                             quarterNote("C", "") + R"(</measure><measure number="2">)" +
                             std::format("<attributes>{}</attributes>", change) +
                             quarterNote("C", "")));
    };
    const std::string octaveTreble =
        "<clef><sign>G</sign><line>2</line><clef-octave-change>-1</clef-octave-change></clef>";
    const std::string octaveBass =
        "<clef><sign>F</sign><line>4</line><clef-octave-change>-1</clef-octave-change></clef>";

    // A guitar's octave clef changes to the bass clef an octave down.
    ImportResult result = part(octaveTreble, octaveBass);
    CHECK(result.warnings.empty());
    CHECK(result.song.track(0).staff(0).clef() == core::Clef::Treble8vb);
    CHECK(result.song.track(0).staff(0).measure(1).clef == core::Clef::Bass8vb);

    // Its octave is the staff's: a change without it keeps it, with a warning.
    result = part(octaveTreble, "<clef><sign>F</sign><line>4</line></clef>");
    CHECK(result.song.track(0).staff(0).measure(1).clef == core::Clef::Bass8vb);
    CHECK(hasWarning(result, "clef octave changes dropped", "measure 2"));

    // The same of a C clef, which a tenor clef with an 8 under it is not.
    result = part(octaveTreble, "<clef><sign>C</sign><line>4</line></clef>");
    CHECK(result.song.track(0).staff(0).measure(1).clef == core::Clef::Tenor);
    CHECK(hasWarning(result, "clef octave changes dropped", "measure 2"));
    result = part("<clef><sign>C</sign><line>4</line>"
                  "<clef-octave-change>-1</clef-octave-change></clef>",
                  octaveBass);
    CHECK(result.warnings.empty());
    CHECK(result.song.track(0).instrument().writtenOffset == 12);
    CHECK(result.song.track(0).staff(0).clef() == core::Clef::Tenor);
    CHECK(result.song.track(0).staff(0).measure(1).clef == core::Clef::Bass);

    // Both staves of a part are written in one octave, the first one's.
    result = part("<staves>2</staves><clef number=\"1\"><sign>G</sign><line>2</line></clef>"
                  "<clef number=\"2\"><sign>F</sign><line>4</line>"
                  "<clef-octave-change>-1</clef-octave-change></clef>",
                  "");
    CHECK(result.song.track(0).staff(1).clef() == core::Clef::Bass);
    CHECK(hasWarning(result, "clef octave changes dropped", ""));

    // Percussion clefs do not change.
    result =
        part("<clef><sign>G</sign><line>2</line></clef>", "<clef><sign>percussion</sign></clef>");
    CHECK(result.song.track(0).staff(0).measure(1).clef == std::nullopt);
    CHECK(hasWarning(result, "clef changes dropped", "measure 2"));
}

TEST_CASE("MusicXML: repeats and alternate endings belong to their measures", "[musicxml]") {
    // |: 1 |1.2. 2 :|3. 3 |, played three times, as notation programs write it.
    const std::string rest = R"(<note><rest measure="yes"/><duration>16</duration></note>)";
    const ImportResult result = parse(
        onePart(R"(<barline location="left"><bar-style>heavy-light</bar-style>)"
                R"(<repeat direction="forward"/></barline>)" +
                rest +
                R"(</measure><measure number="2"><barline location="left">)"
                R"(<ending number="1, 2" type="start">1., 2.</ending></barline>)" +
                rest +
                R"(<barline location="right"><bar-style>light-heavy</bar-style>)"
                R"(<ending number="1, 2" type="stop"/><repeat direction="backward" times="3"/>)"
                R"(</barline></measure><measure number="3"><barline location="left">)"
                R"(<ending number="3" type="start">3.</ending></barline>)" +
                rest +
                R"(<barline location="right"><ending number="3" type="discontinue"/></barline>)"
                R"(</measure><measure number="4">)" +
                rest));
    CHECK(result.warnings.empty());
    const core::Song& song = result.song;
    REQUIRE(song.measureCount() == 4);
    CHECK(song.measureHeader(0).repeatStart);
    CHECK(song.measureHeader(1).repeatTimes == 3);
    CHECK(song.measureHeader(1).alternateEndings == 0b011);
    CHECK(song.measureHeader(2).alternateEndings == 0b100);
    CHECK(song.measureHeader(3).alternateEndings == 0);
    CHECK(song.playOrder() == std::vector<std::size_t>{0, 1, 0, 1, 0, 2, 3});
}

TEST_CASE("MusicXML: signs and jumps become measure marks", "[musicxml]") {
    // 1 | 2 segno | 3 To Coda | 4 D.S. al Coda | 5 coda | 6, written the ways
    // notation programs write them: a glyph with a <sound>, text alone, text
    // with a <sound>, a sign on the barline (ADR-0049).
    const std::string rest = R"(<note><rest measure="yes"/><duration>16</duration></note>)";
    const ImportResult result = parse(onePart(
        R"(<direction><direction-type><words>dolce</words></direction-type></direction>)" + rest +
        R"(</measure><measure number="2"><direction placement="above"><direction-type>)"
        R"(<segno/></direction-type><sound segno="segno"/></direction>)" +
        rest + R"(</measure><measure number="3">)" + rest +
        R"(<direction><direction-type><coda/></direction-type><direction-type>)"
        R"(<words>To Coda</words></direction-type></direction>)"
        R"(</measure><measure number="4">)" +
        rest +
        R"(<direction><direction-type><words>D.S. al Coda</words></direction-type>)"
        R"(<sound dalsegno="segno"/></direction>)"
        R"(</measure><measure number="5"><barline location="left"><coda/></barline>)" +
        rest + R"(</measure><measure number="6">)" + rest));
    const core::Song& song = result.song;
    REQUIRE(song.measureCount() == 6);
    // Other text goes on the measure rest, written out as a rest so that it
    // has a beat (ADR-0096). Navigation text is not a beat's.
    CHECK(result.warnings.empty());
    const auto& first = voiceOf(song, 0, 0, 0).beats;
    REQUIRE(first.size() == 1);
    CHECK(first[0].isRest());
    REQUIRE(first[0].text);
    CHECK(*first[0].text == "dolce");
    CHECK(voiceOf(song, 0, 0, 1).beats.empty()); // the segno is no beat's text
    CHECK(song.measureHeader(1).segno);
    CHECK(song.measureHeader(2).toCoda);
    CHECK_FALSE(song.measureHeader(2).coda); // the glyph decorates "To Coda"
    CHECK(song.measureHeader(3).jump == core::JumpTo::Segno);
    CHECK(song.measureHeader(3).jumpThen == core::JumpThen::Coda);
    CHECK(song.measureHeader(4).coda);
    CHECK(song.playOrder() == std::vector<std::size_t>{0, 1, 2, 3, 1, 2, 4, 5});
}

TEST_CASE("MusicXML: a jump given only for playback ends where the song says", "[musicxml]") {
    // <sound dacapo="yes"/> says where the jump goes, not where it ends: the
    // song has a Fine, so it is D.C. al Fine.
    const std::string rest = R"(<note><rest measure="yes"/><duration>16</duration></note>)";
    const ImportResult result =
        parse(onePart(rest + R"(</measure><measure number="2">)" + rest +
                      R"(<sound fine="yes"/></measure><measure number="3">)" + rest +
                      R"(<direction><sound dacapo="yes"/></direction>)"));
    CHECK(result.warnings.empty());
    const core::Song& song = result.song;
    CHECK(song.measureHeader(1).fine);
    CHECK(song.measureHeader(2).jump == core::JumpTo::Start);
    CHECK(song.measureHeader(2).jumpThen == core::JumpThen::Fine);
    CHECK(song.playOrder() == std::vector<std::size_t>{0, 1, 2, 0, 1});
}

TEST_CASE("MusicXML: a fifth voice on a staff is dropped with a warning", "[musicxml]") {
    std::string measure;
    for (int voice = 1; voice <= 5; ++voice) {
        if (voice > 1) {
            measure += "<backup><duration>16</duration></backup>";
        }
        measure +=
            std::format(R"(<note><pitch><step>C</step><octave>{}</octave></pitch>)"
                        R"(<duration>16</duration><voice>{}</voice><type>whole</type></note>)",
                        voice + 1, voice);
    }
    const ImportResult result = parse(onePart(measure));
    for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
        CHECK(voiceOf(result.song, 0, 0, 0, v).beats.size() == 1);
    }
    CHECK(hasWarning(result, "voice", "measure 1"));
}

TEST_CASE("MusicXML: compressed .mxl files are read through their container", "[musicxml]") {
    const std::string melody = readText(corpusDir() / "melody.musicxml");
    const std::string container =
        R"(<?xml version="1.0" encoding="UTF-8"?><container><rootfiles>)"
        R"(<rootfile full-path="score/melody.musicxml" )"
        R"(media-type="application/vnd.recordare.musicxml+xml"/></rootfiles></container>)";

    SECTION("with META-INF/container.xml") {
        const auto bytes = zipOf({{"mimetype", "application/vnd.recordare.musicxml"},
                                  {"META-INF/container.xml", container},
                                  {"score/melody.musicxml", melody}});
        const auto result = importMusicXmlBytes(bytes);
        REQUIRE(result.has_value());
        CHECK(result->song.info().title == "Corpus Melody");
    }
    SECTION("without a container, the first score in the archive") {
        const auto bytes = zipOf({{"melody.musicxml", melody}});
        const auto result = importMusicXmlBytes(bytes);
        REQUIRE(result.has_value());
        CHECK(result->song.measureCount() == 4);
    }
    SECTION("a container that names a missing file") {
        const auto bytes = zipOf({{"META-INF/container.xml", container}});
        const auto result = importMusicXmlBytes(bytes);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().message.find("score/melody.musicxml") != std::string::npos);
    }
    SECTION("uncompressed text through the same entry point") {
        const auto* begin = reinterpret_cast<const std::uint8_t*>(melody.data());
        const auto result = importMusicXmlBytes({begin, melody.size()});
        REQUIRE(result.has_value());
        CHECK(result->song.trackCount() == 1);
    }
}

TEST_CASE("MusicXML: damaged documents never crash and import to loadable songs", "[musicxml]") {
    std::mt19937 random(20261123);
    constexpr std::array<std::string_view, 12> kNoise{
        "-1", "999999999", "-999999999", "0", "x", "", "1e308", "nan", "3+", "TAB", "37", "-7"};
    std::uniform_int_distribution<std::size_t> pickNoise(0, kNoise.size() - 1);
    const auto check = [](std::string_view xml) {
        const auto result = importMusicXml(xml);
        if (result) {
            // Whatever was read must be a model the native format accepts.
            REQUIRE(
                ghostnote::io::songFromJson(ghostnote::io::songToJson(result->song)).has_value());
        }
    };
    for (const auto& entry : std::filesystem::directory_iterator(corpusDir())) {
        const std::string text = readText(entry.path());
        CAPTURE(entry.path().filename().string());
        for (std::size_t cut = 0; cut < text.size(); cut += 61) {
            check(std::string_view(text).substr(0, cut));
        }
        std::uniform_int_distribution<std::size_t> where(0, text.size() - 1);
        for (int round = 0; round < 300; ++round) {
            // Replace the text after a random tag with noise.
            std::string damaged = text;
            const std::size_t open = damaged.find('>', where(random));
            const std::size_t close =
                open == std::string::npos ? std::string::npos : damaged.find('<', open + 1);
            if (close == std::string::npos) {
                continue;
            }
            damaged.replace(open + 1, close - open - 1, kNoise[pickNoise(random)]);
            CAPTURE(round, damaged.substr(open > 80 ? open - 80 : 0, 160));
            check(damaged);
        }
    }
}

TEST_CASE("MusicXML: unreadable documents are errors with a reason", "[musicxml]") {
    const auto message = [](std::string_view xml) {
        const auto result = importMusicXml(xml);
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    CHECK(message("<score-partwise><part-list>").find("invalid XML") != std::string::npos);
    CHECK(message(R"(<score-timewise version="4.0"/>)").find("timewise") != std::string::npos);
    CHECK(message("<html/>").find("not a MusicXML score") != std::string::npos);

    const auto missing = importMusicXmlFile(corpusDir() / "no-such-file.musicxml");
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().message == "cannot open the file");
}

TEST_CASE("MusicXML: transposed keys move by the whole interval, so flat keys stay flat",
          "[musicxml]") {
    // Alto saxophone (sounds a major sixth lower) written in E-flat major: the
    // concert key is G-flat major, not its enharmonic F-sharp major.
    const ImportResult result = parse(
        R"(<score-partwise version="4.0"><part-list><score-part id="P1">)"
        R"(<part-name>Alto Saxophone</part-name></score-part></part-list><part id="P1">)"
        R"(<measure number="1"><attributes><divisions>1</divisions><key><fifths>-3</fifths>)"
        R"(</key><time><beats>4</beats><beat-type>4</beat-type></time><transpose>)"
        R"(<diatonic>-5</diatonic><chromatic>-9</chromatic></transpose></attributes>)"
        R"(<note><pitch><step>E</step><alter>-1</alter><octave>5</octave></pitch>)"
        R"(<duration>4</duration><type>whole</type></note></measure></part></score-partwise>)");
    CHECK(result.song.measureHeader(0).keySignature ==
          core::KeySignature(-6, core::KeyMode::Major));
    CHECK(result.song.track(0).instrument().writtenOffset == 9);
    CHECK(noteOf(result.song, 0, 0).pitch == core::Pitch(core::Step::G, -1, 4));
}

namespace {

// What pugixml holds, counted by allocation functions of the test's own while
// a CountedTrees lives: its trees, and its copies of the text it parses.
std::atomic<std::size_t> heldBytes{0};
std::atomic<std::size_t> peakBytes{0};

constexpr std::size_t kSizeRoom = alignof(std::max_align_t);

void* countedAllocate(std::size_t size) {
    void* block = std::malloc(size + kSizeRoom);
    if (block == nullptr) {
        return nullptr;
    }
    std::memcpy(block, &size, sizeof size);
    const std::size_t now = heldBytes.fetch_add(size) + size;
    std::size_t peak = peakBytes.load();
    while (now > peak && !peakBytes.compare_exchange_weak(peak, now)) {
    }
    return static_cast<char*>(block) + kSizeRoom;
}

void countedDeallocate(void* memory) {
    if (memory == nullptr) {
        return;
    }
    void* block = static_cast<char*>(memory) - kSizeRoom;
    std::size_t size = 0;
    std::memcpy(&size, block, sizeof size);
    heldBytes.fetch_sub(size);
    std::free(block);
}

struct CountedTrees {
    pugi::allocation_function allocate = pugi::get_memory_allocation_function();
    pugi::deallocation_function deallocate = pugi::get_memory_deallocation_function();

    CountedTrees() {
        heldBytes = 0;
        peakBytes = 0;
        pugi::set_memory_management_functions(countedAllocate, countedDeallocate);
    }
    ~CountedTrees() { pugi::set_memory_management_functions(allocate, deallocate); }
    CountedTrees(const CountedTrees&) = delete;
    CountedTrees& operator=(const CountedTrees&) = delete;

    [[nodiscard]] static std::size_t peak() { return peakBytes.load(); }
};

// A score of `parts` parts of `measures` measures of quarter notes with
// lyrics, each part a sizeable tree. A comment and the lyrics hold the text
// of part tags, which must not be taken for the parts themselves.
std::string manyParts(std::size_t parts, int measures) {
    std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>)"
                      "\n<!-- parts: <part id=\"none\"> -->\n"
                      R"(<score-partwise version="4.0"><work><work-title>Parts</work-title>)"
                      "</work><part-list>";
    for (std::size_t p = 0; p < parts; ++p) {
        xml +=
            std::format(R"(<score-part id="P{0}"><part-name>Part {0}</part-name></score-part>)", p);
    }
    xml += "</part-list>\n";
    for (std::size_t p = 0; p < parts; ++p) {
        xml += std::format(R"(<part id="P{}">)", p);
        for (int m = 0; m < measures; ++m) {
            xml += std::format(R"(<measure number="{}">)", m + 1);
            if (m == 0) {
                xml += "<attributes><divisions>1</divisions><time><beats>4</beats>"
                       "<beat-type>4</beat-type></time></attributes>";
            }
            for (int b = 0; b < 4; ++b) {
                xml += std::format(R"(<note><pitch><step>{}</step><octave>{}</octave></pitch>)"
                                   "<duration>1</duration><voice>1</voice><type>quarter</type>"
                                   "<lyric><text>la &lt;/part&gt; {}</text></lyric></note>",
                                   "CDEFGAB"[(m + b + static_cast<int>(p)) % 7], 3 + p % 3, b);
            }
            xml += "</measure>";
        }
        xml += "</part>\n";
    }
    xml += "</score-partwise>\n";
    return xml;
}

std::filesystem::path writeFile(const std::string& name, std::string_view text) {
    const auto path = ghostnote::testing::temporaryPath(name);
    std::ofstream(path, std::ios::binary) << text;
    return path;
}

} // namespace

TEST_CASE("MusicXML: a file's parts are parsed one at a time, each tree freed once read",
          "[musicxml]") {
    // A file is parsed in place, part by part on the thread that reads the
    // part: the tree of a part read is gone before the next is parsed, so
    // reading on one thread never holds more than one part's tree. The song
    // and warnings are those of the text parsed whole.
    constexpr std::size_t kParts = 8;
    const std::string xml = manyParts(kParts, 60);
    const auto path = writeFile("ghostnote-io-parts-freed.musicxml", xml);
    const ghostnote::testing::RemovedAfter removed(path);
    std::size_t whole = 0;
    {
        const CountedTrees counted;
        std::string copy = xml;
        pugi::xml_document document;
        REQUIRE(document.load_buffer_inplace(copy.data(), copy.size(),
                                             pugi::parse_default | pugi::parse_embed_pcdata));
        whole = CountedTrees::peak();
    }
    const auto text = importMusicXml(xml, {.threads = 1});
    REQUIRE(text.has_value());
    CHECK(text->song.trackCount() == kParts);
    for (const unsigned threads : {1U, 2U}) {
        CAPTURE(threads, whole);
        const CountedTrees counted;
        const auto file = importMusicXmlFile(path, {.threads = threads});
        const std::size_t held = CountedTrees::peak();
        CAPTURE(held);
        REQUIRE(file.has_value());
        // The trees of the parts in flight, and of the part list.
        CHECK(held * kParts < whole * (threads + 1));
        CHECK(file->song == text->song);
        CHECK(file->warnings == text->warnings);
    }
    std::filesystem::remove(path);
}

TEST_CASE("MusicXML: a file reads as its text does, parsed part by part or whole", "[musicxml]") {
    const auto same = [](const std::filesystem::path& path, std::string_view text) {
        const auto whole = importMusicXml(text);
        const auto file = importMusicXmlFile(path);
        REQUIRE(whole.has_value() == file.has_value());
        if (whole) {
            CHECK(file->song == whole->song);
            CHECK(file->warnings == whole->warnings);
        } else {
            CHECK(file.error().message == whole.error().message);
        }
    };
    // The parts the scan finds in a text: none when it is parsed whole.
    const auto partsFound = [](std::string_view text) {
        const auto spans = ghostnote::io::detail::partSpans(text);
        return spans ? spans->parts.size() : 0;
    };
    for (const auto& entry : std::filesystem::directory_iterator(corpusDir())) {
        if (entry.path().extension() == ".mxl") {
            continue;
        }
        CAPTURE(entry.path().filename().string());
        const std::string text = readText(entry.path());
        same(entry.path(), text);
        CHECK(partsFound(text) == parse(text).song.trackCount());
    }
    const std::string good = manyParts(4, 3);
    const auto at = [&good](std::string_view what) {
        const std::size_t found = good.find(what);
        REQUIRE(found != std::string::npos);
        return found;
    };
    // A part that does not parse fails the import at the byte the whole text
    // gives; so does a part left open, and one cut short by a </part> in a
    // comment.
    std::string broken = good;
    broken.replace(broken.find("</voice>", at(R"(<part id="P2">)")), 8, "</staff>");
    std::string open = good;
    open.erase(open.rfind("</part>"), 7);
    std::string commented = good;
    commented.insert(commented.find("</note>", at(R"(<part id="P1">)")), "<!-- </part> -->");
    // Text in another encoding than UTF-8, which pugixml converts: its parts
    // are found, but it is parsed whole.
    std::string latin = good;
    latin.replace(at("UTF-8"), 5, "ISO-8859-1");
    latin.replace(latin.rfind("la &lt;"), 2, "caf\xE9");
    // Something else between the parts, and a part with nothing in it.
    std::string mixed = good;
    const std::size_t last = at(R"(<part id="P3">)");
    mixed.replace(last, mixed.rfind("</part>") + 7 - last, R"(<part id="P3"/>)");
    mixed.insert(at(R"(<part id="P1">)"), "<!-- between --><?pi <part id=\"x\">?>");
    // A file starting with a byte order mark.
    const std::string marked = "\xEF\xBB\xBF" + good;
    struct Variant {
        const char* name;
        const std::string* text;
        std::size_t parts; // the parts the scan finds
    };
    const std::array<Variant, 6> variants{{{.name = "broken", .text = &broken, .parts = 4},
                                           {.name = "open", .text = &open, .parts = 0},
                                           {.name = "commented", .text = &commented, .parts = 0},
                                           {.name = "latin", .text = &latin, .parts = 4},
                                           {.name = "mixed", .text = &mixed, .parts = 4},
                                           {.name = "marked", .text = &marked, .parts = 4}}};
    for (const Variant& variant : variants) {
        CAPTURE(variant.name);
        const auto path =
            writeFile(std::format("ghostnote-io-{}.musicxml", variant.name), *variant.text);
        const ghostnote::testing::RemovedAfter removed(path);
        same(path, *variant.text);
        CHECK(partsFound(*variant.text) == variant.parts);
        std::filesystem::remove(path);
    }
}

TEST_CASE("MusicXML: per-note dynamics attribute sets velocity on notes and grace notes",
          "[musicxml][velocity]") {
    using core::NoteVelocity;
    using core::VelocityMode;

    // 88.89 -> 80, 111.11 -> 100, 141.11 -> 127, 100 -> 90, 200 -> clamped 127,
    // 0.5 -> clamped 1; 0, negative, non-finite, and invalid text are ignored cleanly.
    const ImportResult result = parse(onePart(
        R"(<note dynamics="111.11"><grace slash="yes"/><pitch><step>D</step><octave>5</octave>)"
        R"(</pitch><voice>1</voice><type>eighth</type></note>)"
        R"(<note dynamics="88.89"><pitch><step>C</step><octave>4</octave></pitch>)"
        R"(<duration>4</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note dynamics="141.11"><chord/><pitch><step>E</step><octave>4</octave></pitch>)"
        R"(<duration>4</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note dynamics="200"><pitch><step>F</step><octave>4</octave></pitch>)"
        R"(<duration>2</duration><voice>1</voice><type>eighth</type></note>)"
        R"(<note dynamics="0.5"><pitch><step>G</step><octave>4</octave></pitch>)"
        R"(<duration>2</duration><voice>1</voice><type>eighth</type></note>)"
        R"(<note dynamics="0"><pitch><step>A</step><octave>4</octave></pitch>)"
        R"(<duration>2</duration><voice>1</voice><type>eighth</type></note>)"
        R"(<note dynamics="-5"><pitch><step>B</step><octave>4</octave></pitch>)"
        R"(<duration>2</duration><voice>1</voice><type>eighth</type></note>)"
        R"(<note dynamics="NaN"><pitch><step>C</step><octave>5</octave></pitch>)"
        R"(<duration>2</duration><voice>1</voice><type>eighth</type></note>)"
        R"(<note dynamics="1e308"><pitch><step>D</step><octave>5</octave></pitch>)"
        R"(<duration>2</duration><voice>1</voice><type>eighth</type></note>)"
        R"(</measure><measure number="2">)"
        R"(<note dynamics="bad"><pitch><step>E</step><octave>5</octave></pitch>)"
        R"(<duration>2</duration><voice>1</voice><type>eighth</type></note>)"
        R"(<note dynamics="88.89px"><pitch><step>F</step><octave>5</octave></pitch>)"
        R"(<duration>2</duration><voice>1</voice><type>eighth</type></note>)"
        R"(<note dynamics=""><pitch><step>G</step><octave>5</octave></pitch>)"
        R"(<duration>2</duration><voice>1</voice><type>eighth</type></note>)"
        // A note split into tied pieces without <type> keeps its velocity on every piece.
        R"(<note dynamics="100"><pitch><step>A</step><octave>5</octave></pitch>)"
        R"(<duration>5</duration><voice>1</voice></note>)"));

    CHECK(result.warnings.empty());
    const auto& bar1 = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(bar1.size() == 7);
    REQUIRE(bar1[0].graces.size() == 1);
    CHECK(bar1[0].graces[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 100});
    REQUIRE(bar1[0].notes.size() == 2);
    CHECK(bar1[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 80});
    CHECK(bar1[0].notes[1].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(bar1[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(bar1[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 1});
    CHECK(bar1[3].notes[0].effects.velocity == NoteVelocity{});
    CHECK(bar1[4].notes[0].effects.velocity == NoteVelocity{});
    CHECK(bar1[5].notes[0].effects.velocity == NoteVelocity{});
    CHECK(bar1[6].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});

    const auto& bar2 = voiceOf(result.song, 0, 0, 1).beats;
    REQUIRE(bar2.size() == 7);
    CHECK(bar2[0].notes[0].effects.velocity == NoteVelocity{});
    CHECK(bar2[1].notes[0].effects.velocity == NoteVelocity{});
    CHECK(bar2[2].notes[0].effects.velocity == NoteVelocity{});
    const NoteVelocity v90{.mode = VelocityMode::Value, .value = 90};
    CHECK(bar2[3].notes[0].effects.velocity == v90);
    CHECK(bar2[4].notes[0].effects.tiedFromPrevious);
    CHECK(bar2[4].notes[0].effects.velocity == v90);

    // A TAB copy's per-note dynamics merges onto the standard note when standard lacks one.
    const ImportResult tabMerged = parse(
        R"(<score-partwise version="4.0"><part-list>)"
        R"(<score-part id="P1"><part-name>Guitar</part-name></score-part>)"
        R"(</part-list><part id="P1"><measure number="1"><attributes>)"
        R"(<divisions>4</divisions><time><beats>4</beats><beat-type>4</beat-type></time>)"
        R"(<staves>2</staves><clef number="1"><sign>G</sign><line>2</line></clef>)"
        R"(<clef number="2"><sign>TAB</sign><line>5</line></clef>)"
        R"(<staff-details number="2"><staff-lines>6</staff-lines>)"
        R"(<staff-tuning line="1"><tuning-step>E</tuning-step><tuning-octave>2</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="2"><tuning-step>A</tuning-step><tuning-octave>2</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="3"><tuning-step>D</tuning-step><tuning-octave>3</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="4"><tuning-step>G</tuning-step><tuning-octave>3</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="5"><tuning-step>B</tuning-step><tuning-octave>3</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="6"><tuning-step>E</tuning-step><tuning-octave>4</tuning-octave></staff-tuning>)"
        R"(</staff-details></attributes>)"
        R"(<note><pitch><step>E</step><octave>4</octave></pitch><duration>16</duration>)"
        R"(<voice>1</voice><type>whole</type><staff>1</staff></note>)"
        R"(<backup><duration>16</duration></backup>)"
        R"(<note dynamics="111.11"><pitch><step>E</step><octave>4</octave></pitch><duration>16</duration>)"
        R"(<voice>2</voice><type>whole</type><staff>2</staff><notations><technical>)"
        R"(<string>1</string><fret>0</fret></technical></notations></note>)"
        R"(</measure></part></score-partwise>)");
    CHECK(tabMerged.warnings.empty());
    CHECK(noteOf(tabMerged.song, 0, 0).effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 100});
}

TEST_CASE("MusicXML: a gap of 11/16 is a half rest and a dotted eighth rest", "[musicxml]") {
    // The one rule that spells a length (core::splitIntoDurations) fills gaps
    // as it does everywhere else: not a half, an eighth and a sixteenth.
    const ImportResult result =
        parse(onePart(R"(<forward><duration>11</duration></forward>)" + quarterNote("C", "") +
                      R"(<note><rest/><duration>1</duration><voice>1</voice></note>)"));
    const auto& beats = voiceOf(result.song, 0, 0, 0).beats;
    REQUIRE(beats.size() >= 3);
    CHECK(beats[0].duration == core::Duration(core::NoteValue::Half));
    CHECK(beats[1].duration == core::Duration(core::NoteValue::Eighth, 1));
    CHECK(beats[0].isRest());
    CHECK(beats[1].isRest());
    CHECK_FALSE(beats[2].isRest());
}

TEST_CASE("MusicXML: a quarter tone is rounded to a semitone and said so", "[musicxml]") {
    const ImportResult result =
        parse(onePart(R"(<note><pitch><step>C</step><alter>0.5</alter><octave>4</octave></pitch>)"
                      R"(<duration>4</duration><type>quarter</type></note>)"));
    CHECK(noteOf(result.song, 0, 0).pitch.toString() == "C#4");
    CHECK(hasWarning(result, "quarter tones rounded", "measure 1"));
    const ImportResult plain =
        parse(onePart(R"(<note><pitch><step>C</step><alter>1</alter><octave>4</octave></pitch>)"
                      R"(<duration>4</duration><type>quarter</type></note>)"));
    CHECK_FALSE(hasWarning(plain, "quarter tones", "measure 1"));
}
