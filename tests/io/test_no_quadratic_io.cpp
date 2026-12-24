// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/text_tab.hpp>

#include "chord_pool.hpp"
#include "warnings.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace core = ghostnote::core;
namespace detail = ghostnote::io::detail;

namespace {

template <typename Fn>
std::chrono::milliseconds elapsedMs(Fn&& fn) {
    const auto start = std::chrono::steady_clock::now();
    fn();
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                 start);
}

void appendI8(std::vector<std::uint8_t>& out, int value) {
    out.push_back(static_cast<std::uint8_t>(value));
}

void putLe32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>((value >> (8U * i)) & 0xFFU);
    }
}

void appendLe32(std::vector<std::uint8_t>& out, std::int32_t value) {
    const std::size_t start = out.size();
    out.resize(start + 4);
    putLe32(out, start, static_cast<std::uint32_t>(value));
}

void appendFixedString(std::vector<std::uint8_t>& out, std::string_view text, std::size_t width) {
    out.push_back(static_cast<std::uint8_t>(std::min(text.size(), width)));
    for (std::size_t i = 0; i < width; ++i) {
        out.push_back(i < text.size() ? static_cast<std::uint8_t>(text[i]) : 0U);
    }
}

void appendIntByteString(std::vector<std::uint8_t>& out, std::string_view text) {
    const std::size_t len = std::min<std::size_t>(text.size(), 255);
    appendLe32(out, static_cast<std::int32_t>(len + 1));
    out.push_back(static_cast<std::uint8_t>(len));
    out.insert(out.end(), text.begin(), text.begin() + static_cast<std::ptrdiff_t>(len));
}

void appendIntString(std::vector<std::uint8_t>& out, std::string_view text) {
    appendLe32(out, static_cast<std::int32_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

std::string midiChunk(std::string_view id, std::string_view body) {
    std::string out(id);
    const auto size = static_cast<std::uint32_t>(body.size());
    out.push_back(static_cast<char>((size >> 24U) & 0xFFU));
    out.push_back(static_cast<char>((size >> 16U) & 0xFFU));
    out.push_back(static_cast<char>((size >> 8U) & 0xFFU));
    out.push_back(static_cast<char>(size & 0xFFU));
    out.append(body);
    return out;
}

std::string midiHeader(int format, int tracks, int division) {
    const std::array<char, 6> body{
        0,
        static_cast<char>(format),
        static_cast<char>((tracks >> 8) & 0xFF),
        static_cast<char>(tracks & 0xFF),
        static_cast<char>((division >> 8) & 0xFF),
        static_cast<char>(division & 0xFF),
    };
    return midiChunk("MThd", {body.data(), body.size()});
}

void pushVarEvent(std::string& body, std::uint32_t delta, std::initializer_list<int> bytes) {
    std::array<char, 5> enc{};
    std::size_t len = 0;
    do {
        enc[len++] = static_cast<char>(delta & 0x7FU);
        delta >>= 7U;
    } while (delta != 0);
    while (len > 1) {
        body.push_back(static_cast<char>(static_cast<unsigned char>(enc[--len]) | 0x80U));
    }
    body.push_back(enc[0]);
    for (const int b : bytes) {
        body.push_back(static_cast<char>(static_cast<std::uint8_t>(b)));
    }
}

std::vector<std::uint8_t> bytesOf(std::string_view text) {
    return {text.begin(), text.end()};
}

} // namespace

TEST_CASE("SEC-6: ChordPool deduplicates thousands of chords in linear time",
          "[io][security][sec6]") {
    constexpr std::size_t kCount = 15'000;
    detail::ChordPool pool;
    std::vector<core::SharedOptional<core::ChordSymbol>> first;
    first.reserve(kCount);

    bool allShared = true;
    const auto duration = elapsedMs([&] {
        for (std::size_t i = 0; i < kCount; ++i) {
            core::ChordSymbol sym{.name = std::format("C{}", i),
                                  .diagram = core::ChordDiagram{
                                      .firstFret = static_cast<std::uint8_t>(1 + (i % 12)),
                                      .frets = {static_cast<std::int8_t>(i % 5), 2, 2, 1, 0, -1}}};
            first.push_back(pool.share(std::move(sym)));
        }
        for (std::size_t i = 0; i < kCount; ++i) {
            core::ChordSymbol sym{.name = std::format("C{}", i),
                                  .diagram = core::ChordDiagram{
                                      .firstFret = static_cast<std::uint8_t>(1 + (i % 12)),
                                      .frets = {static_cast<std::int8_t>(i % 5), 2, 2, 1, 0, -1}}};
            const auto shared = pool.share(std::move(sym));
            allShared = allShared && shared.hasValue() && &*shared == &*first[i];
        }
    });
    INFO("ChordPool 15k inserts + 15k lookups took " << duration.count() << " ms");
    CHECK(allShared);
    CHECK(duration < std::chrono::seconds(3));
}

TEST_CASE("SEC-6: Warnings deduplicate by key, keep lines in location, and cap entries",
          "[io][security][sec6]") {
    constexpr std::size_t kRepeated = 20'000;
    constexpr std::size_t kDistinct = 10'000;

    detail::Warnings warnings;
    const auto duration = elapsedMs([&] {
        for (std::size_t i = 0; i < kRepeated; ++i) {
            warnings.add("Lead", "tuning not understood",
                         detail::Warnings::Location::atLine(i + 4));
        }
        for (std::size_t i = 0; i < kDistinct; ++i) {
            warnings.addWith("Track", "effect {} dropped", {std::to_string(i)},
                             detail::Warnings::Location::atTrack(i));
        }
    });
    INFO("Warnings 30k adds took " << duration.count() << " ms");
    CHECK(duration < std::chrono::seconds(2));
    CHECK(warnings.entryCount() == detail::Warnings::kMaxEntries);
    CHECK(warnings.suppressedCount() == kDistinct - (detail::Warnings::kMaxEntries - 1));

    const std::vector<std::string> lines = ghostnote::core::toStrings(warnings.losses());
    REQUIRE(lines.size() == detail::Warnings::kMaxEntries + 1);
    CHECK(lines.front() == "Lead: tuning not understood (20000 times, first on line 5)");
    CHECK(lines[1] == "Track: effect 0 dropped (track 1)");
    CHECK(lines.back() ==
          std::format("{} more warnings dropped", kDistinct - (detail::Warnings::kMaxEntries - 1)));

    // Merging across parts preserves suppression counts, measure order, and location formatting.
    detail::Warnings a;
    a.add("PartA", "bends dropped", detail::Warnings::Location::atMeasure(4));
    a.addMany("PartA", "vibrato dropped", detail::Warnings::Location::none(), 0);
    a.addMany("PartA", "slides dropped", detail::Warnings::Location::none(), 3);
    detail::Warnings b;
    b.add("PartB", "trills dropped", detail::Warnings::Location::atMeasure(1));
    for (std::size_t i = 0; i < detail::Warnings::kMaxEntries + 5; ++i) {
        b.addWith("PartB", "effect {} dropped", {std::to_string(i)},
                  detail::Warnings::Location::atLine(i));
    }
    CHECK(b.suppressedCount() == 6);

    detail::Warnings merged;
    const std::array<detail::Warnings, 2> parts{a, b};
    merged.appendByMeasure(parts);
    CHECK(merged.entryCount() == detail::Warnings::kMaxEntries);
    CHECK(merged.suppressedCount() == 8);
    const std::vector<std::string> mergedLines = ghostnote::core::toStrings(merged.losses());
    CHECK(mergedLines.front() == "PartB: trills dropped (measure 2)");
    CHECK(mergedLines[1] == "PartA: bends dropped (measure 5)");
    CHECK(mergedLines.back() == "8 more warnings dropped");
}

TEST_CASE("SEC-6: Guitar Pro binary mix tables, tempos, and alternate endings scale linearly",
          "[io][guitarpro][security][sec6]") {
    constexpr std::size_t kMeasures = 10'000;
    std::vector<std::uint8_t> gp4;
    appendFixedString(gp4, "FICHIER GUITAR PRO v4.06", 30);
    for (int i = 0; i < 8; ++i) {
        appendIntByteString(gp4, "");
    }
    appendLe32(gp4, 0); // notice lines
    gp4.push_back(0);   // triplet feel
    appendLe32(gp4, 1); // lyrics track
    for (int i = 0; i < 5; ++i) {
        appendLe32(gp4, 1);
        appendIntString(gp4, "");
    }
    appendLe32(gp4, 120);                // start bpm
    gp4.push_back(0);                    // key
    gp4.resize(gp4.size() + 4, 0);       // octave
    gp4.resize(gp4.size() + 64 * 12, 0); // 64 channels
    appendLe32(gp4, static_cast<std::int32_t>(kMeasures));
    appendLe32(gp4, 1); // 1 track

    for (std::size_t m = 0; m < kMeasures; ++m) {
        // Alternate endings on every measure without repeatStart exercises endingUpTo().
        gp4.push_back(m == 0 ? 0x03U : 0x10U);
        if (m == 0) {
            gp4.push_back(4); // numerator
            gp4.push_back(4); // denominator
        } else {
            gp4.push_back(static_cast<std::uint8_t>(1 + (m % 8)));
        }
    }

    // Track 0
    gp4.push_back(0);
    appendFixedString(gp4, "Guitar", 40);
    appendLe32(gp4, 6);
    for (const int open : {64, 59, 55, 50, 45, 40, 0}) {
        appendLe32(gp4, open);
    }
    appendLe32(gp4, 1);
    appendLe32(gp4, 1);
    appendLe32(gp4, 2);
    appendLe32(gp4, 24);
    appendLe32(gp4, 0);
    gp4.resize(gp4.size() + 4, 0);

    // Every measure has a mix table setting volume, pan, and tempo, plus a
    // gradual change on every 10th measure and a status=0 extra beat hitting the same place.
    for (std::size_t m = 0; m < kMeasures; ++m) {
        appendLe32(gp4, 2); // 2 beats: one status=0 mix table at offset 0, then one whole rest
        // Beat 0: status=0 at offset 0 with mix table
        gp4.push_back(0x50U);                          // status flag + mix table
        gp4.push_back(0);                              // status=0 (empty)
        appendI8(gp4, -2);                             // whole
        appendI8(gp4, static_cast<int>(24 + (m % 4))); // instrument
        appendI8(gp4, static_cast<int>(m % 17));       // volume
        appendI8(gp4, static_cast<int>(m % 17));       // balance
        appendI8(gp4, -1);
        appendI8(gp4, -1);
        appendI8(gp4, -1);
        appendI8(gp4, -1);
        appendLe32(gp4, static_cast<std::int32_t>(100 + (m % 80))); // bpm
        gp4.push_back(m % 10 == 0 ? 1U : 0U);                       // volume transition beats
        gp4.push_back(0);                                           // balance transition
        gp4.push_back(0);                                           // tempo transition
        gp4.push_back(0);                                           // apply to tracks
        gp4.push_back(0);                                           // strings=0

        // Beat 1: whole rest at offset 0 overwriting volume/pan at the same place
        gp4.push_back(0x50U);
        gp4.push_back(2);  // rest
        appendI8(gp4, -2); // whole
        appendI8(gp4, -1); // keep instrument
        appendI8(gp4, static_cast<int>((m + 1) % 17));
        appendI8(gp4, static_cast<int>((m + 2) % 17));
        appendI8(gp4, -1);
        appendI8(gp4, -1);
        appendI8(gp4, -1);
        appendI8(gp4, -1);
        appendLe32(gp4, -1); // no tempo
        gp4.push_back(0);
        gp4.push_back(0);
        gp4.push_back(0);
        gp4.push_back(0);
    }

    std::expected<ghostnote::io::ImportResult, ghostnote::io::FormatError> imported;
    const auto duration = elapsedMs([&] { imported = ghostnote::io::importGuitarPro(gp4); });
    INFO("GP4 10k mix tables took " << duration.count() << " ms");
    REQUIRE(imported.has_value());
    CHECK(duration < std::chrono::seconds(5));
    CHECK(imported->song.measureCount() == kMeasures);
    CHECK(imported->song.track(0).mixChanges().size() > kMeasures);
    CHECK(imported->song.measureHeader(1).tempoChanges.size() == 1);
}

TEST_CASE("SEC-6: Guitar Pro 7 automations, chords, fermatas, and lyric lines scale linearly",
          "[io][guitarpro][security][sec6]") {
    constexpr std::size_t kAutomations = 8'000;
    constexpr std::size_t kChords = 4'000;
    constexpr std::size_t kFermatas = 4'000;
    constexpr std::size_t kLyricLines = 4'000;

    std::string xml;
    xml.reserve(1 << 21U);
    xml += "<GPIF><Score><Title>SEC6</Title></Score>";

    // MasterTrack with 4,000 Tempo automations all targeting bar 0
    xml += "<MasterTrack><Tracks>0</Tracks><Automations>";
    for (std::size_t i = 0; i < kAutomations / 2; ++i) {
        const double pos = static_cast<double>(i % 960) / 960.0;
        xml += std::format("<Automation><Type>Tempo</Type><Linear>false</Linear><Bar>0</Bar>"
                           "<Position>{:.6f}</Position><Value>{} 2</Value></Automation>",
                           pos, 80 + (i % 60));
    }
    xml += "</Automations></MasterTrack>";

    // Track 0 with 4,000 DiagramCollection chords, 4,000 Sounds, 8,000 Automations, 4,000 Lyric
    // lines
    xml += "<Tracks><Track id=\"0\"><Name>Lead</Name><Sounds>";
    for (std::size_t i = 0; i < kChords; ++i) {
        xml += std::format("<Sound><Path>P{}</Path><Name>N{}</Name><Role>R</Role>"
                           "<MIDI><Program>{}</Program></MIDI></Sound>",
                           i, i, i % 128);
    }
    xml += "</Sounds><ChannelStrip><Parameters>0 0 0 0 0 0 0 0 0 0 0 0.5 0.8</Parameters>"
           "<ByPassedAutomations></ByPassedAutomations><Automations>";
    for (std::size_t i = 0; i < kAutomations; ++i) {
        const double pos = static_cast<double>(i % 480) / 480.0;
        xml += std::format("<Automation><Type>DSPParam_{}</Type><Linear>false</Linear>"
                           "<Bar>0</Bar><Position>{:.6f}</Position><Value>{:.3f}</Value>"
                           "</Automation>",
                           (i % 2 == 0) ? 12 : 11, pos, static_cast<double>(i % 100) / 100.0);
    }
    xml += "</Automations></ChannelStrip><Automations>";
    for (std::size_t i = 0; i < kChords; ++i) {
        const double pos = static_cast<double>(i % 480) / 480.0;
        xml += std::format("<Automation><Type>Sound</Type><Bar>0</Bar>"
                           "<Position>{:.6f}</Position><Value>P{};N{};R</Value></Automation>",
                           pos, i, i);
    }
    xml += "</Automations><Lyrics>";
    for (std::size_t i = 0; i < kLyricLines; ++i) {
        xml += std::format("<Line><Text>la</Text><Offset>{}</Offset></Line>", i % 2);
    }
    xml += "</Lyrics><Staves><Staff><Properties><Property name=\"Tuning\">"
           "<Pitches>40 45 50 55 59 64</Pitches></Property>"
           "<Property name=\"DiagramCollection\"><Items>";
    for (std::size_t i = 0; i < kChords; ++i) {
        xml += std::format("<Item id=\"{}\" name=\"C{}\"/>", i, i);
    }
    xml += "</Items></Property></Properties></Staff></Staves></Track></Tracks>";

    // MasterBars: bar 0 has 4,000 beats in voice 0 and 4,000 Fermatas; bar 1 tests Offset=1 lyrics
    // and Pass-2 within-beat fermata placement.
    xml += "<MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars><Fermatas>";
    for (std::size_t i = 0; i < kFermatas; ++i) {
        xml += std::format("<Fermata><Type>{}</Type><Offset>{}/32</Offset></Fermata>",
                           (i % 2 == 0) ? "Short" : "Long", i);
    }
    xml += "</Fermatas></MasterBar><MasterBar><Time>4/4</Time><Bars>1</Bars><Fermatas>"
           "<Fermata><Type>Medium</Type><Offset>1/2</Offset></Fermata>"
           "</Fermatas></MasterBar></MasterBars>";
    xml += "<Bars><Bar id=\"0\"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar>"
           "<Bar id=\"1\"><Clef>G2</Clef><Voices>1 -1 -1 -1</Voices></Bar></Bars>";
    xml += "<Voices><Voice id=\"0\"><Beats>";
    for (std::size_t i = 0; i < kChords; ++i) {
        xml += std::format("{}{}", i == 0 ? "" : " ", i);
    }
    xml += "</Beats></Voice><Voice id=\"1\"><Beats>4000</Beats></Voice></Voices><Beats>";
    for (std::size_t i = 0; i < kChords; ++i) {
        xml += std::format("<Beat id=\"{}\"><Rhythm ref=\"0\"/><Chord>{}</Chord>"
                           "<Notes>0</Notes></Beat>",
                           i, i);
    }
    xml += "<Beat id=\"4000\"><Rhythm ref=\"1\"/><Notes>0</Notes></Beat>";
    xml += "</Beats><Notes><Note id=\"0\"><Properties><Property name=\"String\"><String>0</String>"
           "</Property><Property name=\"Fret\"><Fret>0</Fret></Property></Properties></Note>"
           "</Notes><Rhythms><Rhythm id=\"0\"><NoteValue>128th</NoteValue></Rhythm>"
           "<Rhythm id=\"1\"><NoteValue>Half</NoteValue></Rhythm></Rhythms></GPIF>";

    std::expected<ghostnote::io::ImportResult, ghostnote::io::FormatError> imported;
    const auto duration = elapsedMs([&] { imported = ghostnote::io::importGpif(xml); });
    INFO("GP7 8k automations + 4k chords + 4k fermatas + 4k lyric lines took " << duration.count()
                                                                               << " ms");
    REQUIRE(imported.has_value());
    CHECK(duration < std::chrono::seconds(8));

    const auto& beats = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == kChords);
    REQUIRE(beats[0].chord);
    CHECK(beats[0].chord->name == "C0");
    REQUIRE(beats[kChords - 1].chord);
    CHECK(beats[kChords - 1].chord->name == std::format("C{}", kChords - 1));
    CHECK(beats[0].effects.fermata == core::Fermata::Short);
    CHECK(beats[1].effects.fermata == core::Fermata::Long);
    REQUIRE(beats[0].lyrics);
    CHECK(beats[0].lyrics->size() == 15);
    const auto& bar1Beats = imported->song.track(0).staff(0).measure(1).voices[0].beats;
    REQUIRE(bar1Beats.size() >= 1);
    CHECK(bar1Beats[0].effects.fermata == core::Fermata::Normal);
    REQUIRE(bar1Beats[0].lyrics);
    CHECK(bar1Beats[0].lyrics->size() == core::kMaxVerses);
    CHECK(std::ranges::any_of(
        ghostnote::core::toStrings(imported->warnings),
        [](const std::string& w) { return w.contains("verses after the 16th dropped"); }));

    // Also verify beat-level dispatched <Lyrics> with > 16 <Line>s is capped cleanly.
    std::string beatLyricsXml = "<GPIF><Score><Title>SEC6-BeatLyrics</Title></Score>"
                                "<Tracks><Track id=\"0\"><Name>Vocals</Name><Staves><Staff>"
                                "<Properties><Property name=\"Tuning\"><Pitches>40 45 50 55 59 64"
                                "</Pitches></Property></Properties></Staff></Staves></Track>"
                                "</Tracks><MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars>"
                                "</MasterBar></MasterBars><Bars><Bar id=\"0\"><Clef>G2</Clef>"
                                "<Voices>0 -1 -1 -1</Voices></Bar></Bars><Voices><Voice id=\"0\">"
                                "<Beats>0</Beats></Voice></Voices><Beats><Beat id=\"0\">"
                                "<Rhythm ref=\"0\"/><Lyrics>";
    for (int v = 0; v < 24; ++v) {
        beatLyricsXml += std::format("<Line>{}</Line>", v);
    }
    beatLyricsXml += "</Lyrics><Notes>0</Notes></Beat></Beats><Notes><Note id=\"0\">"
                     "<Properties><Property name=\"String\"><String>0</String></Property>"
                     "<Property name=\"Fret\"><Fret>0</Fret></Property></Properties></Note>"
                     "</Notes><Rhythms><Rhythm id=\"0\"><NoteValue>Whole</NoteValue></Rhythm>"
                     "</Rhythms></GPIF>";
    const auto beatLyricsResult = ghostnote::io::importGpif(beatLyricsXml);
    REQUIRE(beatLyricsResult.has_value());
    REQUIRE(beatLyricsResult->song.track(0).staff(0).measure(0).voices[0].beats[0].lyrics);
    CHECK(beatLyricsResult->song.track(0).staff(0).measure(0).voices[0].beats[0].lyrics->size() ==
          core::kMaxVerses);
    CHECK(std::ranges::any_of(ghostnote::core::toStrings(beatLyricsResult->warnings),
                              [](const std::string& w) {
                                  return w.contains("verses after the 16th dropped (measure 1)");
                              }));
}

TEST_CASE("SEC-6: Text tablature cursors and warning grouping scale linearly",
          "[io][texttab][security][sec6]") {
    constexpr std::size_t kMeasures = 6'000;

    // 1) Large block with thousands of measures, rhythm letters, chords, spans, and repeats.
    std::string chordsLine = "  ";
    std::string rhythmLine = "  ";
    std::string pmLine = "  ";
    std::string noteLine = "e|";
    std::string emptyLine = "B|";
    std::string gLine = "G|";
    std::string dLine = "D|";
    std::string aLine = "A|";
    std::string lowLine = "E|";

    chordsLine.reserve(kMeasures * 8 + 4);
    rhythmLine.reserve(kMeasures * 8 + 4);
    pmLine.reserve(kMeasures * 8 + 4);
    noteLine.reserve(kMeasures * 8 + 8);
    emptyLine.reserve(kMeasures * 8 + 4);
    gLine.reserve(kMeasures * 8 + 4);
    dLine.reserve(kMeasures * 8 + 4);
    aLine.reserve(kMeasures * 8 + 4);
    lowLine.reserve(kMeasures * 8 + 4);

    for (std::size_t m = 0; m < kMeasures; ++m) {
        if (m % 2 == 0) {
            chordsLine += "Am      ";
            pmLine += "PM----  ";
        } else {
            chordsLine += "Em      ";
            pmLine += "        ";
        }
        rhythmLine += "W       ";
        noteLine += "--5----|";
        emptyLine += "-------|";
        gLine += "-------|";
        dLine += "-------|";
        aLine += "-------|";
        lowLine += "-------|";
    }
    noteLine += " x2";

    const std::string tab = chordsLine + "\n" + rhythmLine + "\n" + pmLine + "\n" + noteLine +
                            "\n" + emptyLine + "\n" + gLine + "\n" + dLine + "\n" + aLine + "\n" +
                            lowLine + "\n";

    std::expected<ghostnote::io::ImportResult, ghostnote::io::FormatError> imported;
    const auto duration = elapsedMs([&] { imported = ghostnote::io::importTextTab(tab); });
    INFO("Text tab 6k measures with annotations took " << duration.count() << " ms");
    REQUIRE(imported.has_value());
    CHECK(duration < std::chrono::seconds(5));
    REQUIRE(imported->song.measureCount() == kMeasures);

    const auto& staff = imported->song.track(0).staff(0);
    REQUIRE(staff.measure(0).voices[0].beats[0].chord);
    CHECK(staff.measure(0).voices[0].beats[0].chord->name == "Am");
    CHECK(staff.measure(0).voices[0].beats[0].notes[0].effects.palmMute);
    REQUIRE(staff.measure(1).voices[0].beats[0].chord);
    CHECK(staff.measure(1).voices[0].beats[0].chord->name == "Em");
    CHECK_FALSE(staff.measure(1).voices[0].beats[0].notes[0].effects.palmMute);

    // 2) Thousands of distinct invalid tuning lines and 2-line non-staff blocks group by key.
    std::string noisy = "e|--0--|\nB|-----|\nG|-----|\nD|-----|\nA|-----|\nE|-----|\n\n";
    for (std::size_t i = 0; i < 6'000; ++i) {
        noisy += std::format("Tuning: invalid {}\n", i);
        noisy += "|------|\n|------|\n\n";
    }
    std::expected<ghostnote::io::ImportResult, ghostnote::io::FormatError> noisyResult;
    const auto noisyDuration =
        elapsedMs([&] { noisyResult = ghostnote::io::importTextTab(noisy); });
    INFO("Text tab 6k bad tuning + 6k short-tab lines took " << noisyDuration.count() << " ms");
    REQUIRE(noisyResult.has_value());
    CHECK(noisyDuration < std::chrono::seconds(5));
    CHECK(noisyResult->warnings.size() < 10);
    CHECK(std::ranges::any_of(
        ghostnote::core::toStrings(noisyResult->warnings), [](const std::string& w) {
            return w.contains("tuning not understood (6000 times, first on line");
        }));
    CHECK(std::ranges::any_of(
        ghostnote::core::toStrings(noisyResult->warnings), [](const std::string& w) {
            return w.contains(
                "2 lines of tablature read as text, not a staff (6000 times, first on line");
        }));

    // 3) Single measure with 1,024 beats, rhythm letters, and chord names exercises inner cursors.
    std::string singleChords = "  ";
    std::string singleRhythm = "  ";
    std::string singleNote = "e|";
    std::string singleB = "B|";
    std::string singleG = "G|";
    std::string singleD = "D|";
    std::string singleA = "A|";
    std::string singleE = "E|";
    for (std::size_t i = 0; i < 1'024; ++i) {
        singleChords += (i % 2 == 0) ? "Am  " : "C   ";
        singleRhythm += "T   ";
        singleNote += "--0-";
        singleB += "----";
        singleG += "----";
        singleD += "----";
        singleA += "----";
        singleE += "----";
    }
    const std::string denseMeasure =
        std::format("Time: 32/1\n\n{}\n{}\n{}|\n{}|\n{}|\n{}|\n{}|\n{}|\n", singleChords,
                    singleRhythm, singleNote, singleB, singleG, singleD, singleA, singleE);
    std::expected<ghostnote::io::ImportResult, ghostnote::io::FormatError> denseResult;
    const auto denseDuration =
        elapsedMs([&] { denseResult = ghostnote::io::importTextTab(denseMeasure); });
    INFO("Text tab single measure with 1024 beats took " << denseDuration.count() << " ms");
    REQUIRE(denseResult.has_value());
    CHECK(denseDuration < std::chrono::seconds(3));
    const auto& denseBeats = denseResult->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(denseBeats.size() == 1'024);
    REQUIRE(denseBeats[0].chord);
    CHECK(denseBeats[0].chord->name == "Am");
    REQUIRE(denseBeats[1].chord);
    CHECK(denseBeats[1].chord->name == "C");
}

TEST_CASE("SEC-6: MIDI missing end-of-track and thousands of lyric events scale linearly",
          "[io][midi][security][sec6]") {
    constexpr std::size_t kTracks = 120;
    std::string smf = midiHeader(1, static_cast<int>(kTracks), 480);
    for (std::size_t t = 0; t < kTracks; ++t) {
        std::string body;
        pushVarEvent(body, 0, {0x90, 60, 80});
        pushVarEvent(body, 480, {0x80, 60, 0});
        // Intentionally omit end-of-track (0xFF 0x2F 0x00).
        smf += midiChunk("MTrk", body);
    }

    std::expected<ghostnote::io::ImportResult, ghostnote::io::FormatError> imported;
    const auto duration = elapsedMs([&] { imported = ghostnote::io::importMidi(bytesOf(smf)); });
    INFO("MIDI 120 tracks without EOT took " << duration.count() << " ms");
    REQUIRE(imported.has_value());
    CHECK(duration < std::chrono::seconds(3));
    CHECK(
        ghostnote::core::toStrings(imported->warnings) ==
        std::vector<std::string>{"track has no end-of-track event (120 times, first in track 1)"});

    // Thousands of notes paired with thousands of lyric meta-events (assignLyrics KeyIndex).
    constexpr std::size_t kLyricNotes = 4'000;
    std::string lyricBody;
    lyricBody.reserve(kLyricNotes * 16);
    for (std::size_t i = 0; i < kLyricNotes; ++i) {
        pushVarEvent(lyricBody, i == 0 ? 0 : 120, {0xFF, 0x05, 0x03, 'l', 'a', ' '});
        if (i % 10 == 0) {
            pushVarEvent(lyricBody, 0, {0xFF, 0x05, 0x03, 'd', 'u', 'p'});
        }
        pushVarEvent(lyricBody, 0, {0x90, 60, 80});
        pushVarEvent(lyricBody, 120, {0x80, 60, 0});
    }
    pushVarEvent(lyricBody, 0, {0xFF, 0x2F, 0x00});
    const std::string lyricMidi = midiHeader(0, 1, 480) + midiChunk("MTrk", lyricBody);

    std::expected<ghostnote::io::ImportResult, ghostnote::io::FormatError> lyricImported;
    const auto lyricDuration =
        elapsedMs([&] { lyricImported = ghostnote::io::importMidi(bytesOf(lyricMidi)); });
    INFO("MIDI 4k notes + 4.4k lyrics took " << lyricDuration.count() << " ms");
    REQUIRE(lyricImported.has_value());
    CHECK(lyricDuration < std::chrono::seconds(6));
    CHECK(std::ranges::any_of(ghostnote::core::toStrings(lyricImported->warnings),
                              [](const std::string& w) {
                                  return w.contains("lyrics sharing a note dropped (400 times)");
                              }));
}

TEST_CASE("SEC-6: MIDI attacks waiting for their note-offs are ended oldest first, in linear time",
          "[io][midi][security][sec6]") {
    // C4 struck on three beats, its note-offs on the three after them.
    std::string overlapped;
    for (const int status : {0x90, 0x80}) {
        for (int i = 0; i < 3; ++i) {
            pushVarEvent(overlapped, status == 0x90 && i == 0 ? 0 : 480, {status, 60, 80});
        }
    }
    pushVarEvent(overlapped, 0, {0xFF, 0x2F, 0x00});
    const auto three =
        ghostnote::io::importMidi(bytesOf(midiHeader(0, 1, 480) + midiChunk("MTrk", overlapped)));
    REQUIRE(three.has_value());
    const auto& voices = three->song.track(0).staff(0).measure(0).voices;
    const core::Duration dottedHalf(core::NoteValue::Half, 1);
    REQUIRE(!voices[0].beats.empty());
    CHECK(voices[0].beats[0].duration == dottedHalf);
    REQUIRE(voices[1].beats.size() >= 2);
    CHECK(voices[1].beats[0].isRest());
    CHECK(voices[1].beats[1].duration == dottedHalf);

    // All struck at once, so that the chord is refused as soon as they are paired.
    constexpr std::size_t kWaiting = 120'000;
    std::string body;
    body.reserve(kWaiting * 8);
    for (std::size_t i = 0; i < kWaiting; ++i) {
        pushVarEvent(body, 0, {0x90, 60, 80});
    }
    for (std::size_t i = 0; i < kWaiting; ++i) {
        pushVarEvent(body, i == 0 ? 480 : 0, {0x80, 60, 0});
    }
    pushVarEvent(body, 0, {0xFF, 0x2F, 0x00});
    const std::vector<std::uint8_t> crowded =
        bytesOf(midiHeader(0, 1, 480) + midiChunk("MTrk", body));
    std::expected<ghostnote::io::ImportResult, ghostnote::io::FormatError> imported;
    const auto duration = elapsedMs([&] { imported = ghostnote::io::importMidi(crowded); });
    INFO("MIDI 120k waiting attacks took " << duration.count() << " ms");
    REQUIRE(!imported.has_value());
    CHECK(imported.error().message.contains("120000 notes per beat"));
#ifndef __has_feature // MSVC
#define __has_feature(name) 0
#endif
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
    constexpr std::chrono::seconds kLimit(15); // up to 5.4 s in CI
#else
    constexpr std::chrono::seconds kLimit(3);
#endif
    CHECK(duration < kLimit);
}
