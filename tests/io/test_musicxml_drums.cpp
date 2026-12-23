// SPDX-License-Identifier: AGPL-3.0-or-later
// Where MusicXML writes and reads a drum stroke is core's row for it (ADR-0470):
// the export looks the stroke up by its id, not by the key it sounds, and the
// import of a note with no key reads the staff position back through the same row.
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/io/musicxml.hpp>

#include <catch2/catch_test_macros.hpp>
#include <pugixml.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core = ghostnote::core;

namespace {

struct Written {
    std::string step;
    int octave = 0;
    std::string head;
};

std::vector<Written> exportedStrokes(const std::vector<int>& ids) {
    core::Song song;
    song.appendMeasures(2);
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("drum-kit")));
    core::Document doc(std::move(song));
    for (std::size_t beat = 0; beat < ids.size(); ++beat) { // a beat each, in the order given
        auto entry = core::enterDrum(doc.song(), core::Caret{.beat = beat},
                                     core::Duration(core::NoteValue::Eighth), ids[beat], false);
        REQUIRE(entry.command);
        doc.execute(std::move(entry.command));
    }
    const auto exported = ghostnote::io::exportMusicXml(doc.song());
    pugi::xml_document xml;
    REQUIRE(xml.load_string(exported.data.c_str()));
    std::vector<Written> written;
    for (const pugi::xpath_node hit : xml.select_nodes("//note")) {
        const pugi::xml_node note = hit.node();
        const pugi::xml_node unpitched = note.child("unpitched");
        if (!unpitched) {
            continue;
        }
        written.push_back({unpitched.child_value("display-step"),
                           unpitched.child("display-octave").text().as_int(),
                           note.child_value("notehead")});
    }
    return written;
}

} // namespace

TEST_CASE("MusicXML export: a drum stroke is written where its row says, not where its key says",
          "[musicxml][export][percussion]") {
    // A rimshot sounds key 40 and a half-open hat key 46: by key they would be an
    // electric snare and an open hat; by stroke they keep their diamond (ADR-0470).
    const auto written = exportedStrokes({38, 91, 92, 55, 100, 101, 103, 37});
    REQUIRE(written.size() == 8);
    const auto expect = [&](std::size_t i, std::string_view step, int octave,
                            std::string_view head) {
        CAPTURE(i);
        CHECK(written[i].step == step);
        CHECK(written[i].octave == octave);
        CHECK(written[i].head == head);
    };
    expect(0, "C", 5, "");         // snare
    expect(1, "C", 5, "diamond");  // rimshot
    expect(2, "G", 5, "diamond");  // half-open hi-hat
    expect(3, "B", 5, "x");        // splash: not the default C5
    expect(4, "E", 5, "diamond");  // low cowbell tip: with its piece
    expect(5, "E", 5, "diamond");  // cowbell tip
    expect(6, "E", 5, "diamond");  // high cowbell tip
    expect(7, "C", 5, "circle-x"); // side stick
}

TEST_CASE("MusicXML import: a drum note with no key is the stroke written there",
          "[musicxml][percussion]") {
    const auto stroke = [](std::string_view step, int octave, std::string_view head) {
        const std::string xml =
            R"(<score-partwise version="4.0"><part-list><score-part id="P1">)"
            R"(<part-name>Drums</part-name></score-part></part-list><part id="P1">)"
            R"(<measure number="1"><attributes><divisions>1</divisions><time><beats>4</beats>)"
            R"(<beat-type>4</beat-type></time><clef><sign>percussion</sign></clef></attributes>)"
            R"(<note><unpitched><display-step>)" +
            std::string(step) + R"(</display-step><display-octave>)" + std::to_string(octave) +
            R"(</display-octave></unpitched><duration>4</duration><type>whole</type>)" +
            (head.empty() ? std::string() : "<notehead>" + std::string(head) + "</notehead>") +
            R"(</note></measure></part></score-partwise>)";
        const auto result = ghostnote::io::importMusicXml(xml);
        REQUIRE(result);
        const auto& beats = result->song.track(0).staff(0).measure(0).voices[0].beats;
        REQUIRE(beats.size() == 1);
        REQUIRE(beats[0].notes.size() == 1);
        return core::drumId(beats[0].notes[0]);
    };
    CHECK(stroke("C", 5, "") == 38);         // the snare's line
    CHECK(stroke("F", 4, "") == 35);         // the first space below
    CHECK(stroke("G", 5, "x") == 42);        // a hat
    CHECK(stroke("C", 5, "circle-x") == 37); // a side stick
    CHECK(stroke("F", 5, "x") == 51);        // a ride
    // A head the row does not have there still finds the place.
    CHECK(stroke("C", 5, "diamond") == 37);
}

TEST_CASE("MusicXML: a drum stroke written as its General MIDI key reads back as that stroke",
          "[musicxml][export][percussion]") {
    core::Song song;
    song.appendMeasures(1);
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("drum-kit")));
    core::Document doc(std::move(song));
    const std::vector<int> ids{82, 30, 36, 91, 92, 100};
    for (std::size_t beat = 0; beat < ids.size(); ++beat) { // a beat each, in the order given
        auto entry = core::enterDrum(doc.song(), core::Caret{.beat = beat},
                                     core::Duration(core::NoteValue::Eighth), ids[beat], false);
        REQUIRE(entry.command);
        doc.execute(std::move(entry.command));
    }
    const auto exported = ghostnote::io::exportMusicXml(doc.song());
    const auto back = ghostnote::io::importMusicXml(exported.data);
    REQUIRE(back);
    std::vector<int> read;
    for (const core::Beat& beat : back->song.track(0).staff(0).measure(0).voices[0].beats) {
        for (const core::Note& note : beat.notes) {
            read.push_back(core::drumId(note));
        }
    }
    // The strokes that are General MIDI keys keep their own, and so does a half-open hat, by its
    // mark; the others come back as the key they sound (a rimshot as an electric snare, a
    // cowbell tip as the cowbell).
    CHECK(read == std::vector<int>{82, 30, 36, 40, 92, 56});
    // The shaker is one note, whichever file it came from.
    const core::Note shaker = core::drumNote(82);
    const core::Note& first = back->song.track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
    CHECK(first.pitch.midiNumber() == shaker.pitch.midiNumber());
    CHECK(first.drumArticulation == shaker.drumArticulation);
}

TEST_CASE("MusicXML import: the marks on a hi-hat note say how it is struck",
          "[musicxml][percussion]") {
    const auto stroke = [](std::string_view mark) {
        const std::string xml =
            R"(<score-partwise version="4.0"><part-list><score-part id="P1">)"
            R"(<part-name>Drums</part-name></score-part></part-list><part id="P1">)"
            R"(<measure number="1"><attributes><divisions>1</divisions><time><beats>4</beats>)"
            R"(<beat-type>4</beat-type></time><clef><sign>percussion</sign></clef></attributes>)"
            R"(<note><unpitched><display-step>G</display-step>)"
            R"(<display-octave>5</display-octave></unpitched><duration>4</duration>)"
            R"(<type>whole</type><notehead>x</notehead><notations><technical>)" +
            std::string(mark) +
            R"(</technical></notations></note></measure></part>)"
            R"(</score-partwise>)";
        const auto result = ghostnote::io::importMusicXml(xml);
        REQUIRE(result);
        const auto& beats = result->song.track(0).staff(0).measure(0).voices[0].beats;
        REQUIRE(beats.size() == 1);
        REQUIRE(beats[0].notes.size() == 1);
        CHECK(beats[0].effects.wah == core::Wah::None);
        return core::drumId(beats[0].notes[0]);
    };
    CHECK(stroke("<open/>") == 46);
    CHECK(stroke("<half-open/>") == 92);
    CHECK(stroke("<half-muted/>") == 92);
    CHECK(stroke("<stopped/>") == 42);
}
