// SPDX-License-Identifier: AGPL-3.0-or-later
// The meters (ADR-0386): the ring the audio thread fills, the analysis a
// meter works out from it, and a player's meters of its master, buses and
// tracks.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sample_ring.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/transient_curve.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::ChainSyntax;
using ghostnote::audio::formatChainPlace;
using ghostnote::audio::formatMeterPoint;
using ghostnote::audio::kSpectrumBands;
using ghostnote::audio::LoudnessMeter;
using ghostnote::audio::Meter;
using ghostnote::audio::MeterAnalysis;
using ghostnote::audio::MeterPoint;
using ghostnote::audio::MeterPointError;
using ghostnote::audio::MeterReading;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::parseChainPlace;
using ghostnote::audio::parseMeterPoint;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::SampleRing;
using ghostnote::audio::Sequence;
using ghostnote::audio::spectrumCentre;
using ghostnote::core::Beat;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::RigBlock;
using ghostnote::core::RigBlockId;
using ghostnote::core::RigCable;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;

namespace {

constexpr double kRate = 48000.0;
constexpr double kInfinity = std::numeric_limits<double>::infinity();

// `n` interleaved stereo frames of a sine on each side: `frequency`,
// `amplitude`, the right `turn` radians after the left (and `rightSign`
// times it).
std::vector<float> stereoSine(double frequency, double amplitude, std::size_t n, double turn = 0.0,
                              double start = 0.0) {
    std::vector<float> out(2 * n);
    for (std::size_t i = 0; i < n; ++i) {
        const double phase =
            (2.0 * std::numbers::pi * frequency * static_cast<double>(i) / kRate) + start;
        out[2 * i] = static_cast<float>(amplitude * std::sin(phase));
        out[(2 * i) + 1] = static_cast<float>(amplitude * std::sin(phase + turn));
    }
    return out;
}

// `frames` faded in and out over `fade` frames (a raised cosine), so that
// no edge rings past its peak between samples.
std::vector<float> faded(std::vector<float> frames, std::size_t fade) {
    const std::size_t n = frames.size() / 2;
    for (std::size_t i = 0; i < fade; ++i) {
        const auto gain =
            static_cast<float>(0.5 - (0.5 * std::cos(std::numbers::pi * static_cast<double>(i) /
                                                     static_cast<double>(fade))));
        for (const std::size_t at : {i, n - 1 - i}) {
            frames[2 * at] *= gain;
            frames[(2 * at) + 1] *= gain;
        }
    }
    return frames;
}

double decibels(double factor) {
    return 20.0 * std::log10(factor);
}

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// An organ (mono) and a guitar over two measures, quiet enough that the
// master's soft limiter leaves them as they are.
Song duo() {
    Song s;
    s.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    s.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}, {Staff{}}));
    s.appendMeasures(2);
    for (std::size_t m = 0; m < 2; ++m) {
        s.track(0).staff(0).measure(m).voices[0].beats = {
            beat(NoteValue::Quarter, {60}), beat(NoteValue::Quarter, {64}),
            beat(NoteValue::Quarter, {67}), beat(NoteValue::Quarter, {72})};
        s.track(1).staff(0).measure(m).voices[0].beats = {beat(NoteValue::Half, {40, 47}),
                                                          beat(NoteValue::Half, {45, 52})};
    }
    s.track(0).setMix(TrackMix{.volume = 0.5, .pan = -0.5});
    s.track(1).setMix(TrackMix{.volume = 0.5, .pan = 0.3});
    return s;
}

RigBlock blockOf(RigBlockId id, EffectKind kind, std::vector<RigCable> from = {}) {
    return {.id = id, .effect = Effect::of(kind), .from = std::move(from)};
}

// A utility of `gain` dB as block `id`.
RigBlock gainOf(RigBlockId id, double gain, std::vector<RigCable> from = {}) {
    RigBlock block = blockOf(id, EffectKind::Utility, std::move(from));
    block.effect.values[ghostnote::core::UtilityParameter::kGain] = gain;
    return block;
}

ghostnote::core::Rig rigOf(std::vector<RigBlock> blocks, ghostnote::core::RigId id = 1) {
    ghostnote::core::Rig rig{.id = id, .name = "Rig", .blocks = std::move(blocks)};
    for (const RigBlock& block : rig.blocks) {
        rig.nextBlock = std::max(rig.nextBlock, block.id + 1);
    }
    return rig;
}

// A meter of each of `points`, all of which must be given.
std::vector<Meter> metersOf(Player& player, const std::vector<MeterPoint>& points) {
    std::vector<Meter> meters;
    for (const MeterPoint& point : points) {
        std::optional<Meter> meter = player.meter(point);
        REQUIRE(meter.has_value());
        CHECK(meter->point() == point);
        meters.push_back(std::move(*meter));
    }
    return meters;
}

// Plays `frames` of `player` in blocks of `block`, reading each of `meters`
// every `every` blocks; returns what it played, interleaved.
std::vector<float> play(Player& player, std::size_t frames, std::size_t block,
                        std::span<Meter> meters, std::size_t every = 1) {
    std::vector<float> left(block);
    std::vector<float> right(block);
    std::vector<float> out;
    std::size_t blocks = 0;
    for (std::size_t done = 0; done < frames;) {
        const std::size_t n = std::min(block, frames - done);
        player.render(std::span(left).first(n), std::span(right).first(n));
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(left[i]);
            out.push_back(right[i]);
        }
        done += n;
        if (++blocks % every == 0) {
            for (Meter& meter : meters) {
                static_cast<void>(meter.read());
            }
        }
    }
    return out;
}

} // namespace

// ---- The ring ---------------------------------------------------------

TEST_CASE("Meter ring: stereo frames in order, mono on both sides, silence",
          "[audio][meters][ring]") {
    SampleRing ring(16);
    const std::vector<float> left{1.0f, 2.0f};
    const std::vector<float> right{-1.0f, -2.0f};
    CHECK(ring.writeFrames(left, right, 2) == 2);
    CHECK(ring.writeFrames(left, {}, 2) == 2);
    CHECK(ring.writeFrames({}, {}, 1) == 1);
    std::vector<float> out(16);
    REQUIRE(ring.read(out) == 10);
    CHECK(std::vector<float>(out.begin(), out.begin() + 10) ==
          std::vector<float>{1.0f, -1.0f, 2.0f, -2.0f, 1.0f, 1.0f, 2.0f, 2.0f, 0.0f, 0.0f});
}

TEST_CASE("Meter ring: frames go round the ring in order, whole", "[audio][meters][ring]") {
    // 16 samples, 8 frames; blocks of 5 frames wrap at a different place
    // each time round.
    SampleRing ring(16);
    float next = 1.0f;
    float expected = 1.0f;
    std::vector<float> left(5);
    std::vector<float> right(5);
    std::vector<float> out(16);
    for (int round = 0; round < 50; ++round) {
        for (std::size_t i = 0; i < 5; ++i) {
            left[i] = next;
            right[i] = -next;
            next += 1.0f;
        }
        REQUIRE(ring.writeFrames(left, right, 5) == 5);
        const std::size_t got = ring.read(out);
        REQUIRE(got == 10);
        for (std::size_t i = 0; i < got; i += 2) {
            CHECK(out[i] == expected);
            CHECK(out[i + 1] == -expected);
            expected += 1.0f;
        }
    }
    CHECK(ring.dropped() == 0);
}

TEST_CASE("Meter ring: a reader that falls behind misses the newest frames, counted",
          "[audio][meters][ring]") {
    SampleRing ring(16);
    const std::vector<float> frames{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    // Room for 8 frames: the first 8 go in, the last 2 are dropped.
    CHECK(ring.writeFrames(frames, frames, 10) == 8);
    CHECK(ring.dropped() == 4);
    CHECK(ring.writeFrames(frames, frames, 3) == 0);
    CHECK(ring.dropped() == 10);
    std::vector<float> out(16);
    REQUIRE(ring.read(out) == 16);
    CHECK(out[14] == 8.0f);
    // Read, it takes frames again where the producer is.
    CHECK(ring.writeFrames(frames, frames, 2) == 2);
    REQUIRE(ring.read(out) == 4);
    CHECK(out[0] == 1.0f);
}

TEST_CASE("Meter ring: skipTo() drops what came before a mark, never what came after",
          "[audio][meters][ring]") {
    SampleRing ring(64);
    const std::vector<float> frames{1, 2, 3, 4};
    REQUIRE(ring.writeFrames(frames, frames, 4) == 4);
    const std::size_t mark = ring.written();
    REQUIRE(ring.writeFrames(frames, {}, 3) == 3);
    ring.skipTo(mark);
    CHECK(ring.available() == 6);
    ring.skipTo(mark - 2); // already read past: nothing more skipped
    CHECK(ring.available() == 6);
    std::vector<float> out(64);
    REQUIRE(ring.read(out) == 6);
    CHECK(out[0] == 1.0f);
    CHECK(out[5] == 3.0f);
    ring.skipTo(ring.written() + 100); // beyond what was written: nothing
    CHECK(ring.available() == 0);
}

TEST_CASE("Meter ring: one thread writes while another reads, nothing torn",
          "[audio][meters][ring][threads]") {
    // The producer writes numbered frames in blocks of various sizes, the
    // consumer reads in its own: every frame arrives whole, in order, and
    // the frames read and dropped add up to those written. Clean under
    // ThreadSanitizer.
    SampleRing ring(512);
    constexpr std::size_t kFrames = 200000;
    std::atomic<bool> done{false};
    std::thread producer([&ring, &done] {
        std::array<float, 97> left{};
        std::array<float, 97> right{};
        float value = 1.0f;
        for (std::size_t written = 0, k = 0; written < kFrames; ++k) {
            const std::size_t n = std::min<std::size_t>(1 + ((k * 37) % 97), kFrames - written);
            for (std::size_t i = 0; i < n; ++i) {
                left[i] = value;
                right[i] = -value;
                value += 1.0f;
            }
            static_cast<void>(
                ring.writeFrames(std::span(left).first(n), std::span(right).first(n), n));
            written += n;
        }
        done.store(true, std::memory_order_release);
    });
    std::size_t read = 0;
    float last = 0.0f;
    bool whole = true;
    bool ordered = true;
    std::array<float, 2 * 61> out{};
    for (;;) {
        const bool finished = done.load(std::memory_order_acquire);
        const std::size_t got = ring.read(out);
        for (std::size_t i = 0; i < got; i += 2) {
            whole = whole && out[i + 1] == -out[i];
            ordered = ordered && out[i] > last;
            last = out[i];
        }
        read += got / 2;
        if (finished && got == 0) {
            break;
        }
    }
    producer.join();
    CHECK(whole);
    CHECK(ordered);
    CHECK(read + (ring.dropped() / 2) == kFrames);
}

// ---- The analysis -----------------------------------------------------

TEST_CASE("Meter analysis: the stereo correlation of +1, 0 and -1", "[audio][meters]") {
    const auto correlationOf = [](const std::vector<float>& frames) {
        MeterAnalysis analysis(kRate);
        analysis.add(frames);
        return analysis.take().correlation;
    };
    constexpr std::size_t kN = 24000;
    CHECK_THAT(correlationOf(stereoSine(440.0, 0.5, kN)), WithinAbs(1.0, 1e-9));
    CHECK_THAT(correlationOf(stereoSine(440.0, 0.5, kN, std::numbers::pi)), WithinAbs(-1.0, 1e-9));
    // A quarter turn apart over a whole number of cycles in 400 ms.
    CHECK_THAT(correlationOf(stereoSine(440.0, 0.5, kN, std::numbers::pi / 2.0)),
               WithinAbs(0.0, 1e-3));
    // Silence, or one side silent: nothing to correlate.
    CHECK(correlationOf(std::vector<float>(2 * kN, 0.0f)) == 0.0);
    std::vector<float> oneSide = stereoSine(440.0, 0.5, kN);
    for (std::size_t i = 1; i < oneSide.size(); i += 2) {
        oneSide[i] = 0.0f;
    }
    CHECK(correlationOf(oneSide) == 0.0);
    // Over the last 400 ms only: opposed sides after the same ones.
    MeterAnalysis analysis(kRate);
    analysis.add(stereoSine(440.0, 0.5, kN));
    analysis.add(stereoSine(440.0, 0.5, kN, std::numbers::pi));
    CHECK_THAT(analysis.take().correlation, WithinAbs(-1.0, 1e-9));
}

TEST_CASE("Meter analysis: loudness as the export measures it", "[audio][meters]") {
    // EBU Tech 3341's first case: 1 kHz at -23 dBFS on both sides reads
    // -23 LUFS, momentary, short-term and integrated.
    const double amplitude = std::pow(10.0, -23.0 / 20.0);
    const std::vector<float> frames = stereoSine(1000.0, amplitude, 4 * 48000);
    MeterAnalysis analysis(kRate);
    // In blocks as a meter would get them.
    for (std::size_t at = 0; at < frames.size(); at += 2 * 777) {
        analysis.add(
            std::span(frames).subspan(at, std::min<std::size_t>(2 * 777, frames.size() - at)));
    }
    const MeterReading reading = analysis.take();
    CHECK_THAT(reading.momentary, WithinAbs(-23.0, 0.05));
    CHECK_THAT(reading.shortTerm, WithinAbs(-23.0, 0.05));
    CHECK_THAT(reading.integrated, WithinAbs(-23.0, 0.05));
    // The export's own meter on the same frames: the same numbers.
    LoudnessMeter exported(kRate);
    exported.add(frames);
    CHECK(reading.integrated == exported.integrated());
    CHECK(reading.momentary == exported.momentary());
    CHECK(reading.shortTerm == exported.shortTerm());
    CHECK(reading.frames == 4 * 48000);

    // Under 400 ms and 3 s, nothing yet.
    MeterAnalysis fresh(kRate);
    fresh.add(stereoSine(1000.0, amplitude, 12000));
    const MeterReading early = fresh.take();
    CHECK(early.momentary == -kInfinity);
    CHECK(early.shortTerm == -kInfinity);
    CHECK(early.integrated == -kInfinity);
}

TEST_CASE("Meter analysis: peaks since the last reading, held since the start", "[audio][meters]") {
    // A quarter-rate sine 45 degrees off its peaks: its samples reach 0.354,
    // its true peak 0.5 (ADR-0348's test signal).
    MeterAnalysis analysis(kRate);
    analysis.add(faded(stereoSine(12000.0, 0.5, 4800, 0.0, std::numbers::pi / 4.0), 480));
    const MeterReading loud = analysis.take();
    CHECK_THAT(loud.peak, WithinAbs(decibels(0.5 * std::sqrt(0.5)), 0.01));
    CHECK_THAT(loud.truePeak, WithinAbs(decibels(0.5), 0.05));
    analysis.add(faded(stereoSine(1000.0, 0.1, 4800), 480));
    const MeterReading quieter = analysis.take();
    CHECK_THAT(quieter.peak, WithinAbs(-20.0, 0.01));
    CHECK(quieter.truePeak < -19.0);
    CHECK(quieter.peakHeld == loud.peak);
    CHECK(quieter.truePeakHeld == loud.truePeak);
    analysis.add(std::vector<float>(9600, 0.0f));
    analysis.missed(100);
    const MeterReading silent = analysis.take();
    CHECK(silent.peak == -kInfinity);
    CHECK(silent.dropped == 100);
    CHECK(silent.frames == 4800 + 4800 + 4800);
}

TEST_CASE("Meter analysis: the spectrum peaks at test tones", "[audio][meters]") {
    std::array<float, kSpectrumBands> bands{};
    const auto loudest = [&bands] {
        return static_cast<std::size_t>(std::ranges::max_element(bands) - bands.begin());
    };
    CHECK_THAT(spectrumCentre(17), WithinAbs(1000.0, 1e-9));
    CHECK_THAT(spectrumCentre(0), WithinAbs(19.69, 0.01));
    CHECK_THAT(spectrumCentre(30), WithinAbs(20158.7, 0.1));

    SECTION("1 kHz at -6 dBFS") {
        MeterAnalysis analysis(kRate);
        analysis.add(stereoSine(1000.0, 0.5, 16384));
        analysis.spectrum(bands);
        CHECK(loudest() == 17);
        CHECK_THAT(bands[17], WithinAbs(-6.02, 0.1));
        for (std::size_t b = 0; b < kSpectrumBands; ++b) {
            if (b != 17) {
                INFO("band " << b);
                CHECK(bands[b] < bands[17] - 40.0f);
            }
        }
    }
    SECTION("100 Hz and 5 kHz, each in its band") {
        std::vector<float> frames = stereoSine(100.0, 0.25, 16384);
        const std::vector<float> high = stereoSine(5000.0, 0.125, 16384);
        for (std::size_t i = 0; i < frames.size(); ++i) {
            frames[i] += high[i];
        }
        MeterAnalysis analysis(kRate);
        analysis.add(frames);
        analysis.spectrum(bands);
        CHECK_THAT(bands[7], WithinAbs(decibels(0.25), 0.2));
        CHECK_THAT(bands[24], WithinAbs(decibels(0.125), 0.2));
        CHECK(bands[7] > bands[6] + 20.0f);
        CHECK(bands[7] > bands[8] + 20.0f);
        CHECK(bands[24] > bands[23] + 20.0f);
        CHECK(bands[24] > bands[25] + 20.0f);
    }
    SECTION("the sides' mean: opposed sides cancel") {
        MeterAnalysis analysis(kRate);
        analysis.add(stereoSine(1000.0, 0.5, 16384, std::numbers::pi));
        analysis.spectrum(bands);
        CHECK(bands[17] < -100.0f);
    }
    SECTION("the last frames only, at 44.1 kHz too") {
        MeterAnalysis analysis(44100.0);
        analysis.add(stereoSine(1000.0, 0.5, 44100));
        std::vector<float> later(2 * 16384);
        for (std::size_t i = 0; i < 16384; ++i) {
            later[2 * i] = later[(2 * i) + 1] = static_cast<float>(
                0.5 * std::sin(2.0 * std::numbers::pi * 250.0 * static_cast<double>(i) / 44100.0));
        }
        analysis.add(later);
        analysis.spectrum(bands);
        CHECK(loudest() == 11); // 250 Hz
        CHECK(bands[17] < -60.0f);
    }
}

// ---- A player's meters -----------------------------------------------

TEST_CASE("Meters: the master reads what the render exports", "[audio][meters]") {
    // The loudness the meter of the master reads while playing is the one
    // render-audio reports for the file (ADR-0348): the same samples.
    const Song song = duo();
    const Sequence sequence(song);
    OfflineRenderer renderer(song, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.5});
    const std::vector<float> rendered = renderer.renderRest();
    LoudnessMeter exported(kRate);
    exported.add(rendered);
    ghostnote::audio::TruePeakMeter truePeak;
    truePeak.add(rendered);

    Player player(kRate, 512);
    player.load(song, sequence);
    std::optional<Meter> master = player.meter(MeterPoint::master());
    REQUIRE(master.has_value());
    CHECK(master->point() == MeterPoint::master());
    player.play();
    std::vector<Meter> meters;
    meters.push_back(std::move(*master));
    const std::vector<float> played = play(player, rendered.size() / 2, 300, meters);
    REQUIRE(played == rendered);
    const MeterReading reading = meters[0].read();
    CHECK(reading.frames == rendered.size() / 2);
    CHECK(reading.dropped == 0);
    CHECK(std::isfinite(exported.integrated()));
    CHECK_THAT(reading.integrated, WithinAbs(exported.integrated(), 1e-9));
    CHECK_THAT(reading.truePeakHeld,
               WithinAbs(decibels(static_cast<double>(truePeak.peak())), 0.05));
    CHECK(reading.effects == 0);
}

TEST_CASE("Meters: a track before its fader, the buses' returns, silence where nothing plays",
          "[audio][meters]") {
    Song song = duo();
    // The organ sends to the reverb, whose bus holds a utility; nothing goes
    // to the delay.
    song.track(0).setSends({.reverb = 1.0});
    Effect quieter = Effect::of(EffectKind::Utility);
    quieter.values[ghostnote::core::UtilityParameter::kGain] = -6.0;
    song.setEffects(ChainPlace::ofBus(Bus::Reverb), {quieter});
    // A limiter on the guitar, driven, so that it takes something off.
    using L = ghostnote::core::LimiterParameter;
    Effect limiter = Effect::of(EffectKind::Limiter);
    limiter.values[L::kGain] = 18.0;
    limiter.values[L::kCeiling] = -12.0;
    song.setEffects(ChainPlace::ofTrack(1), {limiter});
    const Sequence sequence(song);
    Player player(kRate, 256);
    player.load(song, sequence);
    std::vector<Meter> meters;
    for (const MeterPoint point :
         {MeterPoint::ofTrack(0), MeterPoint::ofTrack(1), MeterPoint::ofBus(Bus::Reverb),
          MeterPoint::ofBus(Bus::Delay), MeterPoint::ofTrack(7)}) {
        std::optional<Meter> meter = player.meter(point);
        REQUIRE(meter.has_value());
        meters.push_back(std::move(*meter));
    }
    player.play();
    // Read every ten blocks: a reading carries the deepest reduction since
    // the last one, so the last reading covers the last blocks.
    static_cast<void>(play(player, 48000, 256, meters, 10));
    std::vector<MeterReading> readings;
    for (Meter& meter : meters) {
        readings.push_back(meter.read());
    }
    // Every meter got every frame, whether or not its point played.
    for (const MeterReading& reading : readings) {
        CHECK(reading.frames == 48000);
    }
    // The organ is mono: the same on both sides, before its pan.
    CHECK(std::isfinite(readings[0].momentary));
    CHECK_THAT(readings[0].correlation, WithinAbs(1.0, 1e-9));
    // The guitar's limiter holds it at -12 dB, and says how much it takes.
    CHECK(readings[1].peakHeld < -11.9);
    CHECK(readings[1].effects == 1);
    CHECK(readings[1].gainReduction[0] > 0.0f);
    // The reverb bus returns the organ, the delay bus nothing.
    CHECK(std::isfinite(readings[2].momentary));
    CHECK(readings[2].effects == 1);
    CHECK(readings[3].momentary == -kInfinity);
    CHECK(readings[3].peakHeld == -kInfinity);
    // No such track: silence.
    CHECK(readings[4].peakHeld == -kInfinity);
}

TEST_CASE("Meters: a chain's identifiers name whose gain reduction a reading carries",
          "[audio][meters]") {
    // A utility then a driven limiter on the guitar, numbered 5 and 9
    // (ADR-0415): the reading's second place is the limiter's, effect 9.
    Song song = duo();
    using L = ghostnote::core::LimiterParameter;
    Effect utility = Effect::of(EffectKind::Utility);
    utility.id = 5;
    Effect limiter = Effect::of(EffectKind::Limiter);
    limiter.id = 9;
    limiter.values[L::kGain] = 18.0;
    limiter.values[L::kCeiling] = -12.0;
    song.setEffects(ChainPlace::ofTrack(1), {utility, limiter});
    Player player(kRate, 256);
    std::array<ghostnote::core::EffectId, ghostnote::audio::kMeteredEffects> ids{};
    CHECK(player.effectIds(ChainPlace::ofTrack(1), ids) == 0); // nothing loaded
    const Sequence sequence(song);
    player.load(song, sequence);
    REQUIRE(player.effectIds(ChainPlace::ofTrack(1), ids) == 2);
    CHECK(ids[0] == 5);
    CHECK(ids[1] == 9);
    CHECK(MeterPoint::ofTrack(1).place() == ChainPlace::ofTrack(1));
    CHECK(MeterPoint::ofBus(Bus::Delay).place() == ChainPlace::ofBus(Bus::Delay));
    CHECK(MeterPoint::master().place() == ChainPlace::ofBus(Bus::Master));
    // As far as the span goes; none for a chain the song has not, or one
    // without effects.
    std::array<ghostnote::core::EffectId, 1> one{};
    CHECK(player.effectIds(ChainPlace::ofTrack(1), one) == 2);
    CHECK(one[0] == 5);
    CHECK(player.effectIds(ChainPlace::ofTrack(7), ids) == 0);
    CHECK(player.effectIds(ChainPlace::ofBus(Bus::Master), ids) == 0);

    std::vector<Meter> meters;
    meters.push_back(*player.meter(MeterPoint::ofTrack(1)));
    player.play();
    static_cast<void>(play(player, 24000, 256, meters, 10));
    const MeterReading reading = meters[0].read();
    REQUIRE(reading.effects == 2);
    CHECK(reading.gainReduction[0] == 0.0f);
    CHECK(reading.gainReduction[1] > 0.0f);
}

TEST_CASE("Meters: points inside a chain, before and after an effect, follow it",
          "[audio][meters]") {
    // On the guitar, a utility 12 dB down (id 3) then one 6 dB up (id 8)
    // (ADR-0424): before 3 is the guitar as it plays, after 3 and before 8
    // the same frames 12 dB down, after 8 the chain's own point.
    using U = ghostnote::core::UtilityParameter;
    const ChainPlace guitar = ChainPlace::ofTrack(1);
    Effect down = Effect::of(EffectKind::Utility);
    down.id = 3;
    down.values[U::kGain] = -12.0;
    Effect up = Effect::of(EffectKind::Utility);
    up.id = 8;
    up.values[U::kGain] = 6.0;
    Song song = duo();
    song.setEffects(guitar, {down, up});
    CHECK(MeterPoint::before(guitar, 3).place() == guitar);
    CHECK(MeterPoint::after(ChainPlace::ofBus(Bus::Master), 2).place() ==
          ChainPlace::ofBus(Bus::Master));
    CHECK(MeterPoint::of(guitar) == MeterPoint::ofTrack(1));
    CHECK_FALSE(MeterPoint::of(guitar).insideChain());
    CHECK(MeterPoint::before(guitar, 3).insideChain());
    CHECK_FALSE(MeterPoint::before(guitar, 3) == MeterPoint::after(guitar, 3));

    const Sequence sequence(song);
    Player player(kRate, 256);
    player.load(song, sequence);
    std::vector<Meter> meters;
    for (const MeterPoint point :
         {MeterPoint::before(guitar, 3), MeterPoint::after(guitar, 3),
          MeterPoint::before(guitar, 8), MeterPoint::after(guitar, 8), MeterPoint::ofTrack(1),
          MeterPoint::before(guitar, 5), MeterPoint::before(ChainPlace::ofTrack(0), 3)}) {
        std::optional<Meter> meter = player.meter(point);
        REQUIRE(meter.has_value());
        CHECK(meter->point() == point);
        meters.push_back(std::move(*meter));
    }
    player.play();
    static_cast<void>(play(player, 48000, 256, meters, 4));
    std::vector<MeterReading> r;
    for (Meter& meter : meters) {
        r.push_back(meter.read());
    }
    for (std::size_t i = 0; i < r.size(); ++i) {
        CHECK(r[i].frames == 48000); // every frame, whether or not it played
        // No reduction inside a chain; the chain's own point carries its two.
        CHECK(r[i].effects == (i == 4 ? 2U : 0U));
    }
    REQUIRE(std::isfinite(r[0].peakHeld));
    CHECK_THAT(r[1].peakHeld, WithinAbs(r[0].peakHeld - 12.0, 0.01));
    CHECK(r[2].peakHeld == r[1].peakHeld); // the same frames
    CHECK_THAT(r[3].peakHeld, WithinAbs(r[0].peakHeld - 6.0, 0.01));
    CHECK(r[3].peakHeld == r[4].peakHeld);
    CHECK(r[3].integrated == r[4].integrated);
    CHECK(r[5].peakHeld == -kInfinity); // no effect 5 in that chain
    CHECK(r[6].peakHeld == -kInfinity); // the organ's chain holds no effect

    // The same effects the other way round, the song loaded again: the
    // points follow the effects, not their places.
    Song turned = song;
    turned.setEffects(guitar, {up, down});
    player.load(turned, Sequence(turned));
    static_cast<void>(play(player, 4800, 256, meters, 4));
    for (Meter& meter : meters) {
        static_cast<void>(meter.read());
    }
    player.seek(0.0);
    player.play();
    std::vector<Meter> again;
    for (const MeterPoint point : {MeterPoint::before(guitar, 3), MeterPoint::before(guitar, 8)}) {
        again.push_back(*player.meter(point));
    }
    static_cast<void>(play(player, 24000, 256, again, 4));
    const MeterReading before3 = again[0].read();
    const MeterReading before8 = again[1].read();
    REQUIRE(std::isfinite(before8.peakHeld));
    CHECK_THAT(before3.peakHeld, WithinAbs(before8.peakHeld + 6.0, 0.01));
}

TEST_CASE("Meters: points in a rig, around a block on each of its paths", "[audio][meters][rig]") {
    // The organ, mono, split whole to a path 12 dB down and one 6 dB up, and
    // mixed; its own chain holds an effect of the same identifier as a block
    // (ADR-0448). In blocks of 300, over a chunk of the rig's.
    const ChainPlace organ = ChainPlace::ofTrack(0);
    Song song = duo();
    song.setRigs(
        0, {rigOf({blockOf(1, EffectKind::Split, {RigCable::ofInput()}),
                   gainOf(2, -12.0, {{.from = 1}}), gainOf(3, 6.0, {{.from = 1, .fromPort = 1}}),
                   blockOf(4, EffectKind::Mix, {{.from = 2}, {.from = 3, .toPort = 1}}),
                   gainOf(5, -3.0, {{.from = 4}})})});
    Effect own = Effect::of(EffectKind::Utility);
    own.id = 2;
    own.values[ghostnote::core::UtilityParameter::kGain] = -20.0;
    song.setEffects(organ, {own});
    CHECK(MeterPoint::beforeBlock(0, 1, 2).insideRig());
    CHECK_FALSE(MeterPoint::beforeBlock(0, 1, 2).insideChain());
    CHECK_FALSE(MeterPoint::beforeBlock(0, 1, 2) == MeterPoint::before(organ, 2));
    CHECK(MeterPoint::rigOutput(0, 1).place() == organ);

    Player player(kRate, 300);
    player.load(song, Sequence(song));
    std::vector<Meter> meters =
        metersOf(player, {MeterPoint::rigInput(0, 1), MeterPoint::beforeBlock(0, 1, 1),
                          MeterPoint::afterBlock(0, 1, 1), MeterPoint::beforeBlock(0, 1, 2),
                          MeterPoint::afterBlock(0, 1, 2), MeterPoint::beforeBlock(0, 1, 3),
                          MeterPoint::afterBlock(0, 1, 3), MeterPoint::beforeBlock(0, 1, 4),
                          MeterPoint::afterBlock(0, 1, 4), MeterPoint::afterBlock(0, 1, 5),
                          MeterPoint::rigOutput(0, 1), MeterPoint::before(organ, 2),
                          MeterPoint::after(organ, 2), MeterPoint::ofTrack(0)});
    player.play();
    static_cast<void>(play(player, 48000, 300, meters, 4));
    std::vector<MeterReading> r;
    for (Meter& meter : meters) {
        r.push_back(meter.read());
        CHECK(r.back().frames == 48000);
        CHECK(r.back().dropped == 0);
    }
    const double in = r[0].peakHeld;
    REQUIRE(std::isfinite(in));
    CHECK(r[1].peakHeld == in);
    CHECK(r[2].peakHeld == in); // a split's first output, whole
    CHECK(r[3].peakHeld == in);
    CHECK_THAT(r[4].peakHeld, WithinAbs(in - 12.0, 0.01));
    CHECK(r[5].peakHeld == in);
    CHECK_THAT(r[6].peakHeld, WithinAbs(in + 6.0, 0.01));
    // Mono paths into a mix: half of each on either side.
    const double mixed =
        in + decibels(0.5 * (std::pow(10.0, -12.0 / 20.0) + std::pow(10.0, 6.0 / 20.0)));
    CHECK_THAT(r[7].peakHeld, WithinAbs(mixed, 0.01));
    CHECK_THAT(r[8].peakHeld, WithinAbs(mixed, 0.01));
    CHECK_THAT(r[9].peakHeld, WithinAbs(mixed - 3.0, 0.01));
    CHECK(r[10].peakHeld == r[9].peakHeld);
    CHECK(r[10].integrated == r[9].integrated);
    CHECK(r[11].peakHeld == r[10].peakHeld); // the rig's output reaches the chain
    CHECK_THAT(r[12].peakHeld, WithinAbs(mixed - 23.0, 0.01));
    CHECK(r[13].peakHeld == r[12].peakHeld);
    for (std::size_t i = 0; i < r.size(); ++i) {
        const std::size_t carried = i == 10 ? 5 : i == 13 ? 1 : 0;
        CHECK(r[i].effects == carried);
    }
    CHECK(r[10].blocks[0] == 1);
    CHECK(r[10].blocks[4] == 5);
    CHECK(r[13].blocks[0] == 0); // the chain's effects are named by effectIds()
}

TEST_CASE("Meters: a rig's input after its trim, its blocks at the width they run at",
          "[audio][meters][rig]") {
    // A delay makes two sides of the mono organ, half on each; an overdrive
    // sums them again.
    Song song = duo();
    ghostnote::core::Rig rig =
        rigOf({gainOf(1, 0.0), blockOf(2, EffectKind::Delay), blockOf(3, EffectKind::Overdrive)});
    rig.blocks[1].effect.values[ghostnote::core::DelayParameter::kMix] = 0.0;
    song.setRigs(0, {rig});
    const std::vector<MeterPoint> points{
        MeterPoint::rigInput(0, 1), MeterPoint::afterBlock(0, 1, 1),
        MeterPoint::beforeBlock(0, 1, 2), MeterPoint::afterBlock(0, 1, 2),
        MeterPoint::beforeBlock(0, 1, 3)};
    const auto peaks = [&points](const Song& played) {
        Player player(kRate, 256);
        player.load(played, Sequence(played));
        std::vector<Meter> meters = metersOf(player, points);
        player.play();
        static_cast<void>(play(player, 24000, 256, meters, 4));
        std::vector<double> held;
        for (Meter& meter : meters) {
            held.push_back(meter.read().peakHeld);
        }
        return held;
    };
    const std::vector<double> flat = peaks(song);
    REQUIRE(std::isfinite(flat[0]));
    CHECK(flat[1] == flat[0]);
    CHECK_THAT(flat[2], WithinAbs(flat[0] + decibels(0.5), 0.01));
    CHECK_THAT(flat[3], WithinAbs(flat[2], 0.01));
    CHECK_THAT(flat[4], WithinAbs(flat[0], 0.01));

    rig.trim = -6.0;
    song.setRigs(0, {rig});
    CHECK_THAT(peaks(song)[0], WithinAbs(flat[0] - 6.0, 0.01));
}

TEST_CASE("Meters: a rig's output carries what each of its blocks takes off",
          "[audio][meters][rig]") {
    // A gate shut to its range of 10 dB, a compressor and a limiter.
    using G = ghostnote::core::GateParameter;
    using C = ghostnote::core::CompressorParameter;
    using L = ghostnote::core::LimiterParameter;
    RigBlock gate = blockOf(6, EffectKind::Gate);
    gate.effect.values[G::kMode] = static_cast<double>(ghostnote::core::GateMode::Level);
    gate.effect.values[G::kThreshold] = 0.0;
    gate.effect.values[G::kRange] = -10.0;
    RigBlock compressor = blockOf(3, EffectKind::Compressor);
    compressor.effect.values[C::kThreshold] = -40.0;
    RigBlock limiter = blockOf(9, EffectKind::Limiter);
    limiter.effect.values[L::kCeiling] = -24.0;
    limiter.effect.values[L::kGain] = 12.0;

    // The engine alone, on a sine: the same compressor in a chain takes off
    // the same.
    ghostnote::audio::Rig engine(rigOf({gate, compressor, limiter}), kRate, false);
    const Effect alone = compressor.effect;
    ghostnote::audio::EffectChain chain(std::span<const Effect>(&alone, 1), kRate);
    ghostnote::audio::EffectTap tap;
    tap.after = true;
    std::vector<float> held(256);
    std::vector<float> heldRight(256);
    const auto shut = static_cast<float>(std::pow(10.0, -10.0 / 20.0));
    for (std::size_t b = 0; b < 40; ++b) {
        std::vector<float> left(256);
        for (std::size_t i = 0; i < left.size(); ++i) {
            const double phase =
                2.0 * std::numbers::pi * 220.0 * static_cast<double>((256 * b) + i) / kRate;
            left[i] = static_cast<float>(0.5 * std::sin(phase));
        }
        std::vector<float> other = left;
        for (float& x : other) {
            x *= shut; // as the gate leaves it
        }
        tap.left = held;
        tap.right = heldRight;
        tap.frames = 0;
        REQUIRE(engine.tap(tap, 0));
        engine.process(left, {});
        engine.untap();
        chain.process(other, {});
        CHECK(tap.frames == 256);
        CHECK(std::ranges::equal(held, left));
        REQUIRE(engine.reductions().size() == 3);
        CHECK_THAT(static_cast<double>(engine.reductions()[0][0]), WithinAbs(10.0, 0.01));
        CHECK_THAT(static_cast<double>(engine.reductions()[1][0]),
                   WithinAbs(static_cast<double>(chain.gainReduction(0)), 0.01));
    }
    CHECK(chain.gainReduction(0) > 1.0f);
    CHECK(engine.reductions()[2][0] > 1.0f);

    // And through a player's meter.
    Song song = duo();
    song.setRigs(1, {rigOf({gate, compressor, limiter})});
    Player player(kRate, 512);
    player.load(song, Sequence(song));
    std::vector<Meter> meters =
        metersOf(player, {MeterPoint::rigOutput(1, 1), MeterPoint::afterBlock(1, 1, 3)});
    player.play();
    std::vector<Meter> none;
    static_cast<void>(play(player, 4096, 512, none));
    const MeterReading reading = meters[0].read();
    REQUIRE(reading.effects == 3);
    CHECK(reading.blocks[0] == 6);
    CHECK(reading.blocks[1] == 3);
    CHECK(reading.blocks[2] == 9);
    CHECK_THAT(static_cast<double>(reading.gainReduction[0]), WithinAbs(10.0, 0.01));
    CHECK(reading.gainReduction[1] > 1.0f);
    CHECK(reading.bandReduction[1][0] == reading.gainReduction[1]);
    CHECK(reading.bands[1] == 1);
    CHECK(reading.blocks[3] == 0);
    CHECK(meters[1].read().effects == 0);

    // Bypassed while it plays, the compressor takes nothing off.
    compressor.effect.bypassed = true;
    song.setRigs(1, {rigOf({gate, compressor, limiter})});
    REQUIRE(player.updateEffects(song));
    static_cast<void>(play(player, 1024, 512, meters));
    static_cast<void>(play(player, 4096, 512, none));
    const MeterReading bypassed = meters[0].read();
    CHECK(bypassed.gainReduction[0] > 1.0f);
    CHECK(bypassed.gainReduction[1] == 0.0f);
}

TEST_CASE("Meters: a rig's points follow its track's changes of rig, the one not played silent",
          "[audio][meters][rig]") {
    Song song = duo();
    song.setRigs(0, {rigOf({gainOf(1, -6.0)}), rigOf({gainOf(1, -12.0)}, 2)});
    song.setRigChanges(0, {{.measure = 1, .rig = 2}});
    const Sequence sequence(song);
    const auto half = static_cast<std::size_t>(sequence.duration() * kRate / 2.0);
    Player player(kRate, 256);
    player.load(song, sequence);
    std::vector<Meter> meters =
        metersOf(player, {MeterPoint::afterBlock(0, 1, 1), MeterPoint::afterBlock(0, 2, 1),
                          MeterPoint::rigOutput(0, 2), MeterPoint::rigInput(0, 7)});
    player.play();
    static_cast<void>(play(player, half - 4800, 256, meters, 4));
    CHECK(std::isfinite(meters[0].read().peakHeld));
    const MeterReading asleep = meters[1].read();
    CHECK(asleep.peakHeld == -kInfinity); // asleep until the change
    CHECK(asleep.frames == half - 4800);
    CHECK(meters[2].read().effects == 1);
    static_cast<void>(play(player, 9600, 256, meters, 4));
    static_cast<void>(meters[0].read());
    static_cast<void>(play(player, 4800, 256, meters, 100));
    CHECK(meters[0].read().peak == -kInfinity);
    CHECK(std::isfinite(meters[1].read().peak));
    CHECK(std::isfinite(meters[2].read().peak));
    CHECK(meters[3].read().peakHeld == -kInfinity); // a rig the track has not
    for (Meter& meter : meters) {
        CHECK(meter.read().frames == half + 9600);
    }
}

TEST_CASE("Meters: a point around a block that went away is silent, and finds it again",
          "[audio][meters][rig]") {
    // A song loaded again while it plays, the block gone and another in its
    // place, then back somewhere else; then the rig gone.
    Song song = duo();
    song.setRigs(0, {rigOf({gainOf(1, -3.0), gainOf(2, -6.0)})});
    Player player(kRate, 256);
    player.load(song, Sequence(song));
    player.setLoop(0.0, 1.0);
    std::vector<Meter> none;
    std::vector<Meter> meters =
        metersOf(player, {MeterPoint::beforeBlock(0, 1, 2), MeterPoint::rigOutput(0, 1)});
    player.play();
    // The last readings of 0.6 s, their peaks the most of it: a song loaded
    // stops its notes, and the next starts within half a second.
    const auto readings = [&]() {
        std::array<MeterReading, 2> last;
        std::array<double, 2> peaks{-kInfinity, -kInfinity};
        for (std::size_t step = 0; step < 6; ++step) {
            static_cast<void>(play(player, 4800, 256, none));
            for (std::size_t i = 0; i < last.size(); ++i) {
                last[i] = meters[i].read();
                peaks[i] = std::max(peaks[i], last[i].peak);
            }
        }
        last[0].peak = peaks[0];
        last[1].peak = peaks[1];
        return last;
    };
    const std::array<MeterReading, 2> first = readings();
    REQUIRE(std::isfinite(first[0].peak));
    CHECK(first[1].blocks[1] == 2);

    Song edited = song;
    edited.setRigs(0, {rigOf({gainOf(1, -3.0), gainOf(5, -6.0)})});
    player.load(edited, Sequence(edited));
    const std::array<MeterReading, 2> gone = readings();
    CHECK(gone[0].peak == -kInfinity);
    CHECK(std::isfinite(gone[1].peak));
    CHECK(gone[1].blocks[1] == 5);

    edited.setRigs(0, {rigOf({gainOf(5, -6.0), gainOf(1, -3.0), gainOf(2, -6.0)})});
    player.load(edited, Sequence(edited));
    CHECK(std::isfinite(readings()[0].peak));

    edited.setRigs(0, {});
    player.load(edited, Sequence(edited));
    const std::array<MeterReading, 2> without = readings();
    CHECK(without[0].peak == -kInfinity);
    CHECK(without[1].peak == -kInfinity);
    CHECK(without[1].effects == 0);

    // Undone; paused, it falls silent and every frame still comes.
    player.load(song, Sequence(song));
    CHECK(std::isfinite(readings()[0].peak));
    const std::uint64_t before = meters[0].read().frames;
    player.pause();
    static_cast<void>(play(player, 96000, 256, meters));
    const MeterReading paused = readings()[0];
    CHECK(paused.peak == -kInfinity);
    CHECK(paused.frames == before + 124800);
}

TEST_CASE("Meters: a rig sounds the same whether or not its points are read",
          "[audio][meters][rig]") {
    Song song = duo();
    song.setRigs(0, {rigOf({blockOf(1, EffectKind::Split, {RigCable::ofInput()}),
                            blockOf(2, EffectKind::Overdrive, {{.from = 1}}),
                            blockOf(3, EffectKind::Compressor, {{.from = 1, .fromPort = 1}}),
                            blockOf(4, EffectKind::Mix, {{.from = 2}, {.from = 3, .toPort = 1}}),
                            blockOf(5, EffectKind::Delay, {{.from = 4}})})});
    const Sequence sequence(song);
    Player plain(kRate, 512);
    plain.load(song, sequence);
    Player metered(kRate, 512);
    metered.load(song, sequence);
    std::vector<MeterPoint> points{MeterPoint::rigInput(0, 1), MeterPoint::rigOutput(0, 1)};
    for (RigBlockId block = 1; block <= 5; ++block) {
        points.push_back(MeterPoint::beforeBlock(0, 1, block));
        points.push_back(MeterPoint::afterBlock(0, 1, block));
    }
    std::vector<Meter> meters = metersOf(metered, points);
    std::vector<Meter> none;
    plain.play();
    metered.play();
    const std::vector<float> one = play(plain, 48000, 512, none);
    const std::vector<float> other = play(metered, 48000, 512, meters);
    CHECK(std::ranges::equal(one, other));
}

TEST_CASE("Meters: a meter read too late misses frames and says how many", "[audio][meters]") {
    const Song song = duo();
    const Sequence sequence(song);
    Player player(kRate, 256);
    player.load(song, sequence);
    std::vector<Meter> meters;
    meters.push_back(*player.meter(MeterPoint::master()));
    player.play();
    // One second played before it reads: its ring holds about 170 ms.
    static_cast<void>(play(player, 48000, 256, meters, 1000));
    const MeterReading late = meters[0].read();
    CHECK(late.dropped > 30000);
    CHECK(late.frames + late.dropped == 48000);
    // Read in time again, it misses nothing more.
    static_cast<void>(play(player, 4800, 256, meters));
    const MeterReading again = meters[0].read();
    CHECK(again.dropped == late.dropped);
    CHECK(again.frames + again.dropped == 52800);
}

TEST_CASE("Meters: a meter let go frees its place; the next one reads only its own point",
          "[audio][meters]") {
    Song song = duo();
    const Sequence sequence(song);
    Player player(kRate, 256);
    player.load(song, sequence);
    std::vector<Meter> all;
    for (std::size_t i = 0; i < 16; ++i) {
        std::optional<Meter> meter = player.meter(MeterPoint::master());
        REQUIRE(meter.has_value());
        all.push_back(std::move(*meter));
    }
    CHECK_FALSE(player.meter(MeterPoint::master()).has_value());
    player.play();
    // The master sounds into every ring, unread; then the first meter goes
    // and one of the delay bus, which plays nothing, takes its place.
    std::vector<Meter> none;
    static_cast<void>(play(player, 4800, 256, none));
    all.erase(all.begin());
    std::optional<Meter> delay = player.meter(MeterPoint::ofBus(Bus::Delay));
    REQUIRE(delay.has_value());
    CHECK(delay->read().frames == 0); // the audio thread has not seen it yet
    static_cast<void>(play(player, 4800, 256, none));
    const MeterReading reading = delay->read();
    CHECK(reading.frames == 4800);
    CHECK(reading.peakHeld == -kInfinity);
    // A meter that outlives its player reads nothing more.
    std::optional<Meter> orphan;
    {
        Player gone(kRate, 256);
        orphan = gone.meter(MeterPoint::master());
    }
    REQUIRE(orphan.has_value());
    CHECK(orphan->read().frames == 0);
}

TEST_CASE("Meters: read on another thread while the audio thread plays",
          "[audio][meters][threads]") {
    // The audio thread renders and a reader takes the frames at its own
    // pace, letting its meters go and taking new ones, some inside a chain
    // (ADR-0424): clean under ThreadSanitizer, every frame read or counted
    // as missed.
    Song song = duo();
    Effect eq = Effect::of(EffectKind::Equalizer);
    ghostnote::core::setEqBand(
        eq.values, 4,
        {.shape = ghostnote::core::EqShape::Bell, .frequency = 300.0, .gain = 6.0, .q = 1.0});
    song.setEffects(ChainPlace::ofTrack(1), {eq});
    const ghostnote::core::EffectId id = song.track(1).effects()[0].id;
    const Sequence sequence(song);
    Player player(kRate, 256);
    player.load(song, sequence);
    player.play();
    std::atomic<bool> done{false};
    std::thread audio([&player, &done] {
        std::array<float, 256> left{};
        std::array<float, 256> right{};
        for (int block = 0; block < 2000; ++block) {
            player.render(left, right);
        }
        done.store(true, std::memory_order_release);
    });
    std::uint64_t counted = 0;
    std::size_t meters = 0;
    while (!done.load(std::memory_order_acquire)) {
        const std::array<MeterPoint, 4> points{MeterPoint::master(), MeterPoint::ofTrack(1),
                                               MeterPoint::before(ChainPlace::ofTrack(1), id),
                                               MeterPoint::after(ChainPlace::ofTrack(1), id)};
        std::optional<Meter> meter = player.meter(points[meters % points.size()]);
        REQUIRE(meter.has_value());
        std::array<float, kSpectrumBands> bands{};
        for (int i = 0; i < 20; ++i) {
            const MeterReading reading = meter->read();
            counted = std::max<std::uint64_t>(counted, reading.frames + reading.dropped);
            meter->spectrum(bands);
        }
        ++meters;
    }
    audio.join();
    CHECK(meters > 0);
    CHECK(counted <= 2000 * 256);
}

TEST_CASE("Meters: left and right sample peaks are independent and restart at each reading",
          "[audio][meters]") {
    MeterAnalysis analysis(48000.0);
    analysis.add(std::array{0.25f, -0.5f, -1.0f, 0.125f});
    const auto first = analysis.take();
    CHECK(first.leftPeak == 0.0);
    CHECK_THAT(first.rightPeak, WithinAbs(-6.0206, 0.001));
    CHECK(first.peak == first.leftPeak);
    analysis.add(std::array{0.0f, 0.25f});
    const auto next = analysis.take();
    CHECK(next.leftPeak == -std::numeric_limits<double>::infinity());
    CHECK_THAT(next.rightPeak, WithinAbs(-12.0412, 0.001));
    CHECK(next.peak == next.rightPeak);
}

TEST_CASE("Meters: a transient shaper's followers are core's, run over the frames read",
          "[audio][meters][transient-shaper]") {
    // A burst that decays, as the point before a shaper might hear it.
    constexpr std::size_t kFrames = 48000;
    std::vector<float> frames(2 * kFrames, 0.0f);
    for (std::size_t i = 4800; i < kFrames; ++i) {
        const double t = static_cast<double>(i - 4800) / kRate;
        const auto x = static_cast<float>(0.5 * std::exp(-t * 20.0) *
                                          std::sin(2.0 * std::numbers::pi * 196.0 * t));
        frames[2 * i] = frames[(2 * i) + 1] = x;
    }
    const ghostnote::audio::FollowerSettings settings{
        .speed = 100.0, .link = 100.0, .attack = 9.0, .sustain = -6.0};

    // Not asked for: nothing.
    MeterAnalysis plain(kRate);
    plain.add(frames);
    CHECK_FALSE(plain.take().followers.listening);

    // Asked for, read a block at a time as a hub does: the same as core's
    // followers run over the same frames, taking the highest each follower
    // reached and the gain furthest from none.
    MeterAnalysis analysis(kRate);
    analysis.follow(settings);
    const auto steps = ghostnote::core::TransientSteps::at(settings.speed, kRate);
    ghostnote::core::TransientFollowers followers;
    constexpr std::size_t kBlock = 1600; // 33 ms
    for (std::size_t at = 0; at < kFrames; at += kBlock) {
        const std::size_t n = std::min(kBlock, kFrames - at);
        double fastest = 0.0;
        double slowest = 0.0;
        double asked = 0.0;
        for (std::size_t i = at; i < at + n; ++i) {
            const double x = static_cast<double>(frames[2 * i]);
            ghostnote::core::advanceFollowers(followers, steps, x * x);
            fastest = std::max(fastest, followers.fast);
            slowest = std::max(slowest, followers.slow);
            const double gain =
                ghostnote::core::transientGainDb(ghostnote::core::followersDifferenceDb(followers),
                                                 settings.attack, settings.sustain);
            if (std::abs(gain) > std::abs(asked)) {
                asked = gain;
            }
        }
        analysis.add(std::span(frames).subspan(2 * at, 2 * n));
        const MeterReading reading = analysis.take();
        REQUIRE(reading.followers.listening);
        CHECK_THAT(reading.followers.fast, WithinAbs(ghostnote::core::followerDb(fastest), 1e-9));
        CHECK_THAT(reading.followers.slow, WithinAbs(ghostnote::core::followerDb(slowest), 1e-9));
        CHECK_THAT(reading.followers.gain, WithinAbs(asked, 1e-9));
    }
    // The start raised the fast follower over the slow, and the shaper asked
    // for the attack then (checked above block by block; here that it did).
    MeterAnalysis again(kRate);
    again.follow(settings);
    again.add(std::span(frames).first(2 * 6400));
    const MeterReading start = again.take();
    CHECK(start.followers.gain > 0.0);
    CHECK(start.followers.difference > ghostnote::core::kTransientDeadDb);
    // Turned off again: nothing in the reading.
    again.follow(std::nullopt);
    again.add(std::span(frames).first(2 * 1600));
    CHECK_FALSE(again.take().followers.listening);
}

TEST_CASE("Meters: parsing and formatting chain places and meter points round-trips",
          "[audio][meters]") {
    for (const ChainPlace& place :
         {ChainPlace::ofBus(Bus::Master), ChainPlace::ofBus(Bus::Reverb),
          ChainPlace::ofBus(Bus::Delay), ChainPlace::ofTrack(0), ChainPlace::ofTrack(12)}) {
        const std::string text = formatChainPlace(place);
        CHECK(parseChainPlace(text) == place);
        CHECK(parseChainPlace(text, ChainSyntax::AllowBareTrack) == place);
    }

    CHECK(parseChainPlace("0") == std::nullopt);
    CHECK(parseChainPlace("0", ChainSyntax::AllowBareTrack) == ChainPlace::ofTrack(0));
    CHECK(parseChainPlace("12", ChainSyntax::AllowBareTrack) == ChainPlace::ofTrack(12));
    for (const std::string_view bad :
         {"", "tracks", "track", "track:", "track:-1", "track:+1", "track: 1",
          "master:", "track:0:", "track:0:before:1", "99999999999999999999999"}) {
        CAPTURE(bad);
        CHECK_FALSE(parseChainPlace(bad).has_value());
        CHECK_FALSE(parseChainPlace(bad, ChainSyntax::AllowBareTrack).has_value());
    }

    const std::string maxEffectText = std::to_string(ghostnote::core::kMaxEffectId);
    const std::string pastMaxEffectText = std::to_string(ghostnote::core::kMaxEffectId + 1U);

    for (const MeterPoint& point :
         {MeterPoint::master(), MeterPoint::ofBus(Bus::Reverb), MeterPoint::ofBus(Bus::Delay),
          MeterPoint::ofTrack(0), MeterPoint::ofTrack(3),
          MeterPoint::before(ChainPlace::ofBus(Bus::Master), 1),
          MeterPoint::after(ChainPlace::ofBus(Bus::Reverb), 2),
          MeterPoint::before(ChainPlace::ofBus(Bus::Delay), 3),
          MeterPoint::after(ChainPlace::ofTrack(4), ghostnote::core::kMaxEffectId),
          MeterPoint::rigInput(3, 2), MeterPoint::rigOutput(3, 2), MeterPoint::beforeBlock(3, 2, 7),
          MeterPoint::afterBlock(3, 2, 7)}) {
        const std::string text = formatMeterPoint(point);
        REQUIRE_FALSE(text.empty());
        const auto parsed = parseMeterPoint(text);
        REQUIRE(parsed.has_value());
        CHECK(*parsed == point);
        CHECK(parseMeterPoint(text, ChainSyntax::AllowBareTrack) == point);
    }

    CHECK(formatMeterPoint(MeterPoint::master()) == "master");
    CHECK(formatMeterPoint(MeterPoint::ofBus(Bus::Reverb)) == "reverb");
    CHECK(formatMeterPoint(MeterPoint::ofBus(Bus::Delay)) == "delay");
    CHECK(formatMeterPoint(MeterPoint::ofTrack(3)) == "track:3");
    CHECK(formatMeterPoint(MeterPoint::before(ChainPlace::ofTrack(3), 5)) == "track:3:before:5");
    CHECK(formatMeterPoint(MeterPoint::after(ChainPlace::ofBus(Bus::Master), 2)) ==
          "master:after:2");
    CHECK(formatMeterPoint(MeterPoint::rigInput(3, 2)) == "track:3:rig:2:in");
    CHECK(formatMeterPoint(MeterPoint::rigOutput(3, 2)) == "track:3:rig:2:out");
    CHECK(formatMeterPoint(MeterPoint::beforeBlock(3, 2, 7)) == "track:3:rig:2:before:7");
    CHECK(formatMeterPoint(MeterPoint::afterBlock(3, 2, 7)) == "track:3:rig:2:after:7");

    // Bare track form accepted only when asked for.
    CHECK(parseMeterPoint("0") == std::unexpected(MeterPointError::Chain));
    CHECK(parseMeterPoint("0", ChainSyntax::AllowBareTrack) == MeterPoint::ofTrack(0));
    CHECK(parseMeterPoint("0:before:3", ChainSyntax::AllowBareTrack) ==
          MeterPoint::before(ChainPlace::ofTrack(0), 3));
    CHECK(parseMeterPoint("0:rig:1:in", ChainSyntax::AllowBareTrack) == MeterPoint::rigInput(0, 1));
    CHECK(parseMeterPoint("0:rig:1:after:4", ChainSyntax::AllowBareTrack) ==
          MeterPoint::afterBlock(0, 1, 4));

    // Error classification and kMaxEffectId bounds.
    for (const std::string_view badChain :
         {"", "tracks", "track", "track:", "track:-1", "track:+1", "rig:2:in"}) {
        CAPTURE(badChain);
        CHECK(parseMeterPoint(badChain) == std::unexpected(MeterPointError::Chain));
    }
    for (const std::string_view badRig :
         {"master:rig:2:in", "reverb:rig:1:out", "track:3:rig", "track:3:rig:2", "track:3:rig:0:in",
          "track:3:rig:2:before", "track:3:rig:2:in:7", "track:3:rig:2:in:",
          "track:3:rig:2:after:0", "track:3:rig:2:inside:7", "track:3:rig:2:before:7:extra"}) {
        CAPTURE(badRig);
        CHECK(parseMeterPoint(badRig) == std::unexpected(MeterPointError::Rig));
    }
    for (const std::string_view badInside :
         {"master:", "track:3:", "track:3:before", "track:3:before:0", "track:3:within:1",
          "track:3:before:1:extra", "track:3:before:1:", "track:3:before:-1"}) {
        CAPTURE(badInside);
        CHECK(parseMeterPoint(badInside) == std::unexpected(MeterPointError::InsideChain));
    }
    CHECK(parseMeterPoint("track:0:before:" + maxEffectText) ==
          MeterPoint::before(ChainPlace::ofTrack(0), ghostnote::core::kMaxEffectId));
    CHECK(parseMeterPoint("track:0:before:" + pastMaxEffectText) ==
          std::unexpected(MeterPointError::InsideChain));
    CHECK(parseMeterPoint("0:before:" + pastMaxEffectText, ChainSyntax::AllowBareTrack) ==
          std::unexpected(MeterPointError::InsideChain));

    // Malformed MeterPoints refuse to format.
    CHECK(formatMeterPoint({.kind = MeterPoint::Kind::Master, .effect = 1}).empty());
    CHECK(formatMeterPoint(
              {.kind = MeterPoint::Kind::Master, .inside = MeterPoint::Inside::Before, .effect = 0})
              .empty());
    CHECK(formatMeterPoint({.kind = MeterPoint::Kind::Master,
                            .inside = MeterPoint::Inside::Before,
                            .effect = ghostnote::core::kMaxEffectId + 1})
              .empty());
    CHECK(formatMeterPoint(
              {.kind = MeterPoint::Kind::Master, .inside = MeterPoint::Inside::Before, .rig = 1})
              .empty());
}
