// SPDX-License-Identifier: AGPL-3.0-or-later
// Benchmarks for ghostnote_io: the native format, MusicXML, MIDI and Guitar Pro.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/preset_library.hpp>

#include "../temporary_path.hpp"
#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

// The large song as a notation program would export it: 20 guitar parts x 500
// measures, eight eighth-note chords of two notes, string and fret on each note.
std::string largeMusicXml() {
    std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?><score-partwise version="4.0">)"
                      "<part-list>";
    for (int p = 0; p < 20; ++p) {
        xml += std::format(R"(<score-part id="P{0}"><part-name>Electric Guitar</part-name>)"
                           R"(<midi-instrument id="P{0}-I1"><midi-program>28</midi-program>)"
                           "</midi-instrument></score-part>",
                           p);
    }
    xml += "</part-list>";
    const auto note = [](int midi, int string, int fret, bool chord) {
        const auto pitch = ghostnote::core::Pitch::fromMidi(midi);
        return std::format(
            "<note>{}<pitch><step>{}</step>{}<octave>{}</octave></pitch><duration>1</duration>"
            "<voice>1</voice><type>eighth</type><notations><technical><string>{}</string>"
            "<fret>{}</fret></technical></notations></note>",
            chord ? "<chord/>" : "", "CDEFGAB"[static_cast<int>(pitch.step())],
            pitch.alter() != 0 ? std::format("<alter>{}</alter>", pitch.alter()) : "",
            pitch.octave(), string, fret);
    };
    for (int p = 0; p < 20; ++p) {
        xml += std::format(R"(<part id="P{}">)", p);
        for (int m = 0; m < 500; ++m) {
            xml += std::format(R"(<measure number="{}">)", m + 1);
            if (m == 0) {
                xml += "<attributes><divisions>2</divisions><key><fifths>0</fifths></key>"
                       "<time><beats>4</beats><beat-type>4</beat-type></time>"
                       "<clef><sign>G</sign><line>2</line><clef-octave-change>-1"
                       "</clef-octave-change></clef><staff-details>";
                constexpr const char* kTuning[] = {"E2", "A2", "D3", "G3", "B3", "E4"};
                for (int line = 0; line < 6; ++line) {
                    xml += std::format(R"(<staff-tuning line="{}"><tuning-step>{}</tuning-step>)"
                                       "<tuning-octave>{}</tuning-octave></staff-tuning>",
                                       line + 1, kTuning[line][0], kTuning[line][1]);
                }
                xml += "</staff-details></attributes>";
            }
            for (int b = 0; b < 8; ++b) {
                xml += note(40 + b % 5, 6, b % 5, false);
                xml += note(45 + b % 5, 5, b % 5, true);
            }
            xml += "</measure>";
        }
        xml += "</part>";
    }
    return xml + "</score-partwise>";
}

} // namespace

TEST_CASE("native format benchmarks", "[benchmark][io]") {
    const ghostnote::core::Song song = ghostnote::bench::largeSong();
    const std::string json = ghostnote::io::songToJson(song);
    const std::vector<std::uint8_t> file = ghostnote::io::encodeNative(song);
    std::printf("large song: song.json %zu bytes, .ghost file %zu bytes\n", json.size(),
                file.size());

    BENCHMARK("write song.json of the large song") {
        return ghostnote::io::songToJson(song).size();
    };
    BENCHMARK("read song.json of the large song") {
        return ghostnote::io::songFromJson(json)->measureCount();
    };
    BENCHMARK("encode the large song as a .ghost file (JSON + deflate)") {
        return ghostnote::io::encodeNative(song).size();
    };
    BENCHMARK("decode the large song from a .ghost file") {
        return ghostnote::io::decodeNative(file)->measureCount();
    };

    // Layout adjustments (ADR-0152): a break before every measure of every scope.
    const ghostnote::core::Song broken = ghostnote::bench::withBreaksEverywhere(song);
    const std::vector<std::uint8_t> brokenFile = ghostnote::io::encodeNative(broken);
    std::printf("with a break before every measure of every scope: song.json %zu bytes, "
                ".ghost file %zu bytes\n",
                ghostnote::io::songToJson(broken).size(), brokenFile.size());
    BENCHMARK("encode the large song, a break before every measure of every scope") {
        return ghostnote::io::encodeNative(broken).size();
    };
    BENCHMARK("decode the same") {
        return ghostnote::io::decodeNative(brokenFile)->measureCount();
    };

    // Room before every beat (ADR-0152).
    const ghostnote::core::Song roomy = ghostnote::bench::withRoomEverywhere(song);
    const std::vector<std::uint8_t> roomyFile = ghostnote::io::encodeNative(roomy);
    std::printf("with room before every beat: song.json %zu bytes, .ghost file %zu bytes\n",
                ghostnote::io::songToJson(roomy).size(), roomyFile.size());
    BENCHMARK("encode the large song, room before every beat") {
        return ghostnote::io::encodeNative(roomy).size();
    };
    BENCHMARK("decode the same ") {
        return ghostnote::io::decodeNative(roomyFile)->measureCount();
    };
}

TEST_CASE("MusicXML import benchmarks", "[benchmark][io]") {
    const std::string xml = largeMusicXml();
    const auto imported = ghostnote::io::importMusicXml(xml);
    REQUIRE(imported.has_value());
    REQUIRE(imported->warnings.empty());
    REQUIRE(imported->song == ghostnote::bench::largeSong());
    std::printf("large song as MusicXML: %zu bytes\n", xml.size());

    BENCHMARK("import the large song from MusicXML") {
        return ghostnote::io::importMusicXml(xml)->song.measureCount();
    };

    // A file is parsed part by part, each part's tree freed once read (ADR-0239).
    const std::filesystem::path file =
        ghostnote::testing::temporaryPath("ghostnote-bench-large.musicxml");
    const ghostnote::testing::RemovedAfter removed(file);
    std::ofstream(file, std::ios::binary) << xml;
    REQUIRE(ghostnote::io::importMusicXmlFile(file)->song == imported->song);
    BENCHMARK("import the large song from a MusicXML file") {
        return ghostnote::io::importMusicXmlFile(file)->song.measureCount();
    };
    std::filesystem::remove(file);
}

TEST_CASE("MusicXML export benchmarks", "[benchmark][io]") {
    const ghostnote::core::Song song = ghostnote::bench::largeSong();
    const ghostnote::io::ExportResult exported = ghostnote::io::exportMusicXml(song);
    REQUIRE(exported.warnings.empty());
    const auto back = ghostnote::io::importMusicXml(exported.data);
    REQUIRE(back.has_value());
    REQUIRE(back->warnings.empty());
    REQUIRE(back->song == song);
    const ghostnote::io::ExportResult compressed =
        ghostnote::io::exportMusicXml(song, {.compressed = true});
    std::printf("large song exported: MusicXML %zu bytes, .mxl %zu bytes\n", exported.data.size(),
                compressed.data.size());

    BENCHMARK("export the large song as MusicXML") {
        return ghostnote::io::exportMusicXml(song).data.size();
    };
    BENCHMARK("export the large song as MusicXML on one thread") {
        return ghostnote::io::exportMusicXml(song, {.threads = 1}).data.size();
    };
    BENCHMARK("export the large song as .mxl (MusicXML + deflate)") {
        return ghostnote::io::exportMusicXml(song, {.compressed = true}).data.size();
    };
}

namespace {

// The large song's notes on two guitars, whose strings fit in MIDI's channels:
// 2 guitars x 5000 measures, 160 000 notes. In each measure the first beat
// bends a whole tone, the fourth shakes with wide vibrato and the seventh
// slides off the strings, all written as pitch bend a channel a string.
ghostnote::core::Song twoGuitars() {
    ghostnote::core::Song song = ghostnote::bench::largeSong(2, 5000);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            auto& beats = song.track(t).staff(0).measure(m).voices[0].beats;
            for (auto& note : beats[0].notes) {
                note.effects.bend = ghostnote::core::BendCurve::bend(200);
            }
            for (auto& note : beats[3].notes) {
                note.effects.vibrato = ghostnote::core::Vibrato::Wide;
            }
            for (auto& note : beats[6].notes) {
                note.effects.slideOut = ghostnote::core::SlideOut::Downwards;
            }
        }
    }
    return song;
}

// twoGuitars() with a technique on three beats of every measure: the second
// beat palm muted, the fifth a harmonic, the sixth dead (ADR-0445). Each change
// of technique is a keyswitch or a program change in the file.
ghostnote::core::Song twoGuitarsWithTechniques() {
    ghostnote::core::Song song = twoGuitars();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            auto& beats = song.track(t).staff(0).measure(m).voices[0].beats;
            for (auto& note : beats[1].notes) {
                note.effects.palmMute = true;
            }
            for (auto& note : beats[4].notes) {
                note.effects.harmonic = {.kind = ghostnote::core::HarmonicKind::Natural,
                                         .fretTenths = 120};
            }
            for (auto& note : beats[5].notes) {
                note.effects.deadNote = true;
            }
        }
    }
    return song;
}

// (track, start, length, key, velocity) of every note, sorted: what a song plays.
std::vector<std::tuple<std::size_t, ghostnote::core::Fraction, ghostnote::core::Fraction, int, int>>
playedNotes(const ghostnote::core::Song& song) {
    std::vector<
        std::tuple<std::size_t, ghostnote::core::Fraction, ghostnote::core::Fraction, int, int>>
        notes;
    for (const auto& note : ghostnote::core::soundingNotes(song)) {
        notes.emplace_back(note.track, note.start, note.length, note.key, note.velocity);
    }
    std::ranges::sort(notes);
    return notes;
}

} // namespace

TEST_CASE("MIDI benchmarks, a channel a string", "[benchmark][io]") {
    const ghostnote::core::Song song = twoGuitars();
    const ghostnote::io::MidiOptions strings{.stringChannels = true};
    const ghostnote::io::ExportResult plain = ghostnote::io::exportMidi(song);
    const ghostnote::io::ExportResult strung = ghostnote::io::exportMidi(song, strings);
    const std::vector<std::uint8_t> plainBytes(plain.data.begin(), plain.data.end());
    const std::vector<std::uint8_t> bytes(strung.data.begin(), strung.data.end());
    const auto back = ghostnote::io::importMidi(bytes);
    REQUIRE(back.has_value());
    REQUIRE(back->song.trackCount() == 2);
    std::printf("two guitars as MIDI: %zu bytes; a channel a string: %zu bytes\n",
                plain.data.size(), strung.data.size());

    BENCHMARK("export two guitars as MIDI") {
        return ghostnote::io::exportMidi(song).data.size();
    };
    BENCHMARK("export two guitars as MIDI, a channel a string") {
        return ghostnote::io::exportMidi(song, strings).data.size();
    };
    BENCHMARK("export two guitars as MIDI, a channel a string, on one thread") {
        return ghostnote::io::exportMidi(song, {.threads = 1, .stringChannels = true}).data.size();
    };
    // As it sounds (ADR-0443): the sequence keeps the pitch events of every
    // voice, which become each string's bends, beside the same song as written.
    const ghostnote::audio::Sequence pitched(song, {.keepPitch = true});
    const std::vector<ghostnote::core::PerformedNote> notes = pitched.performance();
    const std::vector<ghostnote::core::PerformedPitch> pitch = pitched.performedPitch();
    const ghostnote::io::ExportResult sounds =
        ghostnote::io::exportMidiAsPlayed(song, notes, pitch, strings);
    std::printf("two guitars as it sounds, a channel a string: %zu pitch events, %zu bytes\n",
                pitch.size(), sounds.data.size());
    BENCHMARK("make two guitars' pitch events (sequence them keeping them, copy them)") {
        return ghostnote::audio::Sequence(song, {.keepPitch = true}).performedPitch().size();
    };
    BENCHMARK("export two guitars as MIDI as it sounds, a channel a string, performance made") {
        return ghostnote::io::exportMidiAsPlayed(song, notes, pitch, strings).data.size();
    };
    BENCHMARK("export two guitars as MIDI as it sounds, a channel a string, on one thread") {
        return ghostnote::io::exportMidiAsPlayed(song, notes, pitch,
                                                 {.threads = 1, .stringChannels = true})
            .data.size();
    };
    BENCHMARK("export two guitars as MIDI as it sounds, sequence included") {
        const ghostnote::audio::Sequence sequence(song, {.keepPitch = true});
        return ghostnote::io::exportMidiAsPlayed(song, sequence.performance(),
                                                 sequence.performedPitch(), strings)
            .data.size();
    };
    // Techniques (ADR-0445), written as the keyswitches of a library each guitar
    // plays through, or as General MIDI's programs without one, beside the same
    // song with none of them.
    const ghostnote::core::Song marked = twoGuitarsWithTechniques();
    const ghostnote::audio::Sequence markedSequence(marked, {.keepPitch = true});
    const std::vector<ghostnote::core::PerformedNote> markedNotes = markedSequence.performance();
    const std::vector<ghostnote::core::PerformedPitch> markedPitch =
        markedSequence.performedPitch();
    ghostnote::core::TrackTechniques library;
    library.of(ghostnote::core::Technique::Plain) = {.keyswitch = 24};
    library.of(ghostnote::core::Technique::PalmMute) = {.keyswitch = 25};
    library.of(ghostnote::core::Technique::Dead) = {.keyswitch = 26};
    library.of(ghostnote::core::Technique::Harmonic) = {.keyswitch = 27};
    const ghostnote::io::MidiOptions keyed{.techniques = {library, library}};
    const ghostnote::io::MidiOptions keyedStrings{.stringChannels = true,
                                                  .techniques = {library, library}};
    std::printf(
        "two guitars with techniques as it sounds: %zu bytes with no library, %zu with "
        "keyswitches; a channel a string: %zu bytes with no library, %zu with keyswitches\n",
        ghostnote::io::exportMidiAsPlayed(marked, markedNotes).data.size(),
        ghostnote::io::exportMidiAsPlayed(marked, markedNotes, keyed).data.size(),
        ghostnote::io::exportMidiAsPlayed(marked, markedNotes, markedPitch, strings).data.size(),
        ghostnote::io::exportMidiAsPlayed(marked, markedNotes, markedPitch, keyedStrings)
            .data.size());
    BENCHMARK("export two guitars with techniques as MIDI as it sounds, programs") {
        return ghostnote::io::exportMidiAsPlayed(marked, markedNotes).data.size();
    };
    BENCHMARK("export two guitars with techniques as MIDI as it sounds, keyswitches") {
        return ghostnote::io::exportMidiAsPlayed(marked, markedNotes, keyed).data.size();
    };
    BENCHMARK("export two guitars with techniques as MIDI as it sounds, a channel a string, "
              "programs") {
        return ghostnote::io::exportMidiAsPlayed(marked, markedNotes, markedPitch, strings)
            .data.size();
    };
    BENCHMARK("export two guitars with techniques as MIDI as it sounds, a channel a string, "
              "keyswitches") {
        return ghostnote::io::exportMidiAsPlayed(marked, markedNotes, markedPitch, keyedStrings)
            .data.size();
    };
    BENCHMARK("import two guitars from MIDI") {
        return ghostnote::io::importMidi(plainBytes)->song.measureCount();
    };
    BENCHMARK("import two guitars from MIDI, a channel a string") {
        return ghostnote::io::importMidi(bytes)->song.measureCount();
    };
}

TEST_CASE("MIDI benchmarks", "[benchmark][io]") {
    const ghostnote::core::Song song = ghostnote::bench::largeSong();
    const ghostnote::io::ExportResult exported = ghostnote::io::exportMidi(song);
    const std::vector<std::uint8_t> bytes(exported.data.begin(), exported.data.end());
    const auto back = ghostnote::io::importMidi(bytes);
    REQUIRE(back.has_value());
    REQUIRE(back->warnings.empty());
    REQUIRE(playedNotes(back->song) == playedNotes(song)); // fret positions are not in MIDI
    std::printf("large song as MIDI: %zu bytes\n", exported.data.size());

    BENCHMARK("export the large song as MIDI") {
        return ghostnote::io::exportMidi(song).data.size();
    };
    BENCHMARK("export the large song as MIDI on one thread") {
        return ghostnote::io::exportMidi(song, {.threads = 1}).data.size();
    };
    // Twenty guitars are more than MIDI's channels hold a string each: each
    // keeps one channel (ADR-0258).
    BENCHMARK("export the large song as MIDI, a channel a string") {
        return ghostnote::io::exportMidi(song, {.stringChannels = true}).data.size();
    };
    // As it sounds (ADR-0440): the notes playback plays, beside the same file as
    // written. The sequence is made by playback and the render too; the
    // export's own part is the time between the first and the second two.
    const std::vector<ghostnote::core::PerformedNote> performance =
        ghostnote::audio::Sequence(song).performance();
    BENCHMARK("make the large song's performance (sequence it, copy its notes)") {
        return ghostnote::audio::Sequence(song).performance().size();
    };
    BENCHMARK("export the large song as MIDI as it sounds, its performance made") {
        return ghostnote::io::exportMidiAsPlayed(song, performance).data.size();
    };
    BENCHMARK("export the large song as MIDI as it sounds, its performance made, on one thread") {
        return ghostnote::io::exportMidiAsPlayed(song, performance, {.threads = 1}).data.size();
    };
    BENCHMARK("export the large song as MIDI as it sounds, sequence included") {
        return ghostnote::io::exportMidiAsPlayed(song,
                                                 ghostnote::audio::Sequence(song).performance())
            .data.size();
    };
    BENCHMARK("import the large song from MIDI") {
        return ghostnote::io::importMidi(bytes)->song.measureCount();
    };
    BENCHMARK("import the large song from MIDI on one thread") {
        return ghostnote::io::importMidi(bytes, {.threads = 1})->song.measureCount();
    };
    BENCHMARK("sounding notes of the large song") {
        return ghostnote::core::soundingNotes(song).size();
    };
}

namespace {

// The large song as Guitar Pro 7-8 store it: GPIF with `trackCount` guitar
// tracks x 500 measures, eight eighth-note beats of two notes, every bar,
// voice, beat and note under its own id.
std::string largeGpif(int trackCount = 20) {
    std::string tracks;
    for (int t = 0; t < trackCount; ++t) {
        tracks += std::format(
            R"(<Track id="{}"><Name><![CDATA[Guitar {}]]></Name><InstrumentSet>)"
            "<Name>Electric Guitar</Name><Type>electricGuitar</Type></InstrumentSet>"
            "<Transpose><Chromatic>0</Chromatic><Octave>-1</Octave></Transpose><Sounds><Sound>"
            "<MIDI><Program>27</Program></MIDI></Sound></Sounds><Staves><Staff><Properties>"
            R"(<Property name="CapoFret"><Fret>0</Fret></Property><Property name="Tuning">)"
            "<Pitches>40 45 50 55 59 64</Pitches></Property></Properties></Staff></Staves>"
            "</Track>",
            t, t + 1);
    }
    std::string masterBars;
    std::string bars;
    std::string voices;
    std::string beats;
    std::string notes;
    int bar = 0;
    int beat = 0;
    int note = 0;
    for (int m = 0; m < 500; ++m) {
        masterBars += "<MasterBar><Key><AccidentalCount>0</AccidentalCount><Mode>Major</Mode>"
                      "</Key><Time>4/4</Time><Bars>";
        for (int t = 0; t < trackCount; ++t, ++bar) {
            masterBars += std::format("{}{}", t == 0 ? "" : " ", bar);
            bars += std::format(
                R"(<Bar id="{0}"><Clef>G2</Clef><Voices>{0} -1 -1 -1</Voices></Bar>)", bar);
            voices += std::format(R"(<Voice id="{}"><Beats>)", bar);
            for (int b = 0; b < 8; ++b, ++beat) {
                voices += std::format("{}{}", b == 0 ? "" : " ", beat);
                beats +=
                    std::format(R"(<Beat id="{}"><Rhythm ref="0"/><Notes>{} {}</Notes></Beat>)",
                                beat, note, note + 1);
                for (int s = 0; s < 2; ++s, ++note) {
                    notes += std::format(
                        R"(<Note id="{}"><Properties><Property name="Fret"><Fret>{}</Fret>)"
                        R"(</Property><Property name="Midi"><Number>{}</Number></Property>)"
                        R"(<Property name="String"><String>{}</String></Property></Properties>)"
                        "</Note>",
                        note, b % 5, (s == 0 ? 40 : 45) + b % 5, s);
                }
            }
            voices += "</Beats></Voice>";
        }
        masterBars += "</Bars></MasterBar>";
    }
    std::string trackIds;
    for (int t = 0; t < trackCount; ++t) {
        trackIds += std::format("{}{}", t == 0 ? "" : " ", t);
    }
    return R"(<?xml version="1.0" encoding="utf-8"?><GPIF><Score><Title><![CDATA[Large]]>)"
           "</Title></Score><MasterTrack><Tracks>" +
           trackIds + "</Tracks></MasterTrack><Tracks>" + tracks + "</Tracks><MasterBars>" +
           masterBars + "</MasterBars><Bars>" + bars + "</Bars><Voices>" + voices +
           "</Voices><Beats>" + beats + "</Beats><Notes>" + notes +
           R"(</Notes><Rhythms><Rhythm id="0"><NoteValue>Eighth</NoteValue></Rhythm></Rhythms>)"
           "</GPIF>";
}

void putLe32(std::vector<std::uint8_t>& bytes, std::size_t at, std::size_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>((value >> (8U * i)) & 0xFFU);
    }
}

// A Guitar Pro 6 container holding `score` (at most about 4 MB: one entry sector
// lists its data sectors) as score.gpif, compressed as literal bytes only: the
// slowest stream to unpack per byte, since back references copy whole runs.
std::vector<std::uint8_t> literalGpx(const std::string& score) {
    constexpr std::size_t kSector = 0x1000;
    const std::size_t count = (score.size() + kSector - 1) / kSector;
    std::vector<std::uint8_t> fs(4 + (count + 2) * kSector, 0);
    fs[0] = 'B';
    fs[1] = 'C';
    fs[2] = 'F';
    fs[3] = 'S';
    const std::size_t entry = 4 + kSector;
    putLe32(fs, entry, 2);
    const std::string_view name = "score.gpif";
    for (std::size_t i = 0; i < name.size(); ++i) {
        fs[entry + 4 + i] = static_cast<std::uint8_t>(name[i]);
    }
    putLe32(fs, entry + 0x8C, score.size());
    REQUIRE(0x94 + 4 * count < kSector); // one entry sector lists every data sector
    for (std::size_t i = 0; i < count; ++i) {
        putLe32(fs, entry + 0x94 + 4 * i, 2 + i);
    }
    for (std::size_t i = 0; i < score.size(); ++i) {
        fs[entry + kSector + i] = static_cast<std::uint8_t>(score[i]);
    }

    std::vector<std::uint8_t> packed{'B', 'C', 'F', 'Z', 0, 0, 0, 0};
    putLe32(packed, 4, fs.size());
    std::uint64_t buffer = 0;
    unsigned used = 0;
    const auto put = [&](std::uint64_t value, unsigned bits) {
        buffer = (buffer << bits) | value;
        used += bits;
        while (used >= 8) {
            used -= 8;
            packed.push_back(static_cast<std::uint8_t>((buffer >> used) & 0xFFU));
        }
    };
    for (std::size_t at = 0; at < fs.size(); at += 3) {
        const std::size_t chunk = std::min<std::size_t>(3, fs.size() - at);
        put(0, 1);
        put(chunk & 1U, 1); // the count, least significant bit first
        put((chunk >> 1U) & 1U, 1);
        for (std::size_t i = 0; i < chunk; ++i) {
            put(fs[at + i], 8);
        }
    }
    if (used > 0) {
        put(0, 8 - used);
    }
    return packed;
}

} // namespace

TEST_CASE("Guitar Pro import benchmarks", "[benchmark][io]") {
    const std::string gpif = largeGpif();
    const auto imported = ghostnote::io::importGpif(gpif);
    REQUIRE(imported.has_value());
    REQUIRE(imported->warnings.empty());
    REQUIRE(playedNotes(imported->song) == playedNotes(ghostnote::bench::largeSong()));
    const std::string small = largeGpif(2);
    const std::vector<std::uint8_t> gpx = literalGpx(small);
    const auto unpacked = ghostnote::io::importGuitarPro(gpx);
    REQUIRE(unpacked.has_value());
    REQUIRE(unpacked->song == ghostnote::io::importGpif(small)->song);
    std::printf("large song as GPIF: %zu bytes; 2 of its tracks: %zu bytes, %zu as a "
                "literal-only .gpx\n",
                gpif.size(), small.size(), gpx.size());

    BENCHMARK("import the large song from GPIF") {
        return ghostnote::io::importGpif(gpif)->song.measureCount();
    };
    BENCHMARK("import the large song from GPIF on one thread") {
        return ghostnote::io::importGpif(gpif, {.threads = 1})->song.measureCount();
    };
    BENCHMARK("import 2 tracks x 500 measures from GPIF") {
        return ghostnote::io::importGpif(small)->song.measureCount();
    };
    BENCHMARK("import the same from a .gpx container (literal bytes only)") {
        return ghostnote::io::importGuitarPro(gpx)->song.measureCount();
    };
}

namespace {

// Bytes that do not compress, as a recorded impulse response barely does.
std::vector<std::uint8_t> noiseBytes(std::size_t size, std::uint32_t seed) {
    std::vector<std::uint8_t> bytes(size);
    for (std::uint8_t& byte : bytes) {
        seed = seed * 1664525U + 1013904223U;
        byte = static_cast<std::uint8_t>(seed >> 24U);
    }
    return bytes;
}

} // namespace

TEST_CASE("asset benchmarks", "[benchmark][io]") {
    namespace core = ghostnote::core;
    const std::vector<std::uint8_t> largest = noiseBytes(core::kMaxAssetBytes, 1);
    BENCHMARK("SHA-256 of an 8 MiB asset") {
        return core::sha256(largest)[0];
    };

    // The large song with a cabinet on its first track playing two responses
    // of 500 ms, 48 kHz, stereo, 32-bit float (192 KiB each, ADR-0414).
    core::Song song = ghostnote::bench::largeSong();
    const std::size_t before = ghostnote::io::encodeNative(song).size();
    core::Rig rig{.id = 1, .name = "Cabinet"};
    rig.blocks.push_back(
        core::RigBlock{.id = 1, .effect = core::Effect::of(core::EffectKind::Cabinet)});
    for (std::uint32_t i = 0; i < 2; ++i) {
        rig.blocks[0].files.emplace_back(core::Asset::make(
            noiseBytes(std::size_t{192} << 10U, i + 2), {.kind = core::AssetKind::ImpulseResponse,
                                                         .extension = "wav",
                                                         .name = std::format("Response {}", i + 1),
                                                         .author = {},
                                                         .licence = {}}));
    }
    rig.nextBlock = 2;
    song.setRigs(0, {rig});
    const std::vector<std::uint8_t> file = ghostnote::io::encodeNative(song);
    std::printf("large song: .ghost file %zu bytes, %zu with two 192 KiB responses (%zd added)\n",
                before, file.size(),
                static_cast<std::ptrdiff_t>(file.size()) - static_cast<std::ptrdiff_t>(before));

    BENCHMARK("encode the large song with two 192 KiB responses") {
        return ghostnote::io::encodeNative(song).size();
    };
    BENCHMARK("read the large song with two 192 KiB responses") {
        return ghostnote::io::readNative(file)->song.measureCount();
    };
}

// Preset files (ADR-0457): what opening the presets' list reads, and what a
// preset heard before it is chosen works out. The player's folder is read
// when its list first opens; Ghostnote's files once in a run.
TEST_CASE("preset files benchmarks", "[benchmark][io][presets]") {
    namespace core = ghostnote::core;
    namespace io = ghostnote::io;
    std::size_t builtinBytes = 0;
    std::vector<std::string> texts;
    for (const io::BuiltinPreset& builtin : io::builtinPresets()) {
        texts.push_back(io::encodePresetFile(builtin.preset));
        builtinBytes += texts.back().size();
    }
    const std::filesystem::path folder =
        ghostnote::testing::temporaryPath("ghostnote-bench-presets");
    const ghostnote::testing::RemovedAfter removed(folder);
    // A player's folder of 100 presets, Ghostnote's own saved four times over.
    for (std::size_t i = 0; i < 100; ++i) {
        core::PresetFile preset = io::builtinPresets()[i % texts.size()].preset;
        preset.name = std::format("{} {}", preset.name, i);
        REQUIRE(io::savePresetInFolder(folder, preset).has_value());
    }
    std::printf("presets: %zu of Ghostnote's, %zu bytes as files\n", texts.size(), builtinBytes);

    BENCHMARK("read every preset file of Ghostnote's") {
        std::size_t effects = 0;
        for (const std::string& text : texts) {
            effects += io::readPresetFile(text)->preset.effects.size();
        }
        return effects;
    };
    BENCHMARK("list a player's folder of 100 presets") {
        return io::listPresetFolder(folder)->size();
    };
    const io::BuiltinPreset* glue =
        io::findBuiltinPreset(core::EffectKind::Compressor, "gentle-glue");
    REQUIRE(glue != nullptr);
    const core::Effect playing = core::Effect::of(core::EffectKind::Compressor);
    BENCHMARK("a compressor preset's values, and those that differ from the playing ones") {
        const std::span<const double> values = core::presetValues(glue->preset);
        std::size_t differ = 0;
        for (std::size_t p = 0; p < values.size(); ++p) {
            differ += values[p] != playing.values[p] ? 1U : 0U;
        }
        return differ;
    };
}
