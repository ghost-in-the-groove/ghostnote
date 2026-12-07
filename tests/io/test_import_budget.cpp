// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/open.hpp>
#include <ghostnote/io/text_tab.hpp>

#include "../temporary_path.hpp"
#include "archive.hpp"
#include "gpx_container.hpp"
#include "guitar_pro_binary.hpp"
#include "import_budget.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

namespace {

namespace core = ghostnote::core;
namespace detail = ghostnote::io::detail;
using ghostnote::io::FormatError;

std::vector<std::uint8_t> bytesOf(std::string_view text) {
    return {text.begin(), text.end()};
}

std::uint16_t le16(const std::vector<std::uint8_t>& bytes, std::size_t at) {
    return static_cast<std::uint16_t>(bytes[at] | (bytes[at + 1] << 8U));
}

std::uint32_t le32(const std::vector<std::uint8_t>& bytes, std::size_t at) {
    return static_cast<std::uint32_t>(bytes[at]) |
           (static_cast<std::uint32_t>(bytes[at + 1]) << 8U) |
           (static_cast<std::uint32_t>(bytes[at + 2]) << 16U) |
           (static_cast<std::uint32_t>(bytes[at + 3]) << 24U);
}

void putLe32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>((value >> (8U * i)) & 0xFFU);
    }
}

void putBe32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>((value >> (8U * (3 - i))) & 0xFFU);
    }
}

// Rewrites the uncompressed size field in both the Central Directory and Local
// File Header for `entryName` without touching its compressed stream or CRC32.
void forgeZipDeclaredSize(std::vector<std::uint8_t>& zipBytes, std::string_view entryName,
                          std::uint32_t forgedSize) {
    REQUIRE(zipBytes.size() >= 22);
    std::size_t eocd = zipBytes.size() - 22;
    while (eocd > 0 && !(zipBytes[eocd] == 0x50 && zipBytes[eocd + 1] == 0x4B &&
                         zipBytes[eocd + 2] == 0x05 && zipBytes[eocd + 3] == 0x06)) {
        --eocd;
    }
    REQUIRE(zipBytes[eocd] == 0x50);
    const std::uint16_t count = le16(zipBytes, eocd + 10);
    std::size_t pos = le32(zipBytes, eocd + 16);
    bool patched = false;
    for (std::uint16_t i = 0; i < count; ++i) {
        REQUIRE(pos + 46 <= zipBytes.size());
        REQUIRE(zipBytes[pos] == 0x50);
        REQUIRE(zipBytes[pos + 1] == 0x4B);
        REQUIRE(zipBytes[pos + 2] == 0x01);
        REQUIRE(zipBytes[pos + 3] == 0x02);
        const std::uint16_t nameLen = le16(zipBytes, pos + 28);
        const std::uint16_t extraLen = le16(zipBytes, pos + 30);
        const std::uint16_t commentLen = le16(zipBytes, pos + 32);
        const std::uint32_t localOffset = le32(zipBytes, pos + 42);
        const std::string_view name(reinterpret_cast<const char*>(zipBytes.data() + pos + 46),
                                    nameLen);
        if (name == entryName) {
            putLe32(zipBytes, pos + 24, forgedSize);
            REQUIRE(localOffset + 30 <= zipBytes.size());
            REQUIRE(zipBytes[localOffset] == 0x50);
            REQUIRE(zipBytes[localOffset + 1] == 0x4B);
            REQUIRE(zipBytes[localOffset + 2] == 0x03);
            REQUIRE(zipBytes[localOffset + 3] == 0x04);
            putLe32(zipBytes, localOffset + 22, forgedSize);
            patched = true;
            break;
        }
        pos += 46U + nameLen + extraLen + commentLen;
    }
    REQUIRE(patched);
}

std::string varLength(std::uint32_t value) {
    std::string out(1, static_cast<char>(value & 0x7FU));
    while ((value >>= 7U) != 0) {
        out.insert(out.begin(), static_cast<char>((value & 0x7FU) | 0x80U));
    }
    return out;
}

std::string midiChunk(std::string_view id, std::string_view body) {
    std::string out(id);
    std::vector<std::uint8_t> sizeBytes(4);
    putBe32(sizeBytes, 0, static_cast<std::uint32_t>(body.size()));
    out.append(reinterpret_cast<const char*>(sizeBytes.data()), 4);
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

void pushVarEvent(std::string& trackBody, std::uint32_t delta, std::initializer_list<int> bytes) {
    trackBody += varLength(delta);
    for (const int b : bytes) {
        trackBody.push_back(static_cast<char>(static_cast<std::uint8_t>(b)));
    }
}

void appendGp5ByteString(std::vector<std::uint8_t>& out, std::string_view text, std::size_t width) {
    out.push_back(static_cast<std::uint8_t>(std::min(text.size(), width)));
    for (std::size_t i = 0; i < width; ++i) {
        out.push_back(i < text.size() ? static_cast<std::uint8_t>(text[i]) : 0U);
    }
}

void appendGpIntByteString(std::vector<std::uint8_t>& out, std::string_view text) {
    const std::size_t start = out.size();
    out.resize(start + 4);
    putLe32(out, start, static_cast<std::uint32_t>(text.size() + 1));
    out.push_back(static_cast<std::uint8_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

void appendGpIntString(std::vector<std::uint8_t>& out, std::string_view text) {
    const std::size_t start = out.size();
    out.resize(start + 4);
    putLe32(out, start, static_cast<std::uint32_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

void appendGpI32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    const std::size_t start = out.size();
    out.resize(start + 4);
    putLe32(out, start, value);
}

// Builds a GP5.10 binary header right up to `measureCount` and `trackCount`.
std::vector<std::uint8_t> gp5PrefixWithCounts(std::uint32_t measures, std::uint32_t tracks) {
    std::vector<std::uint8_t> out;
    appendGp5ByteString(out, "FICHIER GUITAR PRO v5.10", 30);
    for (int i = 0; i < 9; ++i) {
        appendGpIntByteString(out, ""); // credits & instructions
    }
    appendGpI32(out, 0); // notice line count
    appendGpI32(out, 1); // lyrics track
    for (int i = 0; i < 5; ++i) {
        appendGpI32(out, 1); // line start measure
        appendGpIntString(out, "");
    }
    out.resize(out.size() + 4 + 4 + 11, 0); // master volume and eq
    out.resize(out.size() + 7 * 4 + 2, 0);  // page setup
    for (int i = 0; i < 11; ++i) {
        appendGpIntByteString(out, ""); // headers, footers, tempo name
    }
    appendGpI32(out, 120);               // start bpm
    out.push_back(0);                    // tempo hidden
    out.resize(out.size() + 5, 0);       // key + octave
    out.resize(out.size() + 64 * 12, 0); // 64 MIDI channels
    out.resize(out.size() + 19 * 2, 0);  // 19 directions
    appendGpI32(out, 0);                 // master reverb
    appendGpI32(out, measures);
    appendGpI32(out, tracks);
    return out;
}

} // namespace

TEST_CASE("Import budget: overflow-safe measure-slot multiplication", "[io][security]") {
    CHECK_FALSE(detail::checkedProduct(std::numeric_limits<std::size_t>::max(), 2).has_value());
    CHECK_THROWS_AS(detail::checkTrackStaffMeasures("Test", std::size_t{1} << 40U,
                                                    std::size_t{1} << 40U,
                                                    detail::kDefaultImportBudget),
                    FormatError);
    try {
        detail::checkTrackStaffMeasures("Test", std::size_t{1} << 40U, std::size_t{1} << 40U,
                                        detail::kDefaultImportBudget);
    } catch (const FormatError& error) {
        CHECK(error.message.contains("tracks * staves * measures"));
        CHECK(error.message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTrackStaffMeasures)));
    }
}

TEST_CASE("Import budget: forged zip declared sizes grow incrementally and oversized entries fail",
          "[io][security]") {
    constexpr std::string_view kSmallPayload = "0123456789";
    std::vector<std::uint8_t> smallZip = detail::writeZip(std::array{
        detail::ZipEntry{.name = "data.txt", .content = kSmallPayload, .level = 6},
    });
    forgeZipDeclaredSize(smallZip, "data.txt", 500U << 20U); // claim 500 MiB for 10 bytes

    detail::ZipReader reader(smallZip, detail::kDefaultImportBudget.maxArchiveBytes);
    REQUIRE(reader.ok());
    const std::optional<std::string> extracted = reader.entry("data.txt", 4096);
    REQUIRE(extracted.has_value());
    CHECK(*extracted == kSmallPayload);
    CHECK(extracted->capacity() < (std::size_t{1} << 20U));

    // Also verify end-to-end importer works when a small native .ghost or .mxl claims 500 MiB,
    // or underclaims 0 bytes for a multi-chunk entry requiring growth + YYJSON padding.
    core::Song song;
    song.info().title = "Tiny";
    song.appendMeasures(1);
    std::vector<std::uint8_t> nativeBytes = ghostnote::io::encodeNative(song);
    forgeZipDeclaredSize(nativeBytes, "song.json", 500U << 20U);
    const auto decoded = ghostnote::io::readNative(nativeBytes);
    REQUIRE(decoded.has_value());
    CHECK(decoded->song.info().title == "Tiny");

    core::Song grownSong;
    grownSong.info().title = std::string(12'000, 't');
    grownSong.appendMeasures(1);
    std::vector<std::uint8_t> underclaimedNative = ghostnote::io::encodeNative(grownSong);
    forgeZipDeclaredSize(underclaimedNative, "song.json", 0U);
    const auto decodedUnderclaimed = ghostnote::io::readNative(underclaimedNative);
    REQUIRE(decodedUnderclaimed.has_value());
    CHECK(decodedUnderclaimed->song.info().title == grownSong.info().title);

    const std::string tinyXml = "<score-partwise version=\"4.0\"><part-list><score-part id=\"P1\">"
                                "<part-name>P</part-name></score-part></part-list><part id=\"P1\">"
                                "<measure number=\"1\"/></part></score-partwise>";
    const std::string containerXml =
        "<container><rootfiles><rootfile full-path=\"score.xml\"/></rootfiles></container>";
    std::vector<std::uint8_t> mxlBytes = detail::writeZip(std::array{
        detail::ZipEntry{.name = "META-INF/container.xml", .content = containerXml, .level = 6},
        detail::ZipEntry{.name = "score.xml", .content = tinyXml, .level = 6},
    });
    forgeZipDeclaredSize(mxlBytes, "score.xml", 500U << 20U);
    const auto importedMxl = ghostnote::io::importMusicXmlBytes(mxlBytes);
    REQUIRE(importedMxl.has_value());
    CHECK(importedMxl->song.measureCount() == 1);

    // Actual inflated payload exceeding per-entry or cumulative archive limit fails naming limit.
    const std::string bombPayload(10'000, 'x');
    const std::vector<std::uint8_t> bombZip = detail::writeZip(std::array{
        detail::ZipEntry{.name = "a.txt", .content = std::string_view(bombPayload).substr(0, 5000)},
        detail::ZipEntry{.name = "b.txt", .content = std::string_view(bombPayload).substr(0, 5000)},
    });
    {
        detail::ZipReader limitedEntry(bombZip);
        try {
            (void)limitedEntry.entry("a.txt", 4096);
            FAIL("expected FormatError");
        } catch (const FormatError& error) {
            CHECK(error.message.contains("4096"));
        }
    }
    {
        detail::ZipReader limitedArchive(bombZip, 8192);
        REQUIRE(limitedArchive.entry("a.txt", 8192).has_value());
        try {
            (void)limitedArchive.entry("b.txt", 8192);
            FAIL("expected FormatError");
        } catch (const FormatError& error) {
            CHECK(error.message.contains("8192"));
        }
    }

    // Actual zip bomb exceeding default maxEntryBytes (256 MiB) refuses cleanly via public reader.
    const std::string hugeJson(detail::kDefaultImportBudget.maxEntryBytes + 128, ' ');
    const std::vector<std::uint8_t> hugeZip = detail::writeZip(std::array{
        detail::ZipEntry{.name = "mimetype", .content = ghostnote::io::kNativeMimeType, .level = 0},
        detail::ZipEntry{.name = "song.json", .content = hugeJson, .level = 1},
    });
    const auto hugeResult = ghostnote::io::readNative(hugeZip);
    REQUIRE_FALSE(hugeResult.has_value());
    CHECK(hugeResult.error().message.contains(
        std::to_string(detail::kDefaultImportBudget.maxEntryBytes)));
}

TEST_CASE("Import budget: readFile refuses oversized files and non-regular paths without blocking",
          "[io][security]") {
    const auto folder = ghostnote::testing::temporaryPath("ghostnote-budget-files");
    const ghostnote::testing::RemovedAfter removed(folder);
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);

    const auto bigFile = folder / "big.txt";
    {
        std::ofstream out(bigFile, std::ios::binary);
        out << std::string(512, 'a');
    }
    const auto overCap = detail::readFile(bigFile, 128);
    REQUIRE_FALSE(overCap.has_value());
    CHECK(overCap.error().message.contains("128"));

    // Directories are refused cleanly by readFile and every file importer.
    CHECK_FALSE(detail::readFile(folder).has_value());
    CHECK_FALSE(ghostnote::io::importMusicXmlFile(folder).has_value());
    CHECK_FALSE(ghostnote::io::importMidiFile(folder).has_value());
    CHECK_FALSE(ghostnote::io::importGuitarProFile(folder).has_value());
    CHECK_FALSE(ghostnote::io::openNative(folder).has_value());
    CHECK_FALSE(ghostnote::io::importTextTabFile(folder).has_value());
    CHECK_FALSE(ghostnote::io::openFile(folder).has_value());

#if !defined(_WIN32)
    const auto fifoPath = folder / "pipe.musicxml";
    REQUIRE(::mkfifo(fifoPath.c_str(), 0600) == 0);
    const auto fifoResult = ghostnote::io::importMusicXmlFile(fifoPath);
    REQUIRE_FALSE(fifoResult.has_value());
    CHECK(fifoResult.error().message.contains("non-regular"));
#endif
}

TEST_CASE("MIDI: huge end-of-track ticks on empty or note tracks do not inflate song length",
          "[io][midi][security]") {
    // Empty conductor track with EOT at 100M ticks alongside a 1-bar note track.
    {
        std::string conductor;
        pushVarEvent(conductor, 100'000'000U, {0xFF, 0x2F, 0x00});
        std::string notes;
        pushVarEvent(notes, 0, {0x90, 60, 80});
        pushVarEvent(notes, 1920, {0x80, 60, 0});
        pushVarEvent(notes, 0, {0xFF, 0x2F, 0x00});
        const std::string smf =
            midiHeader(1, 2, 480) + midiChunk("MTrk", conductor) + midiChunk("MTrk", notes);
        const auto imported = ghostnote::io::importMidi(bytesOf(smf));
        REQUIRE(imported.has_value());
        CHECK(imported->song.measureCount() == 1);
    }

    // Note track itself carries an EOT 100M ticks after a 1-bar note.
    {
        std::string notes;
        pushVarEvent(notes, 0, {0x90, 60, 80});
        pushVarEvent(notes, 1920, {0x80, 60, 0});
        pushVarEvent(notes, 100'000'000U, {0xFF, 0x2F, 0x00});
        const std::string smf = midiHeader(0, 1, 480) + midiChunk("MTrk", notes);
        const auto imported = ghostnote::io::importMidi(bytesOf(smf));
        REQUIRE(imported.has_value());
        CHECK(imported->song.measureCount() <= 4);
    }

    // Unterminated note followed by a 100M-tick EOT stays near its onset.
    {
        std::string notes;
        pushVarEvent(notes, 0, {0x90, 60, 80});
        pushVarEvent(notes, 100'000'000U, {0xFF, 0x2F, 0x00});
        const std::string smf = midiHeader(0, 1, 480) + midiChunk("MTrk", notes);
        const auto imported = ghostnote::io::importMidi(bytesOf(smf));
        REQUIRE(imported.has_value());
        CHECK(imported->song.measureCount() <= 4);
    }

    // Empty note-less track with 100M-tick EOT allocates zero measures.
    {
        std::string emptyTrack;
        pushVarEvent(emptyTrack, 100'000'000U, {0xFF, 0x2F, 0x00});
        const std::string smf = midiHeader(0, 1, 480) + midiChunk("MTrk", emptyTrack);
        const auto imported = ghostnote::io::importMidi(bytesOf(smf));
        REQUIRE(imported.has_value());
        CHECK(imported->song.measureCount() == 0);
    }

    // Note placed far past maxMeasures fails cleanly naming the measure limit.
    {
        std::string notes;
        pushVarEvent(notes, 200'000'000U, {0x90, 60, 80});
        pushVarEvent(notes, 480, {0x80, 60, 0});
        pushVarEvent(notes, 0, {0xFF, 0x2F, 0x00});
        const std::string smf = midiHeader(0, 1, 480) + midiChunk("MTrk", notes);
        const auto imported = ghostnote::io::importMidi(bytesOf(smf));
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxMeasures)));
    }

    // MIDI tracks, track * staves * measures, and notes per beat respect ImportBudget limits.
    {
        std::string smf = midiHeader(1, 130, 480);
        for (int t = 0; t < 129; ++t) {
            std::string body;
            pushVarEvent(body, 0, {0x90, 60 + (t % 12), 80});
            pushVarEvent(body, 480, {0x80, 60 + (t % 12), 0});
            pushVarEvent(body, 0, {0xFF, 0x2F, 0x00});
            smf += midiChunk("MTrk", body);
        }
        const auto imported = ghostnote::io::importMidi(bytesOf(smf));
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTracks)));
    }
    {
        // 32 tracks * 16,000 measures = 512,000 slots (> 500,000), refused before appendMeasures().
        std::string smf = midiHeader(1, 32, 480);
        for (int t = 0; t < 32; ++t) {
            std::string body;
            const std::uint32_t onset = t == 0 ? 16'000U * 1920U : 0U;
            pushVarEvent(body, onset, {0x90, 60, 80});
            pushVarEvent(body, 480, {0x80, 60, 0});
            pushVarEvent(body, 0, {0xFF, 0x2F, 0x00});
            smf += midiChunk("MTrk", body);
        }
        const auto imported = ghostnote::io::importMidi(bytesOf(smf));
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains("tracks * staves * measures"));
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTrackStaffMeasures)));
    }
    {
        // 129 simultaneous notes on a single beat exceed maxNotesPerBeat (128).
        std::string notes;
        for (int i = 0; i < 129; ++i) {
            pushVarEvent(notes, 0, {0x90, 60, 80});
        }
        for (int i = 0; i < 129; ++i) {
            pushVarEvent(notes, i == 0 ? 1920 : 0, {0x80, 60, 0});
        }
        pushVarEvent(notes, 0, {0xFF, 0x2F, 0x00});
        const std::string smf = midiHeader(0, 1, 480) + midiChunk("MTrk", notes);
        const auto imported = ghostnote::io::importMidi(bytesOf(smf));
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxNotesPerBeat)));
    }
}

TEST_CASE("Guitar Pro 6-8: ID reuse amplification and size limits fail with FormatError",
          "[io][guitarpro][security]") {
    const auto repeatToken = [](std::string_view token, std::size_t count) {
        std::string out;
        out.reserve(token.size() * count);
        for (std::size_t i = 0; i < count; ++i) {
            out.append(token);
        }
        return out;
    };

    // Reusing one beat ID past maxBeatsPerVoice (4096).
    {
        const std::string xml =
            "<GPIF><Score /><Tracks><Track id=\"0\"><Name>A</Name></Track></Tracks>"
            "<MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars>"
            "<Bars><Bar id=\"0\"><Voices>0 -1 -1 -1</Voices></Bar></Bars>"
            "<Voices><Voice id=\"0\"><Beats>" +
            repeatToken("0 ", 4097) +
            "</Beats></Voice></Voices>"
            "<Beats><Beat id=\"0\"><Rhythm ref=\"0\"/></Beat></Beats>"
            "<Rhythms><Rhythm id=\"0\"><NoteValue>Whole</NoteValue></Rhythm></Rhythms></GPIF>";
        const auto imported = ghostnote::io::importGpif(xml);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxBeatsPerVoice)));
    }

    // Reusing one note ID past maxNotesPerBeat (128).
    {
        const std::string xml =
            "<GPIF><Score /><Tracks><Track id=\"0\"><Name>A</Name></Track></Tracks>"
            "<MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars>"
            "<Bars><Bar id=\"0\"><Voices>0 -1 -1 -1</Voices></Bar></Bars>"
            "<Voices><Voice id=\"0\"><Beats>0</Beats></Voice></Voices>"
            "<Beats><Beat id=\"0\"><Rhythm ref=\"0\"/><Notes>" +
            repeatToken("0 ", 129) +
            "</Notes></Beat></Beats>"
            "<Notes><Note id=\"0\"><Properties><Property name=\"Midi\"><Number>60</Number>"
            "</Property></Properties></Note></Notes>"
            "<Rhythms><Rhythm id=\"0\"><NoteValue>Whole</NoteValue></Rhythm></Rhythms></GPIF>";
        const auto imported = ghostnote::io::importGpif(xml);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxNotesPerBeat)));
    }

    // Reusing Bar/Voice/Beat IDs across measures to exceed maxTotalBeats (1,000,000).
    {
        const std::string barRefs = repeatToken("0 ", 1);
        const std::string bars =
            repeatToken("<MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar>", 251);
        const std::string xml =
            "<GPIF><Score /><Tracks><Track id=\"0\"><Name>A</Name></Track></Tracks>"
            "<MasterBars>" +
            bars +
            "</MasterBars>"
            "<Bars><Bar id=\"0\"><Voices>0 -1 -1 -1</Voices></Bar></Bars>"
            "<Voices><Voice id=\"0\"><Beats>" +
            repeatToken("0 ", 4000) +
            "</Beats></Voice></Voices>"
            "<Beats><Beat id=\"0\"><Rhythm ref=\"0\"/></Beat></Beats>"
            "<Rhythms><Rhythm id=\"0\"><NoteValue>Quarter</NoteValue></Rhythm></Rhythms></GPIF>";
        const auto imported = ghostnote::io::importGpif(xml);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTotalBeats)));
    }

    // Too many tracks, staves per track, and tracks * staves * measures.
    {
        std::string tracks = "<Tracks>";
        for (int i = 0; i < 129; ++i) {
            tracks += std::format("<Track id=\"{}\"><Name>T</Name></Track>", i);
        }
        tracks += "</Tracks>";
        const auto imported = ghostnote::io::importGpif("<GPIF><Score />" + tracks + "</GPIF>");
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTracks)));
    }
    {
        const std::string staves = repeatToken("<Staff />", 17);
        const std::string xml = "<GPIF><Score /><Tracks><Track id=\"0\"><Name>A</Name><Staves>" +
                                staves + "</Staves></Track></Tracks></GPIF>";
        const auto imported = ghostnote::io::importGpif(xml);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxStavesPerTrack)));
    }
    {
        std::string tracks = "<Tracks>";
        for (int i = 0; i < 11; ++i) {
            tracks += std::format("<Track id=\"{}\"><Name>T</Name></Track>", i);
        }
        tracks += "</Tracks><MasterBars>" +
                  repeatToken("<MasterBar><Time>4/4</Time></MasterBar>", 50'000) + "</MasterBars>";
        const auto imported = ghostnote::io::importGpif("<GPIF><Score />" + tracks + "</GPIF>");
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains("tracks * staves * measures"));
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTrackStaffMeasures)));
    }
}

TEST_CASE("Guitar Pro 3-5 and GP6 containers: budget limits fail naming exceeded limit",
          "[io][guitarpro][security]") {
    const auto expectFailure = [](std::span<const std::uint8_t> bytes, std::size_t expectedLimit) {
        const auto imported = ghostnote::io::importGuitarPro(bytes);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(std::to_string(expectedLimit)));
    };
    expectFailure(gp5PrefixWithCounts(100'001, 1), detail::kDefaultImportBudget.maxMeasures);
    expectFailure(gp5PrefixWithCounts(1, 129), detail::kDefaultImportBudget.maxTracks);
    expectFailure(gp5PrefixWithCounts(30'000, 20),
                  detail::kDefaultImportBudget.maxTrackStaffMeasures);

    // BCFS container entry exceeding tight ImportBudget entry limit.
    constexpr std::size_t kSector = 0x1000;
    std::vector<std::uint8_t> fs(kSector * 3, 0);
    std::memcpy(fs.data(), "BCFS", 4);
    putLe32(fs, kSector + 4, 2);
    const std::string_view entryName = "score.gpif";
    std::memcpy(fs.data() + kSector + 4 + 0x04, entryName.data(), entryName.size());
    putLe32(fs, kSector + 4 + 0x8C, 512);
    putLe32(fs, kSector + 4 + 0x94, 2);

    const detail::ImportBudget tight{.maxEntryBytes = 100};
    const detail::GpxContainer container(fs, tight);
    try {
        (void)container.entry("score.gpif", tight.maxEntryBytes);
        FAIL("expected FormatError");
    } catch (const FormatError& error) {
        CHECK(error.message.contains("100"));
    }
}

TEST_CASE("MusicXML: budget limits refuse excess tracks, staves, measures, and slot product",
          "[musicxml][security]") {
    const auto repeatStr = [](std::string_view chunk, std::size_t count) {
        std::string out;
        out.reserve(chunk.size() * count);
        for (std::size_t i = 0; i < count; ++i) {
            out.append(chunk);
        }
        return out;
    };

    // 129 parts -> exceeds maxTracks (128).
    {
        std::string xml = "<score-partwise version=\"4.0\"><part-list>";
        std::string parts;
        for (int i = 1; i <= 129; ++i) {
            xml += std::format("<score-part id=\"P{}\"><part-name>P</part-name></score-part>", i);
            parts += std::format("<part id=\"P{}\"><measure number=\"1\"/></part>", i);
        }
        xml += "</part-list>" + parts + "</score-partwise>";
        const auto imported = ghostnote::io::importMusicXml(xml);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTracks)));
    }

    // 17 staves declared -> exceeds maxStavesPerTrack (16).
    {
        const std::string xml =
            "<score-partwise version=\"4.0\"><part-list><score-part id=\"P1\">"
            "<part-name>P</part-name></score-part></part-list><part id=\"P1\">"
            "<measure number=\"1\"><attributes><staves>17</staves></attributes></measure>"
            "</part></score-partwise>";
        const auto imported = ghostnote::io::importMusicXml(xml);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxStavesPerTrack)));
    }

    // 10 parts * 55,000 measures = 550,000 -> caught BEFORE expanding parts 2..10 to 55,000 bars.
    {
        std::string xml = "<score-partwise version=\"4.0\"><part-list>";
        for (int i = 1; i <= 10; ++i) {
            xml += std::format("<score-part id=\"P{}\"><part-name>P</part-name></score-part>", i);
        }
        xml += "</part-list><part id=\"P1\">";
        xml += repeatStr("<measure number=\"1\"/>", 55'000);
        xml += "</part>";
        for (int i = 2; i <= 10; ++i) {
            xml += std::format("<part id=\"P{}\"><measure number=\"1\"/></part>", i);
        }
        xml += "</score-partwise>";
        const auto imported = ghostnote::io::importMusicXml(xml);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains("tracks * staves * measures"));
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTrackStaffMeasures)));
    }

    // 4097 beats in one voice.
    {
        const std::string note = "<note><pitch><step>C</step><octave>4</octave></pitch>"
                                 "<duration>1</duration><type>quarter</type></note>";
        const std::string xml =
            "<score-partwise version=\"4.0\"><part-list><score-part id=\"P1\">"
            "<part-name>P</part-name></score-part></part-list><part id=\"P1\">"
            "<measure number=\"1\"><attributes><divisions>1</divisions></attributes>" +
            repeatStr(note, 4097) + "</measure></part></score-partwise>";
        const auto imported = ghostnote::io::importMusicXml(xml);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxBeatsPerVoice)));
    }

    // 129 chord notes on a single beat.
    {
        const std::string head = "<note><pitch><step>C</step><octave>4</octave></pitch>"
                                 "<duration>4</duration><type>whole</type></note>";
        const std::string chordNote =
            "<note><chord/><pitch><step>C</step><octave>4</octave></pitch>"
            "<duration>4</duration><type>whole</type></note>";
        const std::string xml =
            "<score-partwise version=\"4.0\"><part-list><score-part id=\"P1\">"
            "<part-name>P</part-name></score-part></part-list><part id=\"P1\">"
            "<measure number=\"1\"><attributes><divisions>1</divisions></attributes>" +
            head + repeatStr(chordNote, 128) + "</measure></part></score-partwise>";
        const auto imported = ghostnote::io::importMusicXml(xml);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxNotesPerBeat)));
    }
}

TEST_CASE("Native .ghost: budget limits refuse excess measures, tracks, slots, beats, and notes",
          "[io][native][security]") {
    const auto repeatComma = [](std::string_view item, std::size_t count) {
        std::string out;
        out.reserve((item.size() + 1) * count);
        for (std::size_t i = 0; i < count; ++i) {
            if (i > 0) {
                out.push_back(',');
            }
            out.append(item);
        }
        return out;
    };

    // 100,001 measures.
    {
        const std::string json = R"({"format":"ghostnote","formatVersion":1,"measures":[)" +
                                 repeatComma("{}", 100'001) + "]}";
        const auto imported = ghostnote::io::readSongJson(json);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxMeasures)));
    }

    // 129 tracks.
    {
        const std::string track = R"({"staves":[{"clef":"treble"}]})";
        const std::string json = R"({"format":"ghostnote","formatVersion":1,"tracks":[)" +
                                 repeatComma(track, 129) + "]}";
        const auto imported = ghostnote::io::readSongJson(json);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTracks)));
    }

    // 17 staves in one track.
    {
        const std::string json =
            R"({"format":"ghostnote","formatVersion":1,"tracks":[{"staves":[)" +
            repeatComma(R"({"clef":"treble"})", 17) + "]}]}";
        const auto imported = ghostnote::io::readSongJson(json);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxStavesPerTrack)));
    }

    // 10 tracks * 10 staves * 6,000 measures = 600,000 slots > 500,000.
    {
        const std::string staff = R"({"clef":"treble"})";
        const std::string track = R"({"staves":[)" + repeatComma(staff, 10) + "]}";
        const std::string json = R"({"format":"ghostnote","formatVersion":1,"measures":[)" +
                                 repeatComma("{}", 6000) + R"(],"tracks":[)" +
                                 repeatComma(track, 10) + "]}";
        const auto imported = ghostnote::io::readSongJson(json);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains("tracks * staves * measures"));
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTrackStaffMeasures)));
    }

    // 4097 beats per voice.
    {
        const std::string beat = R"({"duration":"32"})";
        const std::string json =
            R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"staves":[{"clef":"treble","measures":[[[)" +
            repeatComma(beat, 4097) + "]]]}]}]}";
        const auto imported = ghostnote::io::readSongJson(json);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxBeatsPerVoice)));
    }

    // 129 notes per beat.
    {
        const std::string note = R"({"pitch":"C4"})";
        const std::string json =
            R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"staves":[{"clef":"treble","measures":[[[{"duration":"4","notes":[)" +
            repeatComma(note, 129) + "]}]]]}]}]}";
        const auto imported = ghostnote::io::readSongJson(json);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxNotesPerBeat)));
    }

    // 1001 bend points on one note.
    {
        const std::string json =
            R"({"format":"ghostnote","formatVersion":1,"measures":[{}],"tracks":[{"staves":[{"clef":"treble","measures":[[[{"duration":"4","notes":[{"pitch":"C4","effects":{"bend":[)" +
            repeatComma("[0,0]", 1001) + "]}}]}]]]}]}]}";
        const auto imported = ghostnote::io::readSongJson(json);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxBendPoints)));
    }
}

TEST_CASE("Text tablature: budget limits refuse excess tracks, measures, and measure slots",
          "[io][texttab][security]") {
    // 129 tracks by giving each block a distinct 4-string letter tuning (out of 7^4 = 2401).
    {
        constexpr std::array<char, 7> kNotes{'A', 'B', 'C', 'D', 'E', 'F', 'G'};
        std::string text;
        int count = 0;
        for (const char a : kNotes) {
            for (const char b : kNotes) {
                for (const char c : kNotes) {
                    if (++count > 129) {
                        break;
                    }
                    text += std::format("{}|--|\n{}|--|\n{}|--|\nG|--|\n\n", a, b, c);
                }
                if (count > 129) {
                    break;
                }
            }
            if (count > 129) {
                break;
            }
        }
        const auto imported = ghostnote::io::importTextTab(text);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTracks)));
    }

    // 10 distinct tracks where track 0 reaches 55,001 measures (10 * 55,001 > 500,000).
    {
        constexpr std::array<char, 5> kTop{'A', 'B', 'C', 'D', 'E'};
        constexpr std::array<char, 2> kSecond{'A', 'B'};
        std::string text;
        for (const char top : kTop) {
            for (const char second : kSecond) {
                text += std::format("{}|--|\n{}|--|\nG|--|\nD|--|\n\n", top, second);
            }
        }
        std::string barRow;
        barRow.reserve(55'000 * 3 + 2);
        for (int m = 0; m < 55'000; ++m) {
            barRow += "--|";
        }
        text += "A|" + barRow + "\n";
        text += "A|" + barRow + "\n";
        text += "G|" + barRow + "\n";
        text += "D|" + barRow + "\n";
        const auto imported = ghostnote::io::importTextTab(text);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains("tracks * staves * measures"));
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxTrackStaffMeasures)));
    }

    // 100,001 measures on one track exceed maxMeasures (100,000).
    {
        std::string barRow;
        barRow.reserve(100'001 * 3 + 2);
        for (int m = 0; m < 100'001; ++m) {
            barRow += "--|";
        }
        const std::string line = "e|" + barRow + "\n";
        const std::string text = line + line + line + line + line + line;
        const auto imported = ghostnote::io::importTextTab(text);
        REQUIRE_FALSE(imported.has_value());
        CHECK(imported.error().message.contains(
            std::to_string(detail::kDefaultImportBudget.maxMeasures)));
    }
}
