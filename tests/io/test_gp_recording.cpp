// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/gp_recording.hpp>

#include "../temporary_path.hpp"
#include "archive.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace detail = ghostnote::io::detail;
using Catch::Approx;
using ghostnote::core::RecordingSyncAnchor;
using ghostnote::io::FormatError;
using ghostnote::io::GpRecordingInfo;
using ghostnote::io::GpRecordingOptions;
using ghostnote::io::gpSyncPoints;
using ghostnote::io::importGpRecording;
using ghostnote::io::importGpRecordingFile;
using ghostnote::io::importGpRecordingFromGpif;
using ghostnote::io::sanitizeRecordingFilename;
using ghostnote::io::writeGpRecordingAudioFile;

namespace {

std::vector<std::uint8_t> makeGpZip(const std::vector<std::pair<std::string, std::string>>& files) {
    std::vector<detail::ZipEntry> entries;
    entries.reserve(files.size());
    for (const auto& [name, content] : files) {
        entries.push_back(detail::ZipEntry{.name = name, .content = content, .level = 6});
    }
    return detail::writeZip(entries);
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
        const std::uint16_t nameLen = le16(zipBytes, pos + 28);
        const std::uint16_t extraLen = le16(zipBytes, pos + 30);
        const std::uint16_t commentLen = le16(zipBytes, pos + 32);
        const std::uint32_t localOffset = le32(zipBytes, pos + 42);
        const std::string_view name(reinterpret_cast<const char*>(zipBytes.data() + pos + 46),
                                    nameLen);
        if (name == entryName) {
            putLe32(zipBytes, pos + 24, forgedSize);
            putLe32(zipBytes, localOffset + 22, forgedSize);
            patched = true;
            break;
        }
        pos += 46U + nameLen + extraLen + commentLen;
    }
    REQUIRE(patched);
}

std::string minimalScoreGpif(std::string_view extraBody = "") {
    return std::string(
               R"(<?xml version="1.0" encoding="utf-8"?><GPIF><Score><Title><![CDATA[Test]]></Title></Score>)") +
           std::string(extraBody) +
           R"(<MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars></GPIF>)";
}

std::string binarySamplePayload() {
    std::string data("RIFF\x24\x00\x00\x00WAVEfmt ", 16);
    for (int i = 0; i < 48; ++i) {
        data.push_back(static_cast<char>((i * 37) & 0xFF));
    }
    return data;
}

} // namespace

TEST_CASE("GP recording: score without backing track, assets, or sync points returns nullopt",
          "[io][gp_recording]") {
    const auto emptyZip = makeGpZip({{"Content/score.gpif", minimalScoreGpif()}});
    const auto result = importGpRecording(emptyZip);
    REQUIRE(result.has_value());
    CHECK_FALSE(result->has_value());

    const auto stubZip = makeGpZip({
        {"Content/score.gpif",
         minimalScoreGpif(
             R"(<BackingTrack><PlaybackState>Default</PlaybackState><Enabled>false</Enabled><AssetId>-1</AssetId><FramePadding>0</FramePadding></BackingTrack>)")},
    });
    const auto stubResult = importGpRecording(stubZip);
    REQUIRE(stubResult.has_value());
    CHECK_FALSE(stubResult->has_value());

    const std::filesystem::path corpusGp =
        std::filesystem::path(GHOSTNOTE_CORPUS_DIR) / "gp" / "band.gp";
    if (std::filesystem::exists(corpusGp)) {
        const auto corpusResult = importGpRecordingFile(corpusGp);
        REQUIRE(corpusResult.has_value());
        CHECK_FALSE(corpusResult->has_value());
    }
}

TEST_CASE("GP recording: parses BackingTrack, Assets, embedded payload, and SyncPoints",
          "[io][gp_recording]") {
    const std::string audioPayload = binarySamplePayload();
    const std::string gpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Backed Song]]></Title></Score>
  <BackingTrack>
    <Name><![CDATA[Studio Backing]]></Name>
    <OriginalFilePath><![CDATA[C:\Sessions\studio_mix.wav]]></OriginalFilePath>
    <AssetId>0</AssetId>
    <Source>Local</Source>
    <Enabled>true</Enabled>
    <PlaybackState>Solo</PlaybackState>
    <ChannelStrip>
      <Parameters>0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.5 1 0.5 0.5 1.35 0.5 0.5 0.5</Parameters>
    </ChannelStrip>
    <FramePadding>-22050</FramePadding>
  </BackingTrack>
  <Assets>
    <Asset id="0">
      <OriginalFilePath><![CDATA[C:\Sessions\studio_mix.wav]]></OriginalFilePath>
      <OriginalFileSha1>0123456789abcdef0123456789abcdef01234567</OriginalFileSha1>
      <EmbeddedFilePath><![CDATA[Assets/studio_mix.wav]]></EmbeddedFilePath>
      <EmbeddedFileStoredPath><![CDATA[Content/Assets/9f8e7d6c.wav]]></EmbeddedFileStoredPath>
    </Asset>
  </Assets>
  <MasterTrack>
    <Tracks>0</Tracks>
    <Automations>
      <Automation>
        <Type>Tempo</Type>
        <Bar>0</Bar>
        <Position>0</Position>
        <Value>120 2</Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>0</Bar>
        <Position>0</Position>
        <Value>
          <SyncPointValue>
            <BarOccurrence>0</BarOccurrence>
            <ModifiedTempo>121.5</ModifiedTempo>
            <OriginalTempo>120</OriginalTempo>
            <FrameOffset>44100</FrameOffset>
          </SyncPointValue>
        </Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>1</Bar>
        <Position>0.5</Position>
        <Value>
          <BarOccurrence>1</BarOccurrence>
          <ModifiedTempo>119.0</ModifiedTempo>
          <OriginalTempo>120.0</OriginalTempo>
          <MillisecondOffset>3500</MillisecondOffset>
        </Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <BarIndex>3</BarIndex>
        <BarOccurrence>0</BarOccurrence>
        <Seconds>9.25</Seconds>
      </Automation>
    </Automations>
  </MasterTrack>
</GPIF>)";

    const auto gpBytes = makeGpZip({
        {"Content/score.gpif", gpif},
        {"Content/Assets/9f8e7d6c.wav", audioPayload},
    });

    const auto result = importGpRecording(gpBytes);
    REQUIRE(result.has_value());
    REQUIRE(result->has_value());

    const GpRecordingInfo& info = **result;
    CHECK(info.name == "Studio Backing");
    CHECK(info.originalFilePath == R"(C:\Sessions\studio_mix.wav)");
    CHECK(info.originalFileSha1 == "0123456789abcdef0123456789abcdef01234567");
    CHECK(info.embeddedArchivePath == "Content/Assets/9f8e7d6c.wav");
    CHECK(info.suggestedFilename == "studio_mix.wav");
    CHECK(info.source == "Local");
    CHECK(info.enabled);
    CHECK_FALSE(info.muted);
    CHECK(info.solo);
    CHECK(info.volume == Approx(1.35));
    CHECK(info.framePaddingSeconds == Approx(-0.5));
    CHECK(info.warnings.empty());

    REQUIRE(info.syncPoints.size() == 3);
    CHECK(info.syncPoints[0].measure == 0);
    CHECK(info.syncPoints[0].position == Approx(0.0));
    CHECK(info.syncPoints[0].occurrence == 0);
    CHECK(info.syncPoints[0].recordingSeconds == Approx(1.0));

    CHECK(info.syncPoints[1].measure == 1);
    CHECK(info.syncPoints[1].position == Approx(0.5));
    CHECK(info.syncPoints[1].occurrence == 1);
    CHECK(info.syncPoints[1].recordingSeconds == Approx(3.5));

    CHECK(info.syncPoints[2].measure == 3);
    CHECK(info.syncPoints[2].position == Approx(0.0));
    CHECK(info.syncPoints[2].occurrence == 0);
    CHECK(info.syncPoints[2].recordingSeconds == Approx(9.25));

    const std::vector<std::uint8_t> expectedBytes(
        reinterpret_cast<const std::uint8_t*>(audioPayload.data()),
        reinterpret_cast<const std::uint8_t*>(audioPayload.data()) + audioPayload.size());
    CHECK(info.embeddedAudioBytes == expectedBytes);
}

TEST_CASE("GP recording: fallbacks for single Asset, direct EmbeddedFilePath, Content prefix, and "
          "ChannelStrip",
          "[io][gp_recording]") {
    const std::string gpifSingleAsset = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack>
    <Name>Fallback Track</Name>
    <PlaybackState>Mute</PlaybackState>
    <Enabled>false</Enabled>
    <ChannelStrip>
      <Parameters>0 0 0 0 0 0 0 0 0 0 0 0.5 3.5</Parameters>
    </ChannelStrip>
  </BackingTrack>
  <Assets>
    <Asset id="7">
      <EmbeddedFilePath>Assets/fallback.ogg</EmbeddedFilePath>
      <OriginalFileSha1>deadbeef</OriginalFileSha1>
    </Asset>
  </Assets>
</GPIF>)";

    const auto zipSingle = makeGpZip({
        {"Content/score.gpif", gpifSingleAsset},
        {"Content/Assets/fallback.ogg", "OGGDATA"},
    });
    const auto resSingle = importGpRecording(zipSingle);
    REQUIRE(resSingle.has_value());
    REQUIRE(resSingle->has_value());
    CHECK((*resSingle)->muted);
    CHECK_FALSE((*resSingle)->solo);
    CHECK_FALSE((*resSingle)->enabled);
    CHECK((*resSingle)->volume == Approx(2.0));
    CHECK((*resSingle)->originalFileSha1 == "deadbeef");
    CHECK((*resSingle)->embeddedArchivePath == "Content/Assets/fallback.ogg");
    CHECK((*resSingle)->suggestedFilename == "fallback.ogg");
    CHECK((*resSingle)->embeddedAudioBytes ==
          std::vector<std::uint8_t>{'O', 'G', 'G', 'D', 'A', 'T', 'A'});

    const std::string gpifDirect = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack>
    <Name>Direct Track</Name>
    <EmbeddedFilePath>Assets/direct.mp3</EmbeddedFilePath>
    <ChannelStrip>
      <Parameters>0 0 0 0 0 0 0 0 0 0 0 0.5 -1.0</Parameters>
    </ChannelStrip>
  </BackingTrack>
</GPIF>)";
    const auto zipDirect = makeGpZip({
        {"Content/score.gpif", gpifDirect},
        {"Assets/direct.mp3", "MP3"},
    });
    const auto resDirect = importGpRecording(zipDirect);
    REQUIRE(resDirect.has_value());
    REQUIRE(resDirect->has_value());
    CHECK((*resDirect)->volume == Approx(0.0));
    CHECK((*resDirect)->embeddedArchivePath == "Assets/direct.mp3");
    CHECK((*resDirect)->suggestedFilename == "direct.mp3");
    CHECK((*resDirect)->embeddedAudioBytes == std::vector<std::uint8_t>{'M', 'P', '3'});

    const std::string gpifInvalidVol = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack>
    <Name>Default Vol</Name>
    <PlaybackState>Default</PlaybackState>
    <ChannelStrip>
      <Parameters>0.1 0.2</Parameters>
    </ChannelStrip>
  </BackingTrack>
</GPIF>)";
    const auto resDefaultVol = importGpRecordingFromGpif(gpifInvalidVol);
    REQUIRE(resDefaultVol.has_value());
    REQUIRE(resDefaultVol->has_value());
    CHECK_FALSE((*resDefaultVol)->muted);
    CHECK_FALSE((*resDefaultVol)->solo);
    CHECK((*resDefaultVol)->volume == Approx(0.8));

    const std::string gpifNanVol = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack>
    <Name>NaN Vol</Name>
    <ChannelStrip>
      <Parameters>0 0 0 0 0 0 0 0 0 0 0 0.5 NaN</Parameters>
    </ChannelStrip>
  </BackingTrack>
</GPIF>)";
    const auto resNanVol = importGpRecordingFromGpif(gpifNanVol);
    REQUIRE(resNanVol.has_value());
    REQUIRE(resNanVol->has_value());
    CHECK((*resNanVol)->volume == Approx(0.8));
    CHECK_FALSE((*resNanVol)->warnings.empty());

    const std::string gpifAutoVol = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack>
    <Name>Auto Vol</Name>
    <ChannelStrip>
      <Parameters>0 0 0 0 0 0 0 0 0 0 0 0.5 0.4</Parameters>
      <Automations>
        <Automation>
          <Type>DSPParam_12</Type>
          <Bar>0</Bar>
          <Position>0</Position>
          <Value>1.65</Value>
        </Automation>
      </Automations>
    </ChannelStrip>
  </BackingTrack>
</GPIF>)";
    const auto resAutoVol = importGpRecordingFromGpif(gpifAutoVol);
    REQUIRE(resAutoVol.has_value());
    REQUIRE(resAutoVol->has_value());
    CHECK((*resAutoVol)->volume == Approx(1.65));
}

TEST_CASE("GP recording: metadata-only mode avoids inflating audio asset bytes",
          "[io][gp_recording]") {
    const std::string bigAudio(2048, 'A');
    const std::string gpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack>
    <Name>Metadata Only</Name>
    <AssetId>0</AssetId>
  </BackingTrack>
  <Assets>
    <Asset id="0">
      <EmbeddedFileStoredPath>Content/Assets/big.flac</EmbeddedFileStoredPath>
    </Asset>
  </Assets>
  <MasterTrack>
    <Automations>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>2</Bar>
        <Value><FrameOffset>88200</FrameOffset></Value>
      </Automation>
    </Automations>
  </MasterTrack>
</GPIF>)";

    const auto gpBytes = makeGpZip({
        {"Content/score.gpif", gpif},
        {"Content/Assets/big.flac", bigAudio},
    });

    GpRecordingOptions metadataOnly;
    metadataOnly.loadEmbeddedAudio = false;
    metadataOnly.maxAssetBytes = 64; // smaller than bigAudio; must NOT fail when not inflating
    const auto metaResult = importGpRecording(gpBytes, metadataOnly);
    REQUIRE(metaResult.has_value());
    REQUIRE(metaResult->has_value());
    CHECK((*metaResult)->name == "Metadata Only");
    CHECK((*metaResult)->embeddedArchivePath == "Content/Assets/big.flac");
    CHECK((*metaResult)->suggestedFilename == "big.flac");
    CHECK((*metaResult)->embeddedAudioBytes.empty());
    REQUIRE((*metaResult)->syncPoints.size() == 1);
    CHECK((*metaResult)->syncPoints[0].recordingSeconds == Approx(2.0));

    GpRecordingOptions loadAudio = metadataOnly;
    loadAudio.loadEmbeddedAudio = true;
    const auto boundedFail = importGpRecording(gpBytes, loadAudio);
    REQUIRE_FALSE(boundedFail.has_value());
    CHECK(boundedFail.error().message.contains("64"));
}

TEST_CASE("GP recording: SyncPoint sorting, deduplication, and invalid/negative filtering",
          "[io][gp_recording]") {
    const std::string gpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack><Name>Sync</Name><FramePadding>48000</FramePadding></BackingTrack>
  <MasterTrack>
    <Automations>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>2</Bar>
        <Position>0.5</Position>
        <Value><BarOccurrence>0</BarOccurrence><Seconds>10.0</Seconds></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>0</Bar>
        <Position>0.0</Position>
        <Value><BarOccurrence>0</BarOccurrence><FrameOffset>48000</FrameOffset></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>2</Bar>
        <Position>0.5</Position>
        <Value><BarOccurrence>0</BarOccurrence><Seconds>12.5</Seconds><ModifiedTempo>-5</ModifiedTempo><OriginalTempo>NaN</OriginalTempo></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>2</Bar>
        <Position>0.5</Position>
        <Value><BarOccurrence>1</BarOccurrence><Seconds>45.0</Seconds></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>1</Bar>
        <Position>0.0</Position>
        <Value><Seconds>-1.0</Seconds></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>1</Bar>
        <Position>0.0</Position>
        <Value><FrameOffset>NaN</FrameOffset></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>1</Bar>
        <Position>0.0</Position>
        <Value><MillisecondOffset>Infinity</MillisecondOffset></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>-1</Bar>
        <Value><Seconds>2.0</Seconds></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>1</Bar>
        <Position>1.0</Position>
        <Value><Seconds>3.0</Seconds></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>1</Bar>
        <Position>-0.25</Position>
        <Value><Seconds>3.0</Seconds></Value>
      </Automation>
    </Automations>
  </MasterTrack>
</GPIF>)";

    const auto result = importGpRecordingFromGpif(gpif, 48000.0);
    REQUIRE(result.has_value());
    REQUIRE(result->has_value());
    const GpRecordingInfo& info = **result;
    CHECK(info.framePaddingSeconds == Approx(1.0));
    CHECK_FALSE(info.warnings.empty());

    REQUIRE(info.syncPoints.size() == 3);
    CHECK(info.syncPoints[0] == RecordingSyncAnchor{.measure = 0, .recordingSeconds = 1.0});
    CHECK(info.syncPoints[1].measure == 2);
    CHECK(info.syncPoints[1].position == Approx(0.5));
    CHECK(info.syncPoints[1].occurrence == 0);
    CHECK(info.syncPoints[1].recordingSeconds == Approx(12.5));

    CHECK(info.syncPoints[2].measure == 2);
    CHECK(info.syncPoints[2].position == Approx(0.5));
    CHECK(info.syncPoints[2].occurrence == 1);
    CHECK(info.syncPoints[2].recordingSeconds == Approx(45.0));

    CHECK_FALSE(importGpRecordingFromGpif(gpif, 0.0).has_value());
    CHECK_FALSE(importGpRecordingFromGpif(gpif, -44100.0).has_value());
    CHECK_FALSE(
        importGpRecordingFromGpif(gpif, std::numeric_limits<double>::quiet_NaN()).has_value());
}

TEST_CASE("GP recording: pins for a song keep their occurrence and place, inside the song",
          "[io][gp_recording]") {
    GpRecordingInfo info;
    info.framePaddingSeconds = 0.75;
    CHECK(gpSyncPoints(info, 2) ==
          std::vector<RecordingSyncAnchor>{{.measure = 0, .recordingSeconds = 0.75}});
    info.framePaddingSeconds = -0.75;
    CHECK(gpSyncPoints(info, 2).empty());

    info.syncPoints = {
        {.measure = 0, .recordingSeconds = 1.0, .position = 0.5},
        {.measure = 0, .recordingSeconds = 5.0, .occurrence = 1},
        {.measure = 2, .recordingSeconds = 9.0},
        {.measure = 2, .recordingSeconds = 9.5, .position = 0.5},
        {.measure = 3, .recordingSeconds = 12.0},
    };
    CHECK(gpSyncPoints(info, 2) ==
          std::vector<RecordingSyncAnchor>(info.syncPoints.begin(), info.syncPoints.begin() + 3));
}

TEST_CASE(
    "GP recording: SEC-5 filename sanitization, traversal rejection, and atomic write containment",
    "[io][gp_recording][security]") {
    CHECK(sanitizeRecordingFilename("../../etc/passwd.mp3") == "passwd.mp3");
    const std::string nulWin = sanitizeRecordingFilename(R"(C:\evil\NUL.wav)");
    CHECK(nulWin != "NUL.wav");
    CHECK(nulWin.ends_with(".wav"));
    CHECK(nulWin.find('\\') == std::string::npos);
    CHECK(nulWin.find(':') == std::string::npos);

    CHECK(sanitizeRecordingFilename("CON") != "CON");
    CHECK(sanitizeRecordingFilename("prn.mp3") != "prn.mp3");
    CHECK(sanitizeRecordingFilename("aux .flac").ends_with(".flac"));
    CHECK(sanitizeRecordingFilename("COM1.ogg") != "COM1.ogg");
    CHECK(sanitizeRecordingFilename("LPT9") != "LPT9");

    CHECK(sanitizeRecordingFilename("") == "recording.audio");
    CHECK(sanitizeRecordingFilename("   ") == "recording.audio");
    CHECK(sanitizeRecordingFilename(".") == "recording.audio");
    CHECK(sanitizeRecordingFilename("..") == "recording.audio");
    CHECK(sanitizeRecordingFilename("../..") == "recording.audio");
    CHECK(sanitizeRecordingFilename("/") == "recording.audio");
    CHECK(sanitizeRecordingFilename(R"(\)") == "recording.audio");
    CHECK(sanitizeRecordingFilename(".mp3") == "recording.audio");
    CHECK(sanitizeRecordingFilename("path/to/dir/") == "recording.audio");

    const std::string withNul("track\0name.wav", 14);
    CHECK(sanitizeRecordingFilename(withNul) == "trackname.wav");
    CHECK(sanitizeRecordingFilename("/leading/slash/solo.ogg") == "solo.ogg");
    CHECK(sanitizeRecordingFilename("C:NUL.wav") != "NUL.wav");
    CHECK(sanitizeRecordingFilename("C:NUL.wav").ends_with(".wav"));
    CHECK(sanitizeRecordingFilename("a<b>c:d\"e|f?g*h.mp3") == "a_b_c_d_e_f_g_h.mp3");
    CHECK(sanitizeRecordingFilename("song.wav...") == "song.wav");
    CHECK_FALSE(sanitizeRecordingFilename("a..b.mp3").contains(".."));
    CHECK(sanitizeRecordingFilename(std::string("\xFF\xFE.wav")) == "__.wav");
    const std::string longName = std::string(300, 'x') + ".flac";
    const std::string truncated = sanitizeRecordingFilename(longName);
    CHECK(truncated.size() <= 200);
    CHECK(truncated.ends_with(".flac"));

    // Archive entry traversal must be rejected, never escaping or reading score.gpif as audio.
    const std::string traversalGpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack>
    <Name>Traversal</Name>
    <OriginalFilePath>../../etc/passwd.mp3</OriginalFilePath>
    <EmbeddedFilePath>../Content/score.gpif</EmbeddedFilePath>
  </BackingTrack>
</GPIF>)";
    const auto traversalZip = makeGpZip({
        {"Content/score.gpif", traversalGpif},
        {"../../etc/passwd.mp3", "BAD"},
    });
    const auto traversalRes = importGpRecording(traversalZip);
    REQUIRE(traversalRes.has_value());
    REQUIRE(traversalRes->has_value());
    CHECK((*traversalRes)->embeddedArchivePath.empty());
    CHECK((*traversalRes)->embeddedAudioBytes.empty());
    CHECK((*traversalRes)->suggestedFilename == "passwd.mp3");
    CHECK_FALSE((*traversalRes)->warnings.empty());

    // writeGpRecordingAudioFile writes strictly inside target directory.
    const auto rootDir = ghostnote::testing::temporaryPath("ghostnote-gp-rec-out");
    const ghostnote::testing::RemovedAfter cleanup(rootDir);
    std::filesystem::remove_all(rootDir);
    const auto subDir = rootDir / "nested";
    std::filesystem::create_directories(subDir);

    GpRecordingInfo hostile;
    hostile.suggestedFilename = "../../escape.wav";
    hostile.embeddedAudioBytes = {'W', 'A', 'V', 'E'};
    const auto written = writeGpRecordingAudioFile(hostile, subDir);
    REQUIRE(written.has_value());
    CHECK(written->parent_path() == subDir);
    CHECK(written->filename() == "escape.wav");
    CHECK_FALSE(std::filesystem::exists(rootDir / "escape.wav"));

    const auto readBack = detail::readFile(*written);
    REQUIRE(readBack.has_value());
    CHECK(*readBack == hostile.embeddedAudioBytes);

    // Invalid write inputs fail cleanly with FormatError.
    GpRecordingInfo emptyAudio = hostile;
    emptyAudio.embeddedAudioBytes.clear();
    CHECK_FALSE(writeGpRecordingAudioFile(emptyAudio, subDir).has_value());
    CHECK_FALSE(writeGpRecordingAudioFile(hostile, std::filesystem::path{}).has_value());
    CHECK_FALSE(writeGpRecordingAudioFile(hostile, rootDir / "missing-dir").has_value());
    CHECK_FALSE(writeGpRecordingAudioFile(hostile, *written).has_value()); // regular file as dir

    std::filesystem::create_directories(subDir / "collision");
    GpRecordingInfo dirCollision;
    dirCollision.suggestedFilename = "collision";
    dirCollision.embeddedAudioBytes = {'A'};
    CHECK_FALSE(writeGpRecordingAudioFile(dirCollision, subDir).has_value());
}

TEST_CASE("GP recording: enforces budgets, forged sizes, corrupt archives, and damaged XML",
          "[io][gp_recording][security]") {
    const std::string gpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack><Name>Bounded</Name><AssetId>0</AssetId></BackingTrack>
  <Assets>
    <Asset id="0"><EmbeddedFileStoredPath>Content/Assets/clip.wav</EmbeddedFileStoredPath></Asset>
  </Assets>
</GPIF>)";
    const std::string payload(512, 'Z');
    std::vector<std::uint8_t> forged = makeGpZip({
        {"Content/score.gpif", gpif},
        {"Content/Assets/clip.wav", payload},
    });
    forgeZipDeclaredSize(forged, "Content/Assets/clip.wav", 400U << 20U);

    // Forged header size must not fail when actual inflated bytes stay within limits.
    const auto okForged = importGpRecording(forged);
    REQUIRE(okForged.has_value());
    REQUIRE(okForged->has_value());
    CHECK((*okForged)->embeddedAudioBytes.size() == payload.size());

    // Archive cumulative budget exceeded across score.gpif + asset fails cleanly.
    GpRecordingOptions smallArchive;
    smallArchive.maxAssetBytes = 4096;
    smallArchive.maxArchiveBytes = gpif.size() + 64;
    CHECK_FALSE(importGpRecording(forged, smallArchive).has_value());

    // Damaged ZIP, non-ZIP, missing Content/score.gpif, malformed XML, missing <GPIF>.
    CHECK_FALSE(importGpRecording({}).has_value());
    const std::vector<std::uint8_t> notZip{'N', 'O', 'P', 'E'};
    CHECK_FALSE(importGpRecording(notZip).has_value());
    const std::vector<std::uint8_t> corruptZip{'P', 'K', 3, 4, 0, 1, 2, 3};
    CHECK_FALSE(importGpRecording(corruptZip).has_value());
    CHECK_FALSE(importGpRecording(makeGpZip({{"other.txt", "hello"}})).has_value());
    CHECK_FALSE(
        importGpRecording(makeGpZip({{"Content/score.gpif", "<GPIF><unclosed"}})).has_value());
    CHECK_FALSE(importGpRecording(makeGpZip({{"Content/score.gpif", "<Score/>"}})).has_value());
    CHECK_FALSE(importGpRecordingFromGpif("<GPIF><broken").has_value());
    CHECK_FALSE(importGpRecordingFromGpif("<Other/>").has_value());
}

TEST_CASE("GP recording: file import and atomic write roundtrip including UTF-8 path",
          "[io][gp_recording]") {
    const auto dir = ghostnote::testing::temporaryPath("ghostnote-gp-roundtrip");
    const ghostnote::testing::RemovedAfter cleanup(dir);
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    const std::string audio = binarySamplePayload();
    const std::string gpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <BackingTrack>
    <Name>Roundtrip</Name>
    <OriginalFilePath>tracks/take-canción.wav</OriginalFilePath>
    <AssetId>1</AssetId>
  </BackingTrack>
  <Assets>
    <Asset id="1">
      <EmbeddedFileStoredPath>Content/Assets/take.wav</EmbeddedFileStoredPath>
    </Asset>
  </Assets>
  <MasterTrack>
    <Automations>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>0</Bar>
        <Value><FrameOffset>4410</FrameOffset></Value>
      </Automation>
    </Automations>
  </MasterTrack>
</GPIF>)";

    const auto gpBytes = makeGpZip({
        {"Content/score.gpif", gpif},
        {"Content/Assets/take.wav", audio},
    });
    const std::filesystem::path gpFile = dir / std::filesystem::path(u8"backing-canción.gp");
    detail::writeFileAtomically(
        gpFile, std::string_view(reinterpret_cast<const char*>(gpBytes.data()), gpBytes.size()));

    const auto imported = importGpRecordingFile(gpFile);
    REQUIRE(imported.has_value());
    REQUIRE(imported->has_value());
    CHECK((*imported)->syncPoints.size() == 1);
    CHECK((*imported)->syncPoints[0].recordingSeconds == Approx(0.1));

    const auto outDir = dir / "extracted";
    std::filesystem::create_directories(outDir);
    const auto written = writeGpRecordingAudioFile(**imported, outDir);
    REQUIRE(written.has_value());

    const auto diskBytes = detail::readFile(*written);
    REQUIRE(diskBytes.has_value());
    CHECK(*diskBytes == (*imported)->embeddedAudioBytes);
}
