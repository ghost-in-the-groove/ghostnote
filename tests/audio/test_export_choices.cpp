// SPDX-License-Identifier: AGPL-3.0-or-later
// What an export may choose (ADR-0252): with or without the master's chain,
// normalised to a peak or a loudness without a second render, stems that
// keep the mix's balance, and files that appear only once they are whole.
#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using ghostnote::audio::AudioSink;
using ghostnote::audio::exportAudio;
using ghostnote::audio::ExportFile;
using ghostnote::audio::exportFiles;
using ghostnote::audio::ExportProgress;
using ghostnote::audio::ExportReport;
using ghostnote::audio::LoudnessMeter;
using ghostnote::audio::Normalisation;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::readWav;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::audio::SinkMaker;
using ghostnote::audio::WavEncoding;
using ghostnote::audio::WavFileWriter;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;

namespace {

constexpr double kRate = 48000.0;

Track track(const char* name, InstrumentKind kind, int program) {
    return Track(name, Instrument{.name = name, .kind = kind, .midiProgram = program}, {Staff{}});
}

Beat beat(NoteValue value, std::vector<int> keys, Dynamic dynamic) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        Note note{.pitch = Pitch::fromMidi(key)};
        note.effects.dynamic = dynamic;
        result.notes.push_back(note);
    }
    return result;
}

// Guitar, bass and drums over `measures` measures of 4/4 at quarter = 120,
// played at `dynamic`: softly, the mix stays below the limiter's knee.
Song band(std::size_t measures, Dynamic dynamic) {
    Song s;
    s.addTrack(track("Guitar", InstrumentKind::Fretted, 25));
    s.addTrack(track("Bass", InstrumentKind::Fretted, 33));
    s.addTrack(track("Drums", InstrumentKind::Percussion, 0));
    s.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        auto& guitar = s.track(0).staff(0).measure(m).voices.at(0).beats;
        guitar = {beat(NoteValue::Quarter, {40, 47, 52, 55, 59, 64}, dynamic),
                  beat(NoteValue::Quarter, {45, 52, 57, 61, 64}, dynamic),
                  beat(NoteValue::Half, {43, 47, 50, 55, 59, 67}, dynamic)};
        s.track(1).staff(0).measure(m).voices.at(0).beats = {beat(NoteValue::Half, {28}, dynamic),
                                                             beat(NoteValue::Half, {33}, dynamic)};
        s.track(2).staff(0).measure(m).voices.at(0).beats = {
            beat(NoteValue::Quarter, {36, 42, 49}, dynamic),
            beat(NoteValue::Quarter, {42}, dynamic), beat(NoteValue::Quarter, {38, 42}, dynamic),
            beat(NoteValue::Quarter, {42}, dynamic)};
    }
    return s;
}

// A folder of this test's own, emptied first, in one of this process's gone
// when the tests end (CONTRIBUTING, rule 5).
std::filesystem::path folder(const char* name) {
    static const std::filesystem::path in =
        ghostnote::testing::temporaryPath("ghostnote-export-choices");
    static const ghostnote::testing::RemovedAfter removed(in);
    auto path = in / name;
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

// Test the file-name component, independently of Windows' legacy full-path limit.
std::filesystem::path longPathsFolder(const char* name) {
    auto path = folder(name);
#if defined(_WIN32)
    path = std::filesystem::path(L"\\\\?\\" + path.native());
#endif
    return path;
}

std::vector<std::string> namesIn(const std::filesystem::path& path) {
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(path)) {
        names.push_back(entry.path().filename().string());
    }
    std::ranges::sort(names);
    return names;
}

// Float WAV files, so that what is read back is what was written.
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

class InterruptedSink final : public AudioSink {
public:
    InterruptedSink(std::unique_ptr<AudioSink> sink, ExportProgress* stopAtFinish)
        : sink_(std::move(sink)), stopAtFinish_(stopAtFinish) {}

    std::expected<void, std::string> write(std::span<const float> samples) override {
        if (stopAtFinish_ == nullptr) {
            throw std::runtime_error("encoder write failed");
        }
        return sink_->write(samples);
    }

    std::expected<void, std::string> finish() override {
        stopAtFinish_->requestStop();
        return sink_->finish();
    }

private:
    std::unique_ptr<AudioSink> sink_;
    ExportProgress* stopAtFinish_;
};

SinkMaker interruptedBy(ExportProgress* stopAtFinish) {
    return [stopAtFinish](
               const std::filesystem::path& path,
               std::uint64_t frames) -> std::expected<std::unique_ptr<AudioSink>, std::string> {
        auto sink = floats(path, frames);
        if (!sink) {
            return std::unexpected(sink.error());
        }
        return std::make_unique<InterruptedSink>(std::move(*sink), stopAtFinish);
    };
}

std::vector<float> samplesOf(const std::filesystem::path& path) {
    auto audio = readWav(path);
    REQUIRE(audio.has_value());
    return std::move(audio->samples);
}

float peakOf(std::span<const float> samples) {
    float peak = 0.0f;
    for (const float sample : samples) {
        peak = std::max(peak, std::abs(sample));
    }
    return peak;
}

std::vector<float> renderedInMemory(const Song& s, const RenderOptions& options) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, options);
    return renderer.renderRest();
}

// The song a fourth higher: another song of the same length, other samples.
Song fourthUp(Song song) {
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        for (Beat& b : song.track(0).staff(0).measure(m).voices.at(0).beats) {
            for (Note& n : b.notes) {
                n.pitch = Pitch::fromMidi(n.pitch.midiNumber() + 5);
            }
        }
    }
    return song;
}

} // namespace

TEST_CASE("export choices: without the master's chain the mix is its tracks summed",
          "[audio][export]") {
    // The limiter is linear up to 0.75 and bends above: a loud mix differs
    // there and only there.
    const Song s = band(2, Dynamic::FFF);
    const std::vector<float> limited = renderedInMemory(s, {.sampleRate = kRate});
    const std::vector<float> summed = renderedInMemory(s, {.sampleRate = kRate, .master = false});
    REQUIRE(limited.size() == summed.size());
    REQUIRE(peakOf(summed) > 0.8f);
    CHECK(peakOf(limited) < 1.0f);
    std::size_t bent = 0;
    for (std::size_t i = 0; i < summed.size(); ++i) {
        if (std::abs(summed[i]) <= 0.75f) {
            REQUIRE(limited[i] == summed[i]);
        } else {
            REQUIRE(std::abs(limited[i]) <= std::abs(summed[i]));
            bent += std::abs(limited[i]) < std::abs(summed[i]) ? 1U : 0U;
        }
    }
    CHECK(bent > 0);
}

TEST_CASE("export choices: each file appears under its name once every file is whole",
          "[audio][export]") {
    const Song s = band(2, Dynamic::P);
    const Sequence sequence(s);
    const auto where = folder("names");
    const bool stems = GENERATE(false, true);
    auto files = exportFiles(s, sequence, where / "song.wav", stems);
    CHECK(files.size() == (stems ? 3 : 1));
    // Before the last file is whole, none is there under its name: the sink
    // of each looks for the others as it opens.
    std::size_t opened = 0;
    const SinkMaker looking = [&](const std::filesystem::path& path, std::uint64_t frames) {
        ++opened;
        CHECK(path.extension() == ".part");
        for (const ExportFile& file : files) {
            CHECK_FALSE(std::filesystem::exists(file.path));
        }
        return floats(path, frames);
    };
    ExportProgress progress;
    const auto written =
        exportAudio(s, sequence, {.sampleRate = kRate}, {}, files, looking, progress);
    REQUIRE(written.has_value());
    CHECK(written->whole);
    CHECK(opened == files.size());
    CHECK(progress.done.load() == progress.total.load());
    CHECK(progress.fraction() == 1.0);
    const std::vector<std::string> mix{"song.wav"};
    const std::vector<std::string> each{"song-1-Guitar.wav", "song-2-Bass.wav", "song-3-Drums.wav"};
    CHECK(namesIn(where) == (stems ? each : mix));
    // The mix is what the renderer renders.
    if (!stems) {
        CHECK(samplesOf(where / "song.wav") == renderedInMemory(s, {.sampleRate = kRate}));
    }
    std::filesystem::remove_all(where);
}

TEST_CASE("export choices: failed stem publication restores the previous files",
          "[audio][export]") {
    const Song s = band(1, Dynamic::P);
    const Sequence sequence(s);
    const auto where = folder("rollback");
    auto files = exportFiles(s, sequence, where / "song.wav", true);
    const bool replacing = GENERATE(false, true);
    if (replacing) {
        std::ofstream prior(files[0].path, std::ios::binary);
        prior << "previous";
        REQUIRE(prior.good());
    }
    REQUIRE(std::filesystem::create_directory(files[1].path));
    const auto before = namesIn(where);

    ExportProgress progress;
    const auto written =
        exportAudio(s, sequence, {.sampleRate = kRate}, {}, files, floats, progress);
    REQUIRE_FALSE(written.has_value());
    CHECK(namesIn(where) == before);
    CHECK(std::filesystem::is_directory(files[1].path));
    if (replacing) {
        std::ifstream prior(files[0].path, std::ios::binary);
        std::string contents;
        prior >> contents;
        CHECK(contents == "previous");
    }
}

TEST_CASE("export choices: a throwing encoder leaves the destination available",
          "[audio][export]") {
    const Song s = band(1, Dynamic::P);
    const Sequence sequence(s);
    const auto where = folder("encoder-exception");
    auto files = exportFiles(s, sequence, where / "song.wav", false);
    ExportProgress progress;
    const auto failed = exportAudio(s, sequence, {.sampleRate = kRate}, {}, files,
                                    interruptedBy(nullptr), progress);
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error() == "encoder write failed");
    CHECK(namesIn(where).empty());

    ExportProgress retry;
    const auto written = exportAudio(s, sequence, {.sampleRate = kRate}, {}, files, floats, retry);
    REQUIRE(written.has_value());
    CHECK(written->whole);
    CHECK(namesIn(where) == std::vector<std::string>{"song.wav"});
}

TEST_CASE("export choices: Stop during encoder finish cancels before publication",
          "[audio][export]") {
    const Song s = band(1, Dynamic::P);
    const Sequence sequence(s);
    const auto where = folder("stop-at-finish");
    const auto output = where / "song.wav";
    {
        std::ofstream prior(output, std::ios::binary);
        prior << "previous";
        REQUIRE(prior.good());
    }
    const auto kind = GENERATE(Normalisation::Kind::Off, Normalisation::Kind::Peak);
    auto files = exportFiles(s, sequence, output, false);
    ExportProgress progress;
    const auto written = exportAudio(s, sequence, {.sampleRate = kRate}, {.kind = kind}, files,
                                     interruptedBy(&progress), progress);
    REQUIRE(written.has_value());
    CHECK_FALSE(written->whole);
    CHECK(namesIn(where) == std::vector<std::string>{"song.wav"});
    std::ifstream prior(output, std::ios::binary);
    std::string contents;
    prior >> contents;
    CHECK(contents == "previous");
}

TEST_CASE("export choices: normalised to a peak, the largest sample is the target",
          "[audio][export]") {
    const Song s = band(2, Dynamic::P);
    const Sequence sequence(s);
    const auto where = folder("peak");
    auto files = exportFiles(s, sequence, where / "song.wav", false);
    ExportProgress progress;
    const auto written =
        exportAudio(s, sequence, {.sampleRate = kRate},
                    {.kind = Normalisation::Kind::Peak, .target = -3.0}, files, floats, progress);
    REQUIRE(written.has_value());
    REQUIRE(written->whole);
    // The render scaled, sample by sample, with no second render: the scratch
    // file is gone.
    const std::vector<float> held = renderedInMemory(s, {.sampleRate = kRate});
    const std::vector<float> samples = samplesOf(where / "song.wav");
    REQUIRE(samples.size() == held.size());
    const double gain = files[0].rendered.gain;
    CHECK(gain == Catch::Approx(std::pow(10.0, -3.0 / 20.0) / static_cast<double>(peakOf(held))));
    for (std::size_t i = 0; i < samples.size(); ++i) {
        REQUIRE(samples[i] == static_cast<float>(held[i] * static_cast<float>(gain)));
    }
    CHECK(peakOf(samples) == Catch::Approx(std::pow(10.0, -3.0 / 20.0)).epsilon(1e-6));
    CHECK(files[0].rendered.peak == Catch::Approx(std::pow(10.0, -3.0 / 20.0)).epsilon(1e-6));
    CHECK(progress.done.load() == progress.total.load());
    CHECK(namesIn(where) == std::vector<std::string>{"song.wav"});
    std::filesystem::remove_all(where);
}

TEST_CASE("export choices: normalised to a loudness, the file measures it", "[audio][export]") {
    const Song s = band(4, Dynamic::MF);
    const Sequence sequence(s);
    const auto where = folder("loudness");
    SECTION("the loudness asked for") {
        auto files = exportFiles(s, sequence, where / "song.wav", false);
        ExportProgress progress;
        const auto written =
            exportAudio(s, sequence, {.sampleRate = kRate},
                        {.kind = Normalisation::Kind::Loudness, .target = -30.0, .ceiling = -1.0},
                        files, floats, progress);
        REQUIRE(written.has_value());
        REQUIRE(written->whole);
        LoudnessMeter meter(kRate);
        meter.add(samplesOf(where / "song.wav"));
        CHECK(meter.integrated() == Catch::Approx(-30.0).margin(0.01));
        REQUIRE(files[0].rendered.loudness.has_value());
        CHECK(*files[0].rendered.loudness == Catch::Approx(-30.0).margin(0.01));
        // One file, the mix: the report tells it.
        REQUIRE(written->mix.has_value());
        REQUIRE(written->mix->loudness.has_value());
        CHECK(*written->mix->loudness == Catch::Approx(-30.0).margin(0.01));
    }
    SECTION("louder than the ceiling lets it: as loud as the true peak at -1 dBTP") {
        auto files = exportFiles(s, sequence, where / "song.wav", false);
        ExportProgress progress;
        const auto written =
            exportAudio(s, sequence, {.sampleRate = kRate},
                        {.kind = Normalisation::Kind::Loudness, .target = 0.0, .ceiling = -1.0},
                        files, floats, progress);
        REQUIRE(written.has_value());
        REQUIRE(written->whole);
        // The true peak (ADR-0348), which the samples' peak stays under.
        const std::vector<float> samples = samplesOf(where / "song.wav");
        const double ceiling = std::pow(10.0, -1.0 / 20.0);
        ghostnote::audio::TruePeakMeter truePeak;
        truePeak.add(samples);
        CHECK(static_cast<double>(truePeak.peak()) == Catch::Approx(ceiling).epsilon(1e-5));
        CHECK(static_cast<double>(peakOf(samples)) <= ceiling);
        CHECK(static_cast<double>(files[0].rendered.truePeak) ==
              Catch::Approx(ceiling).epsilon(1e-5));
        REQUIRE(files[0].rendered.loudness.has_value());
        CHECK(*files[0].rendered.loudness < -1.0);
    }
    std::filesystem::remove_all(where);
}

TEST_CASE("export choices: stems normalised take the mix's gain and still sum to it",
          "[audio][export][stems]") {
    // Without the master's chain the stems add up to the mix; scaled by one
    // gain they still do, and the mix they add up to is the mix normalised.
    const Song s = band(2, Dynamic::P);
    const Sequence sequence(s);
    const auto where = folder("stems");
    const RenderOptions options{.sampleRate = kRate, .master = false};
    const Normalisation peak{.kind = Normalisation::Kind::Peak, .target = -1.0};
    auto stems = exportFiles(s, sequence, where / "song.wav", true);
    auto mix = exportFiles(s, sequence, where / "mix.wav", false);
    ExportProgress progress;
    const auto report = exportAudio(s, sequence, options, peak, stems, floats, progress);
    REQUIRE(report.has_value());
    REQUIRE(report->whole);
    // The mix measured as well: four renders and three files written.
    CHECK(progress.total.load() == 7 * stems[0].rendered.frames);
    CHECK(progress.done.load() == progress.total.load());
    ExportProgress mixProgress;
    REQUIRE(exportAudio(s, sequence, options, peak, mix, floats, mixProgress)
                .value_or(ExportReport{})
                .whole);
    // The report tells the mix the stems add up to, not the first stem.
    REQUIRE(report->mix.has_value());
    CHECK(report->mix->frames == mix[0].rendered.frames);
    CHECK(report->mix->peak == Catch::Approx(mix[0].rendered.peak).epsilon(1e-6));
    CHECK(report->mix->rms == Catch::Approx(mix[0].rendered.rms).epsilon(1e-6));
    CHECK(report->mix->gain == Catch::Approx(mix[0].rendered.gain));
    CHECK(report->mix->peak == Catch::Approx(std::pow(10.0, -1.0 / 20.0)).epsilon(1e-6));
    const std::vector<float> normalisedMix = samplesOf(where / "mix.wav");
    std::vector<float> sum(normalisedMix.size(), 0.0f);
    for (const ExportFile& stem : stems) {
        CHECK(stem.rendered.gain == Catch::Approx(mix[0].rendered.gain));
        const std::vector<float> samples = samplesOf(stem.path);
        REQUIRE(samples.size() == sum.size());
        for (std::size_t i = 0; i < sum.size(); ++i) {
            sum[i] += samples[i];
        }
    }
    for (std::size_t i = 0; i < sum.size(); ++i) {
        REQUIRE(sum[i] == Catch::Approx(normalisedMix[i]).margin(1e-5));
    }
    std::filesystem::remove_all(where);
}

TEST_CASE("export choices: stems rendered side by side are those rendered one at a time",
          "[audio][export]") {
    // ADR-0253: each stem renders its own track on one thread, as many at
    // once as there are cores; the files are the same, normalised or not,
    // and the progress adds up to its total.
    const Song s = band(6, Dynamic::FF);
    const Sequence sequence(s);
    const auto normalisation = GENERATE(
        Normalisation{}, Normalisation{.kind = Normalisation::Kind::Loudness, .target = -20.0});
    const auto exported = [&](const char* name, unsigned threads) {
        const auto where = folder(name);
        std::vector<ExportFile> files = exportFiles(s, sequence, where / "song.wav", true);
        ExportProgress progress;
        const auto written =
            exportAudio(s, sequence, {.sampleRate = kRate, .threads = threads, .master = false},
                        normalisation, files, floats, progress);
        REQUIRE(written.has_value());
        REQUIRE(written->whole);
        CHECK(progress.done.load() == progress.total.load());
        CHECK(progress.fraction() == 1.0);
        std::vector<std::vector<float>> samples;
        for (const ExportFile& file : files) {
            samples.push_back(samplesOf(file.path));
        }
        return std::pair{std::move(files), std::move(samples)};
    };
    const auto [oneByOne, oneByOneSamples] = exported("one-by-one", 1);
    const auto [sideBySide, sideBySideSamples] = exported("side-by-side", 0);
    REQUIRE(sideBySide.size() == 3);
    CHECK(sideBySideSamples == oneByOneSamples);
    for (std::size_t i = 0; i < sideBySide.size(); ++i) {
        CHECK(sideBySide[i].rendered.peak == oneByOne[i].rendered.peak);
        CHECK(sideBySide[i].rendered.gain == oneByOne[i].rendered.gain);
        CHECK(sideBySide[i].eventCount == oneByOne[i].eventCount);
        CHECK(sideBySide[i].eventCount > 0);
    }
}

TEST_CASE("export choices: a stop or a failure leaves no file, nor any scratch",
          "[audio][export]") {
    // 80 s, so that the stop comes long before the end.
    const Song s = band(40, Dynamic::P);
    const Sequence sequence(s);
    const auto where = folder("stopped");
    const bool normalised = GENERATE(false, true);
    const Normalisation normalisation =
        normalised ? Normalisation{.kind = Normalisation::Kind::Loudness, .target = -20.0}
                   : Normalisation{};
    SECTION("stopped after its first block") {
        auto files = exportFiles(s, sequence, where / "song.wav", true);
        ExportProgress progress;
        // The stop is heard after the block being rendered.
        std::thread stopper([&progress] {
            while (progress.done.load() == 0) {
                std::this_thread::yield();
            }
            progress.requestStop();
        });
        const auto written =
            exportAudio(s, sequence, {.sampleRate = kRate}, normalisation, files, floats, progress);
        stopper.join();
        REQUIRE(written.has_value());
        CHECK_FALSE(written->whole);
        CHECK(progress.done.load() < progress.total.load());
        CHECK(namesIn(where).empty());
    }
    SECTION("a file that cannot be opened") {
        auto files = exportFiles(s, sequence, where / "song.wav", true);
        ExportProgress progress;
        std::size_t opened = 0;
        const SinkMaker failing =
            [&](const std::filesystem::path& path,
                std::uint64_t frames) -> std::expected<std::unique_ptr<AudioSink>, std::string> {
            if (++opened == 2) {
                return std::unexpected(std::string("no room"));
            }
            return floats(path, frames);
        };
        const auto written = exportAudio(s, sequence, {.sampleRate = kRate}, normalisation, files,
                                         failing, progress);
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error() == "no room");
        CHECK(namesIn(where).empty());
    }
    std::filesystem::remove_all(where);
}

TEST_CASE("export choices: concurrent exports to one destination keep their own temporaries",
          "[audio][export]") {
    const Song first = band(3, Dynamic::FF);
    const Song second = fourthUp(band(3, Dynamic::P));
    const Sequence firstSeq(first);
    const Sequence secondSeq(second);
    const bool normalised = GENERATE(false, true);
    const Normalisation normalisation =
        normalised ? Normalisation{.kind = Normalisation::Kind::Peak, .target = -2.0}
                   : Normalisation{};

    const auto refDir = folder("concurrent-ref");
    auto refFiles = exportFiles(second, secondSeq, refDir / "ref.wav", false);
    ExportProgress refProgress;
    REQUIRE(exportAudio(second, secondSeq, {.sampleRate = kRate}, normalisation, refFiles, floats,
                        refProgress)
                .value_or(ExportReport{})
                .whole);
    const std::vector<float> reference = samplesOf(refDir / "ref.wav");

    const auto where = folder("concurrent");
    const std::filesystem::path destination = where / "song.wav";

    // Both exports meet once their output sinks are open and a first block is
    // written; the first is then cancelled while the second finishes.
    class CoordinatedSink final : public AudioSink {
    public:
        CoordinatedSink(std::unique_ptr<AudioSink> inner, std::function<void()> onBeforeFirstWrite,
                        std::function<void()> onAfterFirstWrite,
                        std::function<void()> onBeforeSecondWrite)
            : inner_(std::move(inner)), onBeforeFirstWrite_(std::move(onBeforeFirstWrite)),
              onAfterFirstWrite_(std::move(onAfterFirstWrite)),
              onBeforeSecondWrite_(std::move(onBeforeSecondWrite)) {}

        std::expected<void, std::string> write(std::span<const float> interleaved) override {
            if (writes_ == 0 && onBeforeFirstWrite_) {
                onBeforeFirstWrite_();
            } else if (writes_ == 1 && onBeforeSecondWrite_) {
                onBeforeSecondWrite_();
            }
            auto result = inner_->write(interleaved);
            if (writes_ == 0 && onAfterFirstWrite_) {
                onAfterFirstWrite_();
            }
            ++writes_;
            return result;
        }

        std::expected<void, std::string> finish() override { return inner_->finish(); }

    private:
        std::unique_ptr<AudioSink> inner_;
        std::function<void()> onBeforeFirstWrite_;
        std::function<void()> onAfterFirstWrite_;
        std::function<void()> onBeforeSecondWrite_;
        std::size_t writes_ = 0;
    };

    std::mutex mutex;
    std::condition_variable cv;
    int opened = 0;
    bool secondWrote = false;
    bool firstDone = false;

    const auto makeCoordinated = [&](bool isFirst, ExportProgress* ownProgress) -> SinkMaker {
        return [&mutex, &cv, &opened, &secondWrote, &firstDone, isFirst, ownProgress](
                   const std::filesystem::path& path,
                   std::uint64_t frames) -> std::expected<std::unique_ptr<AudioSink>, std::string> {
            auto inner = floats(path, frames);
            if (!inner) {
                return std::unexpected(inner.error());
            }
            {
                std::unique_lock lock(mutex);
                ++opened;
                cv.notify_all();
                cv.wait_for(lock, std::chrono::seconds(5), [&] { return opened >= 2; });
            }
            if (isFirst) {
                return std::make_unique<CoordinatedSink>(
                    std::move(*inner),
                    [&mutex, &cv, &secondWrote, ownProgress] {
                        std::unique_lock lock(mutex);
                        cv.wait_for(lock, std::chrono::seconds(5), [&] { return secondWrote; });
                        ownProgress->requestStop();
                    },
                    nullptr, nullptr);
            }
            return std::make_unique<CoordinatedSink>(
                std::move(*inner), nullptr,
                [&mutex, &cv, &secondWrote] {
                    const std::scoped_lock lock(mutex);
                    secondWrote = true;
                    cv.notify_all();
                },
                [&mutex, &cv, &firstDone] {
                    std::unique_lock lock(mutex);
                    cv.wait_for(lock, std::chrono::seconds(5), [&] { return firstDone; });
                });
        };
    };

    auto firstFiles = exportFiles(first, firstSeq, destination, false);
    auto secondFiles = exportFiles(second, secondSeq, destination, false);
    ExportProgress firstProgress;
    ExportProgress secondProgress;
    std::expected<ExportReport, std::string> firstResult;
    std::expected<ExportReport, std::string> secondResult;

    std::thread firstThread([&] {
        firstResult = exportAudio(first, firstSeq, {.sampleRate = kRate}, normalisation, firstFiles,
                                  makeCoordinated(true, &firstProgress), firstProgress);
        const std::scoped_lock lock(mutex);
        firstDone = true;
        cv.notify_all();
    });
    std::thread secondThread([&] {
        secondResult =
            exportAudio(second, secondSeq, {.sampleRate = kRate}, normalisation, secondFiles,
                        makeCoordinated(false, &secondProgress), secondProgress);
    });
    firstThread.join();
    secondThread.join();

    REQUIRE(firstResult.has_value());
    CHECK_FALSE(firstResult->whole);
    REQUIRE(secondResult.has_value());
    CHECK(secondResult->whole);
    INFO("normalised: " << normalised);
    CHECK(namesIn(where) == std::vector<std::string>{"song.wav"});
    const std::vector<float> actual = samplesOf(destination);
    CHECK(actual.size() == reference.size());
    CHECK(std::ranges::equal(actual, reference));

    std::filesystem::remove_all(refDir);
    std::filesystem::remove_all(where);
}

TEST_CASE("export choices: concurrent exports that both finish leave one file whole",
          "[audio][export]") {
    const Song first = band(2, Dynamic::FF);
    const Song second = fourthUp(band(2, Dynamic::P));
    const Sequence firstSeq(first);
    const Sequence secondSeq(second);
    const std::vector<float> refFirst = renderedInMemory(first, {.sampleRate = kRate});
    const std::vector<float> refSecond = renderedInMemory(second, {.sampleRate = kRate});

    const auto where = folder("concurrent-both");
    const std::filesystem::path destination = where / "song.wav";

    constexpr int kRounds = 3;
    for (int round = 0; round < kRounds; ++round) {
        auto firstFiles = exportFiles(first, firstSeq, destination, false);
        auto secondFiles = exportFiles(second, secondSeq, destination, false);
        ExportProgress firstProgress;
        ExportProgress secondProgress;
        std::expected<ExportReport, std::string> firstResult;
        std::expected<ExportReport, std::string> secondResult;

        std::thread firstThread([&] {
            firstResult = exportAudio(first, firstSeq, {.sampleRate = kRate}, {}, firstFiles,
                                      floats, firstProgress);
        });
        std::thread secondThread([&] {
            secondResult = exportAudio(second, secondSeq, {.sampleRate = kRate}, {}, secondFiles,
                                       floats, secondProgress);
        });
        firstThread.join();
        secondThread.join();

        INFO("first: " << (firstResult ? std::string("ok") : firstResult.error()));
        INFO("second: " << (secondResult ? std::string("ok") : secondResult.error()));
        REQUIRE(firstResult.has_value());
        CHECK(firstResult->whole);
        REQUIRE(secondResult.has_value());
        CHECK(secondResult->whole);
        CHECK(namesIn(where) == std::vector<std::string>{"song.wav"});
        const std::vector<float> actual = samplesOf(destination);
        CHECK((std::ranges::equal(actual, refFirst) || std::ranges::equal(actual, refSecond)));
    }

    std::filesystem::remove_all(where);
}

TEST_CASE("export choices: a file held open for a moment is still replaced", "[audio][export]") {
    const Song song = band(2, Dynamic::FF);
    const Sequence sequence(song);
    const std::vector<float> reference = renderedInMemory(song, {.sampleRate = kRate});
    const auto where = folder("held-open");
    const std::filesystem::path destination = where / "song.wav";
    std::ofstream(destination, std::ios::binary) << "an older file";

    // Open as a player or a virus scanner opens it: on Windows, without leave
    // to delete it, so that a rename over it is refused until it is closed.
    auto reader = std::make_unique<std::ifstream>(destination, std::ios::binary);
    REQUIRE(reader->is_open());
    auto files = exportFiles(song, sequence, destination, false);
    ExportProgress progress;
    std::expected<ExportReport, std::string> result;
    std::thread exporting([&] {
        result = exportAudio(song, sequence, {.sampleRate = kRate}, {}, files, floats, progress);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    reader.reset();
    exporting.join();

    INFO((result ? std::string("ok") : result.error()));
    REQUIRE(result.has_value());
    CHECK(result->whole);
    CHECK(namesIn(where) == std::vector<std::string>{"song.wav"});
    CHECK(std::ranges::equal(samplesOf(destination), reference));
    std::filesystem::remove_all(where);
}

TEST_CASE("Audio export accepts a valid destination with a long filename", "[audio][export]") {
    const auto where = longPathsFolder("long-mix-name");
    const auto target = where / (std::string(247, 'a') + ".wav");
    const ghostnote::testing::RemovedAfter removed(target);
    {
        std::ofstream existing(target, std::ios::binary);
        existing << "previous";
        REQUIRE(existing.good());
    }

    const Song song = band(1, Dynamic::P);
    const Sequence sequence(song);
    auto files = exportFiles(song, sequence, target, false);
    ExportProgress progress;
    const auto written =
        exportAudio(song, sequence, {.sampleRate = kRate, .tail = 0}, {}, files, floats, progress);
    INFO((written ? std::string("ok") : written.error()));
    REQUIRE(written.has_value());
    CHECK(readWav(target).has_value());
}

TEST_CASE("Audio stems export tracks with long Unicode names", "[audio][export][stems]") {
    const auto where = longPathsFolder("long-track-name");
    const ghostnote::testing::RemovedAfter removed(where);
    Song song;
    std::string name = "Guitar ";
    for (int i = 0; i < 300; ++i) {
        name += "\xc3\xb1";
    }
    song.addTrack(track(name.c_str(), InstrumentKind::Fretted, 25));
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {beat(NoteValue::Whole, {52}, Dynamic::P)};
    const Sequence sequence(song);

    auto files = exportFiles(song, sequence, where / "song.wav", true);
    REQUIRE(files.size() == 1);
    CHECK(files[0].name == name);
    CHECK(files[0].path.parent_path() == where);
    CHECK(files[0].path.extension() == ".wav");
    const auto filename = files[0].path.filename().u8string();
    const std::u8string_view prefix = u8"song-1-Guitar ";
    REQUIRE(filename.starts_with(prefix));
    const auto label =
        std::u8string_view(filename).substr(prefix.size(), filename.size() - prefix.size() - 4);
    CHECK_FALSE(label.empty());
    CHECK(label.size() % 2 == 0);
    for (std::size_t i = 0; i + 1 < label.size(); i += 2) {
        REQUIRE(label.substr(i, 2) == u8"\u00f1");
    }
    ExportProgress progress;
    const auto written =
        exportAudio(song, sequence, {.sampleRate = kRate, .tail = 0}, {}, files, floats, progress);
    INFO((written ? std::string("ok") : written.error()));
    REQUIRE(written.has_value());
    CHECK(readWav(files[0].path).has_value());
}
