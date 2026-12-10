// SPDX-License-Identifier: AGPL-3.0-or-later
// One export request (ADR-0401): the format chosen from the file's name or
// the request, the range from measures or a loop's name, and a refusal, not
// the whole song, for a loop the song does not have.
#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/export_request.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ghostnote;
using audio::ExportFailure;

namespace {

core::Song band(std::size_t measures) {
    core::Song song;
    song.addTrack(core::Track("Guitar",
                              core::Instrument{.name = "Guitar",
                                               .kind = core::InstrumentKind::Fretted,
                                               .midiProgram = 25},
                              {core::Staff{}}));
    song.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        core::Beat beat{.duration = core::Duration(core::NoteValue::Whole)};
        beat.notes.push_back(core::Note{.pitch = core::Pitch::fromMidi(52)});
        song.track(0).staff(0).measure(m).voices.at(0).beats = {beat};
    }
    if (measures >= 4) {
        song.setLoops(
            {{.name = "Intro", .first = 0, .last = 0}, {.name = "Last", .first = 2, .last = 3}});
    }
    return song;
}

std::filesystem::path folder() {
    static const std::filesystem::path in = ghostnote::testing::temporaryPath("ghostnote-request");
    static const ghostnote::testing::RemovedAfter removed(in);
    std::filesystem::create_directories(in);
    return in;
}

audio::ExportRequest requestTo(const char* file) {
    return {.out = folder() / file, .sampleRate = 44100, .tail = 0.0};
}

} // namespace

TEST_CASE("audio.export_request: a loop the song has not is refused and writes nothing") {
    const core::Song song = band(4);
    audio::ExportRequest request = requestTo("missing-loop.wav");
    request.range = audio::LoopNamed{"Coda"};
    std::filesystem::remove(request.out);
    audio::ExportProgress progress;
    const auto result = audio::runExport(song, request, progress);
    REQUIRE_FALSE(result);
    CHECK(result.error().kind == ExportFailure::Kind::UnknownLoop);
    CHECK(result.error().subject == "Coda");
    CHECK(result.error().message == "the song has no loop named \"Coda\"");
    CHECK(result.error().valid == std::vector<std::string>{"Intro", "Last"});
    CHECK_FALSE(std::filesystem::exists(request.out));
}

TEST_CASE("audio.export_request: a named loop is the seconds its measures play") {
    const core::Song song = band(4);
    const audio::Sequence sequence(song);
    const auto passage = sequence.passage(2, 3);
    REQUIRE(passage);
    audio::ExportRequest request = requestTo("named-loop.wav");
    request.range = audio::LoopNamed{"Last"};
    audio::ExportProgress progress;
    const auto result = audio::runExport(song, request, progress);
    REQUIRE(result);
    CHECK(result->report.whole);
    CHECK(result->range == passage);
    REQUIRE(result->files.size() == 1);
    CHECK(result->files.front().rendered.frames ==
          static_cast<std::int64_t>(std::llround((passage->second - passage->first) * 44100.0)));
    CHECK(std::filesystem::exists(request.out));
}

TEST_CASE("audio.export_request: measures that are not in the song are never played") {
    const core::Song song = band(4);
    audio::ExportRequest request = requestTo("never.wav");
    request.range = audio::WrittenMeasures{3, 9};
    audio::ExportProgress progress;
    const auto result = audio::runExport(song, request, progress);
    REQUIRE_FALSE(result);
    CHECK(result.error().kind == ExportFailure::Kind::NeverPlayed);
    CHECK(result.error().message == "measures 4 to 10 are never played");
}

TEST_CASE("audio.export_request: the format is the file's name or the request's") {
    using audio::AudioFileFormat;
    using audio::chooseFormat;
    const auto named = [](const char* file, std::string_view format, bool nameDecides) {
        return chooseFormat(file, format, nameDecides);
    };
    // Nothing asked: the name says it, 16 bits for WAV and FLAC, WAV for any other.
    CHECK(named("a.wav", "", false)->name == "wav16");
    CHECK(named("a.FLAC", "", false)->name == "flac16");
    CHECK(named("a.mp3", "", false)->name == "mp3");
    CHECK(named("a.ogg", "", false)->name == "ogg");
    CHECK(named("a.xyz", "", false)->name == "wav16");
    CHECK(named("", "", false)->name == "wav16");
    // The bits asked for, in the format the name says, or in none.
    CHECK(named("a.flac", "flac24", false)->encoding == audio::WavEncoding::Pcm24);
    CHECK(named("a.wav", "wav32f", false)->encoding == audio::WavEncoding::Float32);
    CHECK(named("", "flac24", false)->file == AudioFileFormat::Flac);
    CHECK(named("a.ogg", "ogg", false)->lossy);

    // Another format than the name's: refused as the command line gives it,
    // the name's as the window's remembered choice is.
    const auto refused = named("a.wav", "mp3", false);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().kind == ExportFailure::Kind::FormatConflict);
    CHECK(refused.error().message == "format mp3 does not write .wav files: name the file .mp3");
    const auto decided = named("a.wav", "mp3", true);
    REQUIRE(decided);
    CHECK(decided->name == "wav16");
    CHECK(named("a.flac", "wav24", true)->name == "flac16");

    CHECK(audio::formatSuffix("flac24") == "flac");
    CHECK(audio::formatSuffix("wav32f") == "wav");
    CHECK(audio::formatSuffix("ogg") == "ogg");
    CHECK(audio::formatSuffix("") == "wav");
}

TEST_CASE("audio.export_request: a quality for a format without one is refused only on the "
          "command line") {
    const core::Song song = band(1);
    audio::ExportRequest request = requestTo("quality.flac");
    request.quality = 0.5;
    request.strict = true;
    audio::ExportProgress progress;
    const auto refused = audio::runExport(song, request, progress);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().kind == ExportFailure::Kind::QualityUnused);

    request.strict = false;
    audio::ExportProgress again;
    const auto written = audio::runExport(song, request, again);
    REQUIRE(written);
    CHECK(written->format.name == "flac16");
    CHECK(std::filesystem::exists(request.out));
}
