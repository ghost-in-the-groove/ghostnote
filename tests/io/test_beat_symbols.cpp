// SPDX-License-Identifier: AGPL-3.0-or-later
// The marks of a beat (ADR-0478) in files: how a strum goes, fades, accents
// written with the dynamics, golpes, scrapes, pizzicato, buzz rolls and the
// hands of drum strokes, kept by song.json and by MusicXML where it has them.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ghostnote::core;
using ghostnote::io::exportMusicXml;
using ghostnote::io::importMusicXml;
using ghostnote::io::songFromJson;
using ghostnote::io::songToJson;

namespace {

Song songOf(std::string_view preset) {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    song.appendMeasures(1);
    return song;
}

std::vector<Beat>& beatsOf(Song& song) {
    return song.track(0).staff(0).measure(0).voices[0].beats;
}

// Four chords of a guitar with every mark a guitar has.
Song guitarSong() {
    Song song = songOf("electric-guitar");
    const Staff& staff = song.track(0).staff(0);
    const Beat chord{.duration = Duration(NoteValue::Quarter),
                     .notes = {staff.frettedNote(5, 2), staff.frettedNote(4, 2)}};
    std::vector<Beat>& beats = beatsOf(song);
    beats.assign(4, chord);
    beats[0].effects.strum = Strum::Down;
    beats[0].effects.strumStyle = StrumStyle::Arpeggio;
    beats[0].effects.strumTiming = {.ticks = 120, .before = 50};
    beats[0].effects.stress = Stress::Sforzando;
    beats[1].effects.strum = Strum::Up;
    beats[1].effects.golpe = true;
    beats[1].effects.stress = Stress::Fortepiano;
    beats[1].effects.barVibrato = Vibrato::Wide;
    beats[2].effects.strum = Strum::Down;
    beats[2].effects.strumStyle = StrumStyle::Rasgueado;
    beats[2].effects.fade = Fade::Swell;
    beats[3].effects.bassTechnique = BassTechnique::LeftTap;
    beats[3].effects.pickScrape = PickScrape::Up;
    beats[3].effects.stress = Stress::Sforzato;
    return song;
}

Song drumSong() {
    Song song = songOf("drum-kit");
    const Beat stroke{.duration = Duration(NoteValue::Half),
                      .notes = {Note{.pitch = Pitch::fromMidi(38)}}};
    beatsOf(song) = {stroke, stroke};
    beatsOf(song)[0].notes[0].effects.sticking = Sticking::Right;
    beatsOf(song)[1].notes[0].effects.sticking = Sticking::Left;
    beatsOf(song)[1].effects.buzzRoll = true;
    return song;
}

Song violinSong() {
    Song song = songOf("violin");
    const Beat note{.duration = Duration(NoteValue::Half),
                    .notes = {Note{.pitch = Pitch::fromMidi(69)}}};
    beatsOf(song) = {note, note};
    beatsOf(song)[0].effects.pizzicato = Pizzicato::Pizzicato;
    beatsOf(song)[1].effects.pizzicato = Pizzicato::Arco;
    return song;
}

void checkNative(const Song& song) {
    const auto loaded = songFromJson(songToJson(song));
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
}

// Through MusicXML and back, with what it warned of.
Song throughMusicXml(const Song& song, const std::vector<std::string>& warnings) {
    const auto exported = exportMusicXml(song);
    CHECK(ghostnote::core::toStrings(exported.warnings) == warnings);
    auto back = importMusicXml(exported.data);
    REQUIRE(back.has_value());
    CHECK(back->warnings.empty());
    return std::move(back->song);
}

} // namespace

TEST_CASE("Beat symbols: song.json keeps every one", "[io][native]") {
    checkNative(guitarSong());
    checkNative(drumSong());
    checkNative(violinSong());
    // What is as usual is not written.
    const std::string plain = songToJson(songOf("electric-guitar"));
    for (const std::string_view key : {"strumStyle", "strumTiming", "fade", "stress", "golpe",
                                       "pickScrape", "barVibrato", "buzzRoll", "sticking"}) {
        CHECK(plain.find(key) == std::string::npos);
    }
}

TEST_CASE("Beat symbols: song.json refuses a strum that takes too long", "[io][native]") {
    std::string json = songToJson(guitarSong());
    const std::size_t at = json.find(R"("ticks":120)");
    REQUIRE(at != std::string::npos);
    json.replace(at, 11, R"("ticks":481)");
    const auto loaded = songFromJson(json);
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().message.find("strumTiming") != std::string::npos);
}

TEST_CASE("Beat symbols: MusicXML keeps those it has a mark for", "[musicxml][export]") {
    CHECK(throughMusicXml(drumSong(), {}) == drumSong());
    CHECK(throughMusicXml(violinSong(), {}) == violinSong());
    // On any instrument, not only the one they are usual for.
    Song guitar = songOf("electric-guitar");
    Note note{.pitch = Pitch::fromMidi(64)};
    note.position = FretPosition{.string = 1, .fret = 0};
    note.effects.sticking = Sticking::Left;
    beatsOf(guitar) = {Beat{.duration = Duration(NoteValue::Whole), .notes = {note}}};
    beatsOf(guitar)[0].effects.pizzicato = Pizzicato::Pizzicato;
    CHECK(throughMusicXml(guitar, {}) == guitar);

    // How long a strum takes, fades, scrapes and the bar have none.
    Song kept = guitarSong();
    beatsOf(kept)[0].effects.strumTiming = {};
    beatsOf(kept)[1].effects.barVibrato = Vibrato::None;
    beatsOf(kept)[2].effects.fade = Fade::None;
    beatsOf(kept)[3].effects.pickScrape = PickScrape::None;
    const std::string name = kept.track(0).name();
    CHECK(throughMusicXml(guitarSong(), {name + ": how long strums take dropped (measure 1)",
                                         name + ": whammy bar dropped (measure 1)",
                                         name + ": fades within a note dropped (measure 1)",
                                         name + ": pick scrapes dropped (measure 1)"}) == kept);
}

TEST_CASE("Beat symbols: MusicXML's other accents are read as the nearest", "[musicxml]") {
    const auto noteWith = [](std::string_view accent) {
        return std::string("<note><pitch><step>C</step><octave>5</octave></pitch>"
                           "<duration>1</duration><type>quarter</type><notations><dynamics><") +
               std::string(accent) + "/></dynamics></notations></note>";
    };
    const std::string score =
        "<score-partwise version=\"4.0\"><part-list><score-part id=\"P1\"><part-name>Violin"
        "</part-name></score-part></part-list><part id=\"P1\"><measure number=\"1\"><attributes>"
        "<divisions>1</divisions><time><beats>4</beats><beat-type>4</beat-type></time>"
        "</attributes>" +
        noteWith("rfz") + noteWith("sffz") + noteWith("sfp") + noteWith("p") +
        "</measure></part></score-partwise>";
    auto read = importMusicXml(score);
    REQUIRE(read.has_value());
    CHECK(read->warnings.empty());
    const std::vector<Beat>& beats = beatsOf(read->song);
    REQUIRE(beats.size() == 4);
    CHECK(beats[0].effects.stress == Stress::Sforzando);
    CHECK(beats[1].effects.stress == Stress::Sforzato);
    CHECK(beats[2].effects.stress == Stress::Fortepiano);
    CHECK(beats[2].notes.at(0).effects.dynamic == Dynamic::MF); // an accent sets no level
    CHECK(beats[3].effects.stress == Stress::None);
    CHECK(beats[3].notes.at(0).effects.dynamic == Dynamic::P);
}
