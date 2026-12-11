// SPDX-License-Identifier: AGPL-3.0-or-later
// Files named with letters outside the system's code page (ADR-0391): an SFZ
// instrument loads, a recording's peaks are written and read, and a failure
// names the file in UTF-8 rather than throwing while it builds its message.

#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

using ghostnote::audio::AudioSink;
using ghostnote::audio::ExportFile;
using ghostnote::audio::ExportProgress;
using ghostnote::audio::RecordingPeaks;
using ghostnote::audio::Sequence;
using ghostnote::audio::SfzBank;
using ghostnote::audio::SinkMaker;
using ghostnote::audio::WavEncoding;
using ghostnote::audio::WavFileWriter;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;

namespace {

// UTF-8 bytes of `name`, as messages carry it.
std::string text(std::u8string_view name) {
    return {reinterpret_cast<const char*>(name.data()), name.size()};
}

// A folder of this process's own, named outside every ANSI code page, gone
// when the tests end (CONTRIBUTING, rule 5).
std::filesystem::path folder(std::u8string_view name) {
    static const std::filesystem::path in =
        ghostnote::testing::temporaryPath("ghostnote-audio-file-names");
    static const ghostnote::testing::RemovedAfter removed(in);
    auto path = in / name;
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

void writeSine(const std::filesystem::path& path) {
    constexpr std::uint32_t kRate = 44100;
    std::vector<float> samples(kRate / 4);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(
            0.5 * std::sin(2.0 * std::numbers::pi * 220.0 * static_cast<double>(i) / kRate));
    }
    REQUIRE(ghostnote::audio::writeWavPcm16(path, samples, {.sampleRate = kRate, .channels = 1}));
}

} // namespace

TEST_CASE("audio file names: an SFZ instrument named outside the code page loads",
          "[audio][sfz][files]") {
    const auto where = folder(u8"ギター");
    writeSine(where / u8"ラ.wav");
    {
        std::ofstream out(where / u8"ギター.sfz", std::ios::binary);
        out << text(u8"<region> sample=ラ.wav pitch_keycenter=57\n");
    }
    const auto bank = SfzBank::open(where / u8"ギター.sfz");
    REQUIRE(bank.has_value());
    CHECK((*bank)->name() == text(u8"ギター"));
    CHECK((*bank)->sampleCount() == 1);
}

TEST_CASE("audio file names: a recording's peaks are written and read under any name",
          "[audio][recording][files]") {
    const auto where = folder(u8"録音");
    const std::filesystem::path path = where / u8"canción-🎸.gnpk";
    const RecordingPeaks peaks{.sampleRate = 48000,
                               .framesPerBucket = 256,
                               .totalFrames = 512,
                               .sha256 = {},
                               .buckets = {{.low = -3, .high = 4}, {.low = -1, .high = 2}}};
    REQUIRE(ghostnote::audio::writeRecordingPeaks(path, peaks));
    const auto read = ghostnote::audio::readRecordingPeaks(path);
    REQUIRE(read.has_value());
    CHECK(*read == peaks);
    // Nothing is left beside it.
    CHECK(std::distance(std::filesystem::directory_iterator(where),
                        std::filesystem::directory_iterator()) == 1);

    const auto missing = ghostnote::audio::readRecordingPeaks(where / u8"ない.gnpk");
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().find(text(u8"ない.gnpk")) != std::string::npos);
}

TEST_CASE("audio file names: a file that cannot be read or written is named in UTF-8",
          "[audio][files]") {
    const auto where = folder(u8"エラー");
    const std::filesystem::path nowhere = where / u8"ない" / u8"曲.wav";
    const std::string name = text(u8"曲.wav");

    const std::vector<float> silence(64, 0.0F);
    const auto wav = ghostnote::audio::writeWavPcm16(nowhere, silence, {.sampleRate = 48000});
    REQUIRE_FALSE(wav.has_value());
    CHECK(wav.error().find(name) != std::string::npos);

    const auto recording = ghostnote::audio::readRecording(nowhere);
    REQUIRE_FALSE(recording.has_value());
    CHECK(recording.error().find(name) != std::string::npos);

    const auto hashed = ghostnote::audio::recordingFileSha256(nowhere);
    REQUIRE_FALSE(hashed.has_value());
    CHECK(hashed.error().find(name) != std::string::npos);
}

TEST_CASE("audio file names: an export that cannot publish its file names it in UTF-8",
          "[audio][export][files]") {
    Song song;
    song.addTrack(Track(
        "Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted, .midiProgram = 25},
        {Staff{}}));
    song.appendMeasures(1);
    const Sequence sequence(song);
    const auto where = folder(u8"書き出し");
    // A folder where the file should go: the rename over it fails.
    const std::filesystem::path target = where / u8"曲.wav";
    std::filesystem::create_directories(target / u8"中");
    std::vector<ExportFile> files{ExportFile{.path = target}};
    const SinkMaker floats =
        [](const std::filesystem::path& path,
           std::uint64_t frames) -> std::expected<std::unique_ptr<AudioSink>, std::string> {
        auto writer = WavFileWriter::create(
            path, {.sampleRate = 48000, .channels = 2, .encoding = WavEncoding::Float32}, frames);
        if (!writer) {
            return std::unexpected(writer.error());
        }
        return std::make_unique<WavFileWriter>(std::move(*writer));
    };
    ExportProgress progress;
    const auto written = ghostnote::audio::exportAudio(song, sequence, {.sampleRate = 48000.0}, {},
                                                       files, floats, progress);
    REQUIRE_FALSE(written.has_value());
    INFO(written.error());
    CHECK(written.error().starts_with("cannot write "));
    CHECK(written.error().find(text(u8"曲.wav")) != std::string::npos);
    CHECK(std::filesystem::is_directory(target));
}
