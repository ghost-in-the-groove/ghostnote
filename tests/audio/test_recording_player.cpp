// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/pitch_detector.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/recording_playback.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/tone_generator.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(__has_feature)
#if __has_feature(realtime_sanitizer)
#define GHOSTNOTE_HAS_RTSAN 1
#else
#define GHOSTNOTE_HAS_RTSAN 0
#endif
#else
#define GHOSTNOTE_HAS_RTSAN 0
#endif

#if GHOSTNOTE_HAS_RTSAN
#include <sanitizer/rtsan_interface.h>
#define GHOSTNOTE_NONBLOCKING [[clang::nonblocking]]
#else
#define GHOSTNOTE_NONBLOCKING
#endif

namespace {

using Catch::Matchers::WithinAbs;
using ghostnote::audio::AudioSink;
using ghostnote::audio::CountIn;
using ghostnote::audio::exportAudio;
using ghostnote::audio::ExportFile;
using ghostnote::audio::ExportProgress;
using ghostnote::audio::Normalisation;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::peakLevel;
using ghostnote::audio::PitchDetector;
using ghostnote::audio::Player;
using ghostnote::audio::RecordingInfo;
using ghostnote::audio::RecordingReader;
using ghostnote::audio::RecordingRenderOptions;
using ghostnote::audio::RecordingStream;
using ghostnote::audio::RecordingSyncMap;
using ghostnote::audio::RecordingSyncPoint;
using ghostnote::audio::renderInto;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::audio::SequenceOptions;
using ghostnote::core::Beat;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::LimiterParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Tempo;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;

constexpr double kRate = 48000.0;
constexpr std::size_t kBlock = 512;

class MemoryRecordingReader final : public RecordingReader {
public:
    MemoryRecordingReader(RecordingInfo info, std::vector<float> samples)
        : info_(info), samples_(std::move(samples)) {}

    [[nodiscard]] RecordingInfo info() const noexcept override { return info_; }

    [[nodiscard]] std::expected<void, std::string> seek(std::uint64_t frame) override {
        if (frame > info_.frames) {
            return std::unexpected(std::string("seek past end"));
        }
        cursor_ = static_cast<std::size_t>(frame);
        return {};
    }

    [[nodiscard]] std::expected<std::size_t, std::string>
    readFrames(std::span<float> dstInterleaved, std::size_t maxFrames) override {
        const std::size_t ch = info_.channels;
        if (ch == 0 || maxFrames > dstInterleaved.size() / ch) {
            return std::unexpected(std::string("buffer too small"));
        }
        const std::size_t remaining =
            cursor_ < info_.frames ? static_cast<std::size_t>(info_.frames) - cursor_ : 0;
        const std::size_t n = std::min(maxFrames, remaining);
        if (n > 0) {
            std::copy_n(samples_.begin() + static_cast<std::ptrdiff_t>(cursor_ * ch), n * ch,
                        dstInterleaved.begin());
            cursor_ += n;
        }
        return n;
    }

private:
    RecordingInfo info_{};
    std::vector<float> samples_;
    std::size_t cursor_ = 0;
};

class FailingAfterNReader final : public RecordingReader {
public:
    FailingAfterNReader(RecordingInfo info, std::vector<float> samples, std::size_t failAtFrame)
        : info_(info), samples_(std::move(samples)), failAtFrame_(failAtFrame) {}

    [[nodiscard]] RecordingInfo info() const noexcept override { return info_; }

    [[nodiscard]] std::expected<void, std::string> seek(std::uint64_t frame) override {
        cursor_ = static_cast<std::size_t>(std::min(frame, info_.frames));
        return {};
    }

    [[nodiscard]] std::expected<std::size_t, std::string>
    readFrames(std::span<float> dstInterleaved, std::size_t maxFrames) override {
        if (cursor_ >= failAtFrame_) {
            return std::unexpected(std::string("mid-stream read error"));
        }
        const std::size_t ch = info_.channels;
        const std::size_t remaining =
            cursor_ < info_.frames ? static_cast<std::size_t>(info_.frames) - cursor_ : 0;
        const std::size_t n = std::min({maxFrames, remaining, failAtFrame_ - cursor_});
        if (n > 0) {
            std::copy_n(samples_.begin() + static_cast<std::ptrdiff_t>(cursor_ * ch), n * ch,
                        dstInterleaved.begin());
            cursor_ += n;
        }
        return n;
    }

private:
    RecordingInfo info_{};
    std::vector<float> samples_;
    std::size_t failAtFrame_ = 0;
    std::size_t cursor_ = 0;
};

class NullSink final : public AudioSink {
public:
    std::expected<void, std::string> write(std::span<const float>) override { return {}; }
    std::expected<void, std::string> finish() override { return {}; }
};

Song silentSong(std::size_t measures, double bpm = 120.0) {
    Song song;
    song.setStartTempo(Tempo(bpm));
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

Song soundingSong(std::size_t measures, int midiKey = 60, double bpm = 120.0) {
    Song song = silentSong(measures, bpm);
    for (std::size_t m = 0; m < measures; ++m) {
        Beat beat{.duration = Duration(NoteValue::Whole)};
        beat.notes.push_back(Note{.pitch = Pitch::fromMidi(midiKey)});
        song.track(0).staff(0).measure(m).voices[0].beats = {beat};
    }
    return song;
}

std::vector<float> makeMonoSine(double frequencyHz, double sampleRate, double seconds,
                                float amplitude = 0.5f) {
    const auto frames = static_cast<std::size_t>(std::llround(seconds * sampleRate));
    std::vector<float> out(frames, 0.0f);
    const double step = 2.0 * std::numbers::pi * frequencyHz / sampleRate;
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] = static_cast<float>(static_cast<double>(amplitude) *
                                    std::sin(step * static_cast<double>(i)));
    }
    return out;
}

std::shared_ptr<RecordingStream> makeStream(std::vector<float> monoSamples,
                                            double sampleRate = kRate) {
    const RecordingInfo info{.sampleRate = static_cast<std::uint32_t>(sampleRate),
                             .channels = 1,
                             .frames = static_cast<std::uint64_t>(monoSamples.size())};
    return std::make_shared<RecordingStream>(
        std::make_unique<MemoryRecordingReader>(info, std::move(monoSamples)));
}

void waitUntilReady(const RecordingStream& stream, std::size_t minAvailable = 0) {
    const std::size_t target = std::min(minAvailable, stream.capacityFrames() / 2U);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!stream.ready() ||
           (target > 0 && !stream.endOfStream() && stream.available() < target)) {
        REQUIRE(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

double rmsLevel(std::span<const float> samples) {
    if (samples.empty()) {
        return 0.0;
    }
    double sumSq = 0.0;
    for (const float s : samples) {
        const double d = static_cast<double>(s);
        sumSq += d * d;
    }
    return std::sqrt(sumSq / static_cast<double>(samples.size()));
}

double medianDetectedFrequency(std::span<const float> signal, double sampleRate) {
    PitchDetector detector(sampleRate);
    const std::size_t frameSize = detector.frameSize();
    const std::size_t hop = frameSize / 2;
    std::vector<double> estimates;
    for (std::size_t offset = 0; offset + frameSize <= signal.size(); offset += hop) {
        if (const auto est = detector.detect(signal.subspan(offset, frameSize)); est.has_value()) {
            estimates.push_back(est->frequency);
        }
    }
    REQUIRE_FALSE(estimates.empty());
    std::ranges::sort(estimates);
    return estimates[estimates.size() / 2];
}

void renderRealtime(Player& player, std::span<float> left,
                    std::span<float> right) noexcept GHOSTNOTE_NONBLOCKING {
    player.render(left, right);
}

void exerciseRealtimeControls(Player& player, std::span<float> left,
                              std::span<float> right) noexcept GHOSTNOTE_NONBLOCKING {
    player.setRecordingVolume(0.6);
    player.setRecordingMuted(true);
    player.render(left, right);
    player.setRecordingMuted(false);
    player.setRecordingReferenceA4Hz(432.0);
    player.render(left, right);
    player.setRecordingReferenceA4Hz(440.0);
}

// The biggest step between two frames.
float biggestStep(std::span<const float> samples) {
    float biggest = 0.0f;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        biggest = std::max(biggest, std::abs(samples[i] - samples[i - 1]));
    }
    return biggest;
}

struct RenderedStereo {
    std::vector<float> left;
    std::vector<float> right;
};

RenderedStereo playPlayer(Player& player, RecordingStream* stream, double seconds,
                          std::size_t block = kBlock) {
    const auto totalFrames = static_cast<std::size_t>(std::llround(seconds * kRate));
    RenderedStereo out;
    out.left.assign(totalFrames, 0.0f);
    out.right.assign(totalFrames, 0.0f);
    for (std::size_t done = 0; done < totalFrames; done += block) {
        const std::size_t n = std::min(block, totalFrames - done);
        if (stream != nullptr) {
            // A device gives the stream's worker a block period between callbacks; this loop
            // does not, and a fast build would outrun it and read silence from an empty ring.
            const std::uint64_t total = stream->info().frames;
            const std::uint64_t pos = std::min(stream->framePosition(), total);
            const auto remaining = static_cast<std::size_t>(total - pos);
            waitUntilReady(*stream, std::min(2U * n, remaining));
        }
        renderRealtime(player, std::span<float>(out.left).subspan(done, n),
                       std::span<float>(out.right).subspan(done, n));
    }
    return out;
}

} // namespace

TEST_CASE("Player recording: normal playback, score mute isolation, volume, mute, A4, clear",
          "[audio][recording_player]") {
    const Song song = soundingSong(4, 60, 120.0); // 4 measures x 2 s = 8 s
    const Sequence seq(song);
    const auto stream = makeStream(makeMonoSine(440.0, kRate, 3.0, 0.4f));
    waitUntilReady(*stream, 8192);

    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    Player player(kRate, kBlock);
    CHECK_FALSE(player.hasRecording());
    player.load(song, seq);
    player.setRecording(stream, syncMap, 0.8, false, 440.0);
    CHECK(player.hasRecording());

    // Mute the score track: recording must remain audible on its own.
    Song mutedScore = song;
    mutedScore.track(0).setMix(TrackMix{.mute = true});
    player.updateMix(mutedScore);
    player.play();

    const auto body = playPlayer(player, stream.get(), 1.5);
    const std::span<const float> activeBody(body.left.data() +
                                                static_cast<std::size_t>(0.25 * kRate),
                                            static_cast<std::size_t>(1.0 * kRate));
    const double baseRms = rmsLevel(activeBody);
    CHECK(baseRms > 0.15);
    CHECK(std::abs(medianDetectedFrequency(activeBody, kRate) - 440.0) < 4.0);

    // Live RTSan-safe controls: mute, lower volume, and A4 = 432 Hz fine tuning.
    std::vector<float> scratchL(kBlock, 0.0f);
    std::vector<float> scratchR(kBlock, 0.0f);
    exerciseRealtimeControls(player, scratchL, scratchR);

    player.setRecordingMuted(true);
    const auto mutedOut = playPlayer(player, stream.get(), 0.25);
    const std::span<const float> mutedTail(
        mutedOut.left.data() + static_cast<std::size_t>(0.05 * kRate),
        mutedOut.left.size() - static_cast<std::size_t>(0.05 * kRate));
    CHECK(peakLevel(mutedTail) == 0.0f);

    player.setRecordingMuted(false);
    player.setRecordingVolume(0.25);
    const auto quietOut = playPlayer(player, stream.get(), 0.5);
    const std::span<const float> quietTail(
        quietOut.left.data() + static_cast<std::size_t>(0.10 * kRate),
        quietOut.left.size() - static_cast<std::size_t>(0.10 * kRate));
    CHECK(rmsLevel(quietTail) > 0.03);
    CHECK(rmsLevel(quietTail) < baseRms * 0.5);

    player.setRecordingVolume(0.8);
    player.setRecordingReferenceA4Hz(432.0);
    const auto tunedOut = playPlayer(player, stream.get(), 0.7);
    const std::span<const float> tunedTail(
        tunedOut.left.data() + static_cast<std::size_t>(0.10 * kRate),
        tunedOut.left.size() - static_cast<std::size_t>(0.10 * kRate));
    CHECK(std::abs(medianDetectedFrequency(tunedTail, kRate) - 432.0) < 4.0);

    // clearRecording() detaches cleanly and outputs silence with muted score.
    player.clearRecording();
    CHECK_FALSE(player.hasRecording());
    const auto clearedOut = playPlayer(player, nullptr, 0.2);
    CHECK(peakLevel(clearedOut.left) == 0.0f);
    CHECK(peakLevel(clearedOut.right) == 0.0f);
}

TEST_CASE("Player recording: silent during count-in clicks then enters sample-accurately on beat 1",
          "[audio][recording_player]") {
    const Song song = silentSong(2, 120.0);
    const Sequence seq(song);
    const CountIn countIn{.clicks = 2, .interval = 0.25}; // 0.5 s count-in

    Player withoutRec(kRate, kBlock);
    withoutRec.load(song, seq);
    withoutRec.play(countIn);
    const auto clicksOnly = playPlayer(withoutRec, nullptr, 1.5);

    const auto stream = makeStream(makeMonoSine(660.0, kRate, 2.0, 0.4f));
    waitUntilReady(*stream, 8192);
    const RecordingSyncMap syncMap(
        song, std::array{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}});

    Player withRec(kRate, kBlock);
    withRec.load(song, seq);
    withRec.setRecording(stream, syncMap, 0.8, false, 440.0);
    withRec.play(countIn);
    const auto withRecAudio = playPlayer(withRec, stream.get(), 1.5);

    // Every sample during the 0.5 s count-in must match the recording-free count-in exactly.
    const auto countInFrames = static_cast<std::size_t>(0.5 * kRate);
    for (std::size_t i = 0; i < countInFrames; ++i) {
        REQUIRE(withRecAudio.left[i] == clicksOnly.left[i]);
        REQUIRE(withRecAudio.right[i] == clicksOnly.right[i]);
    }

    // Immediately after beat 1 (0.5 s + settle), the 660 Hz recording enters cleanly.
    const std::span<const float> beat1Body(withRecAudio.left.data() +
                                               static_cast<std::size_t>(0.65 * kRate),
                                           static_cast<std::size_t>(0.75 * kRate));
    CHECK(rmsLevel(beat1Body) > 0.15);
    CHECK(std::abs(medianDetectedFrequency(beat1Body, kRate) - 660.0) < 4.0);
}

// ADR-0384: the recording falls to nothing over 5 ms where the song stops
// playing, late by the lookahead of a limiter on the master as it is itself.
TEST_CASE("Player recording: a pause, a stop, the song's end and a loop fade it out",
          "[audio][recording_player]") {
    Song song = silentSong(2, 111.0); // the ends of its measures off the edges of the blocks
    const bool limited = GENERATE(false, true);
    CAPTURE(limited);
    if (limited) {
        song.setEffects(ChainPlace::ofBus(Bus::Master), {Effect::of(EffectKind::Limiter)});
    }
    const Sequence seq(song);
    const auto stream = makeStream(makeMonoSine(217.3, kRate, 8.0, 0.4f));
    waitUntilReady(*stream, 8192);
    Player player(kRate, kBlock);
    player.load(song, seq);
    player.setRecording(stream,
                        RecordingSyncMap(song, std::array{RecordingSyncPoint{
                                                   .measure = 0, .recordingSeconds = 0.0}}),
                        1.0, false, 440.0);

    // The tone's own steps are 0.0114, a fade's 0.0017 more at most.
    const auto heard = [&](double seconds) {
        return playPlayer(player, stream.get(), seconds);
    };
    std::vector<float> all;
    const auto keep = [&](const RenderedStereo& part) {
        all.insert(all.end(), part.left.begin(), part.left.end());
    };
    player.play();
    keep(heard(1.0));
    CHECK(rmsLevel(std::span<const float>(all).subspan(all.size() - 4800)) > 0.2);

    SECTION("a pause; the next play starts from silence") {
        player.pause();
        keep(heard(0.1));
        CHECK(peakLevel(std::span<const float>(all).last(3000)) == 0.0f);
        CHECK_FALSE(player.wasActive());
        player.play();
        keep(heard(0.5));
        CHECK(rmsLevel(std::span<const float>(all).last(4800)) > 0.2);
    }
    SECTION("a pause of one block") {
        player.pause();
        keep(heard(64.0 / kRate));
        player.play();
        keep(heard(0.5));
        CHECK(rmsLevel(std::span<const float>(all).last(4800)) > 0.2);
    }
    SECTION("a stop: a pause and a seek at once") {
        player.pause();
        player.seek(0.0);
        keep(heard(0.1));
        CHECK(peakLevel(std::span<const float>(all).last(3000)) == 0.0f);
    }
    SECTION("the song's end") {
        keep(heard(seq.duration() - 0.9));
        CHECK_FALSE(player.isPlaying());
        CHECK(peakLevel(std::span<const float>(all).last(3000)) == 0.0f);
    }
    SECTION("a loop") {
        player.setLoop(0.0, seq.duration() / 2.0);
        keep(heard(2.0));
        CHECK(player.loopPasses() == 1);
        CHECK(rmsLevel(std::span<const float>(all).last(4800)) > 0.2);
    }
    CHECK(biggestStep(all) < 0.02f);
}

TEST_CASE("Player recording: an A-B loop wrap reaches the stream with no one polling, and Speed "
          "Trainer changes tempo",
          "[audio][recording_player]") {
    const Song song = silentSong(4, 120.0); // 2.0 s per measure at 1.0x
    const Sequence seq1x(song);

    // Measure 0 [0..2 s): 220 Hz; Measure 1 [2..4 s): 440 Hz.
    std::vector<float> rec = makeMonoSine(220.0, kRate, 2.0, 0.4f);
    const std::vector<float> m1 = makeMonoSine(440.0, kRate, 2.0, 0.4f);
    rec.insert(rec.end(), m1.begin(), m1.end());
    const auto stream = makeStream(std::move(rec));
    waitUntilReady(*stream, 8192);

    const std::array anchors{
        RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0},
        RecordingSyncPoint{.measure = 1, .recordingSeconds = 2.0},
        RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.0},
    };
    const RecordingSyncMap syncMap1x(song, anchors);

    SECTION("A-B loop wrap: the stream serves the seek it asks for") {
        Player player(kRate, kBlock);
        player.load(song, seq1x);
        player.setRecording(stream, syncMap1x, 0.8, false, 440.0);
        player.setLoop(0.0, 2.0);
        player.play();

        // Only the stream is waited for, as a device's block period lets its
        // worker run: nothing else serves the seek the wrap asks for.
        const auto out = playPlayer(player, stream.get(), 3.8);
        CHECK(player.loopPasses() == 1);
        const auto wrap = static_cast<std::size_t>(2.0 * kRate);
        const std::span<const float> pass1 = std::span<const float>(out.left).first(wrap);
        const std::span<const float> pass2 = std::span<const float>(out.left).subspan(wrap);

        // The recording sounds again within a few blocks of the wrap.
        const auto sounding =
            std::ranges::find_if(pass2, [](float sample) { return std::abs(sample) > 0.05f; });
        REQUIRE(sounding != pass2.end());
        CHECK(sounding - pass2.begin() < static_cast<std::ptrdiff_t>(0.1 * kRate));

        const auto at = static_cast<std::size_t>(0.25 * kRate);
        const auto length = static_cast<std::size_t>(1.2 * kRate);
        CHECK(std::abs(medianDetectedFrequency(pass1.subspan(at, length), kRate) - 220.0) < 4.0);
        CHECK(std::abs(medianDetectedFrequency(pass2.subspan(at, length), kRate) - 220.0) < 4.0);
    }

    SECTION("Speed Trainer publishAtLoop transitions 0.5x -> 1.0x preserving pitch") {
        const Sequence seqHalf(song, SequenceOptions{.speed = 0.5});
        Player player(kRate, kBlock);
        player.load(song, seqHalf);
        player.setRecording(stream, syncMap1x, 0.8, false, 440.0);
        // Measure 1 at 0.5x spans [4.0, 8.0) s; at 1.0x spans [2.0, 4.0) s.
        player.setLoop(4.0, 8.0);
        player.seek(4.0);
        player.play();

        // One block, the stream waited for as playPlayer() does.
        const double blockSeconds = static_cast<double>(kBlock) / kRate;
        const auto renderBlock = [&] {
            return playPlayer(player, stream.get(), blockSeconds);
        };

        // The first block asks the stream for measure 1 (2.0 s into the recording).
        static_cast<void>(renderBlock());

        REQUIRE(player.publishAtLoop(player.preparer()(song, seq1x), 2.0, 4.0));

        std::vector<float> halfSpeedAudio;
        while (player.loopPasses() == 0) {
            const RenderedStereo block = renderBlock();
            halfSpeedAudio.insert(halfSpeedAudio.end(), block.left.begin(), block.left.end());
            REQUIRE(halfSpeedAudio.size() < static_cast<std::size_t>(5.0 * kRate));
        }
        CHECK(player.atLoop() == Player::AtLoop::Taken);
        CHECK_THAT(player.duration(), WithinAbs(seq1x.duration(), 1e-6));

        std::vector<float> fullSpeedAudio;
        while (player.loopPasses() == 1) {
            const RenderedStereo block = renderBlock();
            fullSpeedAudio.insert(fullSpeedAudio.end(), block.left.begin(), block.left.end());
            REQUIRE(fullSpeedAudio.size() < static_cast<std::size_t>(3.0 * kRate));
        }

        // Half-speed pass took ~4.0 s and stayed at ~440 Hz; full-speed pass took ~2.0 s at ~440
        // Hz.
        CHECK(halfSpeedAudio.size() > static_cast<std::size_t>(3.5 * kRate));
        CHECK(fullSpeedAudio.size() < static_cast<std::size_t>(2.5 * kRate));
        const std::span<const float> halfBody(halfSpeedAudio.data() +
                                                  static_cast<std::size_t>(0.4 * kRate),
                                              static_cast<std::size_t>(2.5 * kRate));
        const std::span<const float> fullBody(fullSpeedAudio.data() +
                                                  static_cast<std::size_t>(0.3 * kRate),
                                              static_cast<std::size_t>(1.2 * kRate));
        CHECK(std::abs(medianDetectedFrequency(halfBody, kRate) - 440.0) < 5.0);
        CHECK(std::abs(medianDetectedFrequency(fullBody, kRate) - 440.0) < 5.0);
    }
}

TEST_CASE("OfflineRenderer recording: speeds, limiter lookahead alignment, stems, range, errors",
          "[audio][recording_player]") {
    const Song song = soundingSong(2, 60, 120.0); // 4.0 s at 1.0x
    const auto mono = makeMonoSine(440.0, kRate, 4.0, 0.4f);
    const RecordingInfo info{.sampleRate = static_cast<std::uint32_t>(kRate),
                             .channels = 1,
                             .frames = static_cast<std::uint64_t>(mono.size())};
    const auto openOk = [info,
                         mono]() -> std::expected<std::unique_ptr<RecordingReader>, std::string> {
        return std::make_unique<MemoryRecordingReader>(info, mono);
    };

    SECTION("0.5x speed works consistently across renderRest and chunked render") {
        Song muted = song;
        muted.track(0).setMix(TrackMix{.mute = true});
        const Sequence seqHalf(muted, SequenceOptions{.speed = 0.5}); // 8.0 s
        RenderOptions opts{.sampleRate = kRate,
                           .tail = 0.0,
                           .recording = RecordingRenderOptions{
                               .openReader = openOk,
                               .syncPoints = {{.measure = 0, .recordingSeconds = 0.0}},
                               .volume = 0.8,
                           }};
        OfflineRenderer fullRenderer(muted, seqHalf, opts);
        REQUIRE_FALSE(fullRenderer.recordingError().has_value());
        const std::vector<float> restOut = fullRenderer.renderRest();
        REQUIRE_FALSE(fullRenderer.recordingError().has_value());
        CHECK(restOut.size() == 2U * static_cast<std::size_t>(8.0 * kRate));

        std::vector<float> left;
        left.reserve(restOut.size() / 2U);
        for (std::size_t i = 0; i < restOut.size(); i += 2) {
            left.push_back(restOut[i]);
        }
        const std::span<const float> lateHalf(left.data() + static_cast<std::size_t>(5.0 * kRate),
                                              static_cast<std::size_t>(2.0 * kRate));
        CHECK(rmsLevel(lateHalf) > 0.15);
        CHECK(std::abs(medianDetectedFrequency(lateHalf, kRate) - 440.0) < 5.0);
    }

    SECTION("Master limiter lookahead latency > 0 keeps recording aligned at position 0") {
        Song limitedSong = silentSong(2, 120.0);
        Effect limiter = Effect::of(EffectKind::Limiter);
        limiter.values[LimiterParameter::kTruePeak] = 1.0;
        limitedSong.setEffects(ChainPlace::ofBus(Bus::Master), {limiter});

        // 0.5 s silence followed by 1.5 s 440 Hz tone in the recording.
        std::vector<float> delayedTone(static_cast<std::size_t>(0.5 * kRate), 0.0f);
        const std::vector<float> tone = makeMonoSine(440.0, kRate, 1.5, 0.4f);
        delayedTone.insert(delayedTone.end(), tone.begin(), tone.end());
        const RecordingInfo delayedInfo{.sampleRate = static_cast<std::uint32_t>(kRate),
                                        .channels = 1,
                                        .frames = static_cast<std::uint64_t>(delayedTone.size())};

        const Sequence seq(limitedSong);
        OfflineRenderer renderer(
            limitedSong, seq,
            {.sampleRate = kRate,
             .tail = 0.0,
             .recording = RecordingRenderOptions{
                 .openReader = [delayedInfo, delayedTone]()
                     -> std::expected<std::unique_ptr<RecordingReader>, std::string> {
                     return std::make_unique<MemoryRecordingReader>(delayedInfo, delayedTone);
                 },
                 .syncPoints = {{.measure = 0, .recordingSeconds = 0.0}},
                 .volume = 0.8,
             }});
        REQUIRE(renderer.latency() > 0);
        const std::vector<float> out = renderer.renderRest();
        REQUIRE_FALSE(renderer.recordingError().has_value());

        std::vector<float> left(out.size() / 2U);
        for (std::size_t i = 0; i < left.size(); ++i) {
            left[i] = out[2U * i];
        }
        // Before 0.40 s: pure silence; after 0.60 s: strong 440 Hz signal (zero latency shift).
        const auto preEnd = static_cast<std::size_t>(0.40 * kRate);
        const auto postStart = static_cast<std::size_t>(0.60 * kRate);
        const auto postLen = static_cast<std::size_t>(1.0 * kRate);
        CHECK(peakLevel(std::span<const float>(left).first(preEnd)) == 0.0f);
        CHECK(rmsLevel(std::span<const float>(left).subspan(postStart, postLen)) > 0.15);

        // Compare sample-for-sample against an identical render with zero master latency.
        const Song noLimiterSong = silentSong(2, 120.0);
        const Sequence noLimiterSeq(noLimiterSong);
        OfflineRenderer baseline(
            noLimiterSong, noLimiterSeq,
            {.sampleRate = kRate,
             .tail = 0.0,
             .recording = RecordingRenderOptions{
                 .openReader = [delayedInfo, delayedTone]()
                     -> std::expected<std::unique_ptr<RecordingReader>, std::string> {
                     return std::make_unique<MemoryRecordingReader>(delayedInfo, delayedTone);
                 },
                 .syncPoints = {{.measure = 0, .recordingSeconds = 0.0}},
                 .volume = 0.8,
             }});
        REQUIRE(baseline.latency() == 0);
        const std::vector<float> baseOut = baseline.renderRest();
        REQUIRE(baseOut.size() == out.size());
        float maxDiff = 0.0f;
        for (std::size_t i = 0; i < out.size(); ++i) {
            maxDiff = std::max(maxDiff, std::abs(out[i] - baseOut[i]));
        }
        CHECK(maxDiff < 1e-4f);
    }

    SECTION("Stems exclude recording while mix includes it; range tail silences recording") {
        Song muted = song;
        muted.track(0).setMix(TrackMix{.mute = true});
        const Sequence seq(muted);
        RenderOptions stemOpts{.sampleRate = kRate,
                               .tail = 0.0,
                               .track = 0,
                               .recording = RecordingRenderOptions{
                                   .openReader = openOk,
                                   .syncPoints = {{.measure = 0, .recordingSeconds = 0.0}},
                                   .volume = 0.8,
                               }};
        OfflineRenderer stemRenderer(muted, seq, stemOpts);
        const std::vector<float> stemOut = stemRenderer.renderRest();
        CHECK(peakLevel(stemOut) == 0.0f);

        RenderOptions rangeOpts{.sampleRate = kRate,
                                .tail = 1.0,
                                .range = std::pair{0.0, 1.0},
                                .recording = RecordingRenderOptions{
                                    .openReader = openOk,
                                    .syncPoints = {{.measure = 0, .recordingSeconds = 0.0}},
                                    .volume = 0.8,
                                }};
        OfflineRenderer rangeRenderer(muted, seq, rangeOpts);
        const std::vector<float> rangeOut = rangeRenderer.renderRest();
        // [0.2, 0.9) s active; [1.05, 2.0) s tail is silent.
        const std::span<const float> active(rangeOut.data() +
                                                (2U * static_cast<std::size_t>(0.2 * kRate)),
                                            2U * static_cast<std::size_t>(0.7 * kRate));
        const std::span<const float> tail(rangeOut.data() +
                                              (2U * static_cast<std::size_t>(1.05 * kRate)),
                                          2U * static_cast<std::size_t>(0.9 * kRate));
        CHECK(rmsLevel(active) > 0.15);
        CHECK(peakLevel(tail) == 0.0f);
    }

    SECTION("a range's end fades it out in the tail, or before the file's end with none") {
        for (const bool limited : {false, true}) {
            Song quiet = silentSong(2, 120.0);
            if (limited) {
                quiet.setEffects(ChainPlace::ofBus(Bus::Master), {Effect::of(EffectKind::Limiter)});
            }
            const Sequence seq(quiet);
            for (const double tail : {0.0, 0.5}) {
                CAPTURE(limited, tail);
                RenderOptions opts{.sampleRate = kRate,
                                   .tail = tail,
                                   .range = std::pair{0.5, 2.0005},
                                   .recording = RecordingRenderOptions{
                                       .openReader = openOk,
                                       .syncPoints = {{.measure = 0, .recordingSeconds = 0.0}},
                                       .volume = 1.0,
                                   }};
                OfflineRenderer whole(quiet, seq, opts);
                const std::vector<float> out = whole.renderRest();
                CHECK(out.size() ==
                      2U * static_cast<std::size_t>(std::llround((1.5005 + tail) * kRate)));
                std::vector<float> left;
                for (std::size_t i = 0; i < out.size(); i += 2) {
                    left.push_back(out[i]);
                }
                // A 440 Hz tone at 0.4 steps by 0.023 of its own.
                CHECK(biggestStep(left) < 0.03f);
                CHECK(std::abs(left.back()) < 0.01f);
                const auto end = static_cast<std::size_t>(std::llround(1.5005 * kRate));
                CHECK(rmsLevel(std::span<const float>(left).subspan(end - 960, 480)) > 0.2);

                OfflineRenderer cut(quiet, seq, opts);
                std::vector<float> pieces;
                std::vector<float> piece(2U * 1000U);
                while (const std::size_t n = cut.render(piece)) {
                    pieces.insert(pieces.end(), piece.begin(),
                                  piece.begin() + static_cast<std::ptrdiff_t>(2U * n));
                }
                REQUIRE(pieces.size() == out.size());
                CHECK(peakLevel(pieces) == peakLevel(out));
                CHECK(std::abs(pieces.back()) < 0.01f);
            }
        }
    }

    SECTION("openReader and mid-render read errors propagate through renderInto and exportAudio") {
        const Sequence seq(song);
        RenderOptions failOpenOpts{
            .sampleRate = kRate,
            .tail = 0.0,
            .recording = RecordingRenderOptions{
                .openReader = []() -> std::expected<std::unique_ptr<RecordingReader>, std::string> {
                    return std::unexpected(std::string("cannot open recording"));
                },
            }};
        OfflineRenderer failOpenRenderer(song, seq, failOpenOpts);
        REQUIRE(failOpenRenderer.recordingError().has_value());
        CHECK(*failOpenRenderer.recordingError() == "cannot open recording");
        NullSink sink;
        const auto intoErr = renderInto(failOpenRenderer, &sink);
        REQUIRE_FALSE(intoErr.has_value());
        CHECK(intoErr.error() == "cannot open recording");

        RenderOptions midFailOpts{
            .sampleRate = kRate,
            .tail = 0.0,
            .recording = RecordingRenderOptions{
                .openReader =
                    [info, mono]() -> std::expected<std::unique_ptr<RecordingReader>, std::string> {
                    return std::make_unique<FailingAfterNReader>(info, mono, 8192);
                },
            }};
        std::vector<ExportFile> files{ExportFile{}};
        ExportProgress progress;
        const auto exportErr = exportAudio(
            song, seq, midFailOpts, Normalisation{}, files,
            [](const std::filesystem::path&,
               std::uint64_t) -> std::expected<std::unique_ptr<AudioSink>, std::string> {
                return std::make_unique<NullSink>();
            },
            progress);
        REQUIRE_FALSE(exportErr.has_value());
        CHECK(exportErr.error() == "mid-stream read error");
    }
}
