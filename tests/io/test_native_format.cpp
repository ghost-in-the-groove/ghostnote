// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/version.hpp>
#include <ghostnote/io/native_format.hpp>

#include "../temporary_path.hpp"
#include "rich_song.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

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
using ghostnote::testing::beat;
using ghostnote::testing::preset;
using ghostnote::testing::richSong;

namespace {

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
    CHECK(json.find(R"("lyrics":["be-","","low_\n"])") != std::string::npos);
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

TEST_CASE("The drummer style of trial builds reads as the human touch", "[io][native]") {
    core::Song song;
    song.addTrack(preset("drum-kit"));
    song.appendMeasures(1);
    song.track(0).setHumanTouch(true);
    std::string json = songToJson(song);
    const std::string_view written = R"("humanTouch":true)";
    const auto at = json.find(written);
    REQUIRE(at != std::string::npos);
    json.replace(at, written.size(), R"("playingStyle":"drummer")");
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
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
    CHECK(toString(newer->warnings[0]) ==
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

TEST_CASE("A song beyond what the reader takes is not saved over one that opens", "[io][native]") {
    const auto path = tempFile("ghostnote-test-native-too-big.ghost");
    const ghostnote::testing::RemovedAfter removed(path);
    core::Song song;
    song.appendMeasures(1);
    for (std::size_t t = 0; t < 128; ++t) {
        song.addTrack(preset("piano"));
    }
    saveNative(song, path);
    REQUIRE(loadNative(path).has_value());

    song.addTrack(preset("piano"));
    CHECK_THROWS_WITH(saveNative(song, path),
                      "the song cannot be saved: 129 tracks exceeds limit of 128");
    const auto kept = loadNative(path);
    REQUIRE(kept.has_value());
    CHECK(kept->trackCount() == 128);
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
    CHECK(error(R"([{"measure":0}])").find("one of") != std::string::npos);
    CHECK(error(R"([{"measure":0,"volume":0.5,"pan":0}])").find("one of") != std::string::npos);
    CHECK(error(R"([{"measure":0,"pan":-2}])").starts_with("tracks[0].mixChanges[0].pan:"));
    CHECK(
        error(R"([{"measure":0,"offset":"1","volume":0.5}])").starts_with("tracks[0].mixChanges:"));
    CHECK(error(R"([{"measure":0,"volume":0.5},{"measure":0,"volume":1}])")
              .find("two volume changes") != std::string::npos);
}

TEST_CASE("Send changes are written by the name of the send they set (ADR-0456)", "[io][native]") {
    core::Song song;
    song.addTrack(preset("piano"));
    song.appendMeasures(3);
    song.track(0).setSends({.reverb = 0.25});
    song.setMixChanges(0,
                       {{.measure = 0,
                         .offset = core::Fraction(1, 2),
                         .parameter = core::MixParameter::ReverbSend,
                         .value = 0.75,
                         .gradual = true},
                        {.measure = 1, .parameter = core::MixParameter::DelaySend, .value = 0.5},
                        {.measure = 2, .parameter = core::MixParameter::ReverbSend, .value = 0}});
    const std::string json = songToJson(song);
    CHECK(json.find(R"("mixChanges":[{"measure":0,"offset":"1/2","reverb-send":0.75,)"
                    R"("gradual":true},{"measure":1,"delay-send":0.5},)"
                    R"({"measure":2,"reverb-send":0}])") != std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(loaded->track(0).mixChanges() == song.track(0).mixChanges());
    CHECK(loaded->track(0).sends() == song.track(0).sends());

    const auto error = [](std::string_view changes) {
        const std::string text =
            std::string(R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[)") +
            R"({"name":"P","instrument":{"kind":"pitched"},"mixChanges":)" + std::string(changes) +
            R"(,"staves":[{"clef":"treble"}]}]})";
        const auto result = songFromJson(text);
        REQUIRE_FALSE(result.has_value());
        return result.error().message;
    };
    CHECK(error(R"([{"measure":0,"reverb-send":1.5}])")
              .starts_with("tracks[0].mixChanges[0].reverb-send:"));
    CHECK(error(R"([{"measure":0,"reverb-send":0.5,"delay-send":0.5}])").find("one of") !=
          std::string::npos);
    CHECK(error(R"([{"measure":0,"reverb-send":0.5},{"measure":0,"reverb-send":1}])")
              .find("two reverb-send changes") != std::string::npos);
}

TEST_CASE("Every mix parameter's change survives the native format at both ends of its range",
          "[io][native]") {
    for (std::size_t p = 0; p < core::kEnumCount<core::MixParameter>; ++p) {
        const auto parameter = static_cast<core::MixParameter>(p);
        const core::MixParameterFacts& row = core::mixParameterFacts(parameter);
        CAPTURE(core::nameOf(parameter));
        core::Song song;
        song.addTrack(preset("piano"));
        song.appendMeasures(2);
        song.setMixChanges(0, {{.measure = 0,
                                .offset = core::Fraction(1, 2),
                                .parameter = parameter,
                                .value = row.low},
                               {.measure = 1, .parameter = parameter, .value = row.high}});
        const auto loaded = songFromJson(songToJson(song));
        REQUIRE(loaded.has_value());
        CHECK(loaded->track(0).mixChanges() == song.track(0).mixChanges());

        // A step past either end is refused when the file is read.
        const auto refused = [&](double value) {
            const std::string change =
                row.role == core::MixRole::Sound
                    ? std::format(R"("programChanges":[{{"measure":0,"program":{}}}])", value)
                    : std::format(R"("mixChanges":[{{"measure":0,"{}":{}}}])",
                                  core::nameOf(parameter), value);
            const std::string text =
                R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[)"
                R"({"name":"P","instrument":{"kind":"pitched"},)" +
                change + R"(,"staves":[{"clef":"treble"}]}]})";
            return !songFromJson(text).has_value();
        };
        CHECK(refused(row.low - 1.0));
        CHECK(refused(row.high + 1.0));
    }
}

TEST_CASE("The microphones of a drum track are read one by one, in order", "[io][native]") {
    const auto read = [](const std::string& microphones) {
        return songFromJson(
            R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[)"
            R"({"name":"D","instrument":{"kind":"percussion","drumKit":{"microphones":)" +
            microphones + R"(}},"staves":[{"clef":"percussion"}]}]})");
    };
    const auto song = read(R"([{"controller":23,"level":0},{"controller":25,"level":127}])");
    REQUIRE(song.has_value());
    CHECK(song->track(0).instrument().kit->microphones ==
          std::vector<core::DrumMicrophone>{{.controller = 23, .level = 0},
                                            {.controller = 25, .level = 127}});
    CHECK_FALSE(read(R"([{"controller":23,"level":128}])").has_value());
    CHECK_FALSE(read(R"([{"controller":128,"level":1}])").has_value());
    CHECK_FALSE(read(R"([{"controller":23}])").has_value());
    CHECK_FALSE(read("[23]").has_value());
    // Twice the same, or out of order.
    CHECK_FALSE(read(R"([{"controller":25,"level":1},{"controller":25,"level":2}])").has_value());
    CHECK_FALSE(read(R"([{"controller":25,"level":1},{"controller":23,"level":2}])").has_value());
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

    // Pins on the times a measure is played, and inside it.
    Song played = plain;
    rec.followsPlayOrder = true;
    rec.syncPoints = {
        {.measure = 0, .recordingSeconds = 0.25},
        {.measure = 0, .recordingSeconds = 9.0, .position = 0.5, .occurrence = 1},
        {.measure = 1, .recordingSeconds = 2.5},
    };
    played.setRecording(rec);
    const std::string playedJson = songToJson(played);
    CHECK(playedJson.find(R"("followsPlayOrder":true,"syncPoints":[{"measure":0,"seconds":0.25},)"
                          R"({"measure":0,"occurrence":1,"position":0.5,"seconds":9},)"
                          R"({"measure":1,"seconds":2.5}]})") != std::string::npos);
    const auto loadedPlayed = decodeNative(encodeNative(played));
    REQUIRE(loadedPlayed.has_value());
    CHECK(*loadedPlayed == played);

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
    CHECK_FALSE(handAuthored->recording()->followsPlayOrder);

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

    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":0,"seconds":1.0,"position":2}]})")
              .starts_with("recording.syncPoints[0].position:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":0,"seconds":1.0,"occurrence":-1}]})")
              .starts_with("recording.syncPoints[0].occurrence:"));
    CHECK(error(R"({"path":"a.wav","syncPoints":[{"measure":0,"seconds":1.0,"occurrence":1}]})")
              .starts_with("recording:"));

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
