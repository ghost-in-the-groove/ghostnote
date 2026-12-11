// SPDX-License-Identifier: AGPL-3.0-or-later
// Export as audio writes what playback plays (ADR-0210): the file an export
// writes, a block at a time on a writer thread, holds the very samples the
// player hands the device for the same song, with the built-in synthesizer;
// a range is playback started at its start and paused at its end, and a stem
// is playback with its track soloed and the metronome off.
#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using ghostnote::audio::AudioSink;
using ghostnote::audio::exportAudio;
using ghostnote::audio::ExportFile;
using ghostnote::audio::exportFiles;
using ghostnote::audio::ExportProgress;
using ghostnote::audio::Normalisation;
using ghostnote::audio::Player;
using ghostnote::audio::readWav;
using ghostnote::audio::renderedLength;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::audio::SinkMaker;
using ghostnote::audio::WavEncoding;
using ghostnote::audio::WavFileWriter;
using ghostnote::core::Beat;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;

namespace {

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

// Guitar, bass and drums over four measures of 4/4 at quarter = 120, played
// loud enough for the master's limiter to bend the peaks, spread across the
// stereo field, the guitar's level and place moving as it plays.
Song band() {
    Song s;
    s.addTrack(track("Guitar", InstrumentKind::Fretted, 29));
    s.addTrack(track("Bass", InstrumentKind::Fretted, 33));
    s.addTrack(track("Drums", InstrumentKind::Percussion, 0));
    s.appendMeasures(4);
    for (std::size_t m = 0; m < 4; ++m) {
        s.track(0).staff(0).measure(m).voices.at(0).beats = {
            beat(NoteValue::Quarter, {40, 47, 52, 55, 59, 64}, Dynamic::FFF),
            beat(NoteValue::Quarter, {45, 52, 57, 61, 64}, Dynamic::FF),
            beat(NoteValue::Half, {43, 47, 50, 55, 59, 67}, Dynamic::FFF)};
        s.track(1).staff(0).measure(m).voices.at(0).beats = {
            beat(NoteValue::Half, {28}, Dynamic::FFF), beat(NoteValue::Half, {33}, Dynamic::F)};
        s.track(2).staff(0).measure(m).voices.at(0).beats = {
            beat(NoteValue::Quarter, {36, 42, 49}, Dynamic::FFF),
            beat(NoteValue::Quarter, {42}, Dynamic::MF),
            beat(NoteValue::Quarter, {38, 42}, Dynamic::FFF),
            beat(NoteValue::Quarter, {42}, Dynamic::MF)};
    }
    s.track(0).setMix(TrackMix{.volume = 0.9, .pan = -0.4});
    s.track(1).setMix(TrackMix{.volume = 1.0, .pan = 0.0});
    s.track(2).setMix(TrackMix{.volume = 0.7, .pan = 0.6});
    s.setMixChanges(
        0, {{.measure = 1, .parameter = MixParameter::Volume, .value = 0.3, .gradual = true},
            {.measure = 2, .parameter = MixParameter::Volume, .value = 1.0},
            {.measure = 3, .parameter = MixParameter::Pan, .value = 0.8}});
    return s;
}

// band() through mixing effects (ADR-0340): a chain on each track, sends to
// both buses, a chain on each bus and on the master; equalisers among them
// (ADR-0341), whose filters ring on past the sound, and compressors
// (ADR-0343), oversampled, looking ahead, in each character.
Song bandWithEffects() {
    using ghostnote::core::EqBand;
    using ghostnote::core::EqShape;
    using ghostnote::core::EqSlope;
    const auto eq = [](std::vector<EqBand> bands) {
        Effect effect = Effect::of(EffectKind::Equalizer);
        for (std::size_t b = 0; b < bands.size(); ++b) {
            ghostnote::core::setEqBand(effect.values, b, bands[b]);
        }
        return effect;
    };
    // An equaliser warmed by the saturation's core (ADR-0412).
    const auto warm = [](Effect effect, double warmth) {
        effect.values[ghostnote::core::EqParameter::kWarmth] = warmth;
        return effect;
    };
    using P = ghostnote::core::UtilityParameter;
    const auto utility = [](double gain, double width, bool phase = false) {
        Effect effect = Effect::of(EffectKind::Utility);
        effect.values[P::kGain] = gain;
        effect.values[P::kWidth] = width;
        effect.values[P::kPhase] = phase ? 1.0 : 0.0;
        return effect;
    };
    using CompP = ghostnote::core::CompressorParameter;
    const auto compressor = [](double character, double lookahead, bool oversample) {
        Effect effect = Effect::of(EffectKind::Compressor);
        effect.values[CompP::kThreshold] = -30.0;
        effect.values[CompP::kRatio] = 6.0;
        effect.values[CompP::kAttack] = 2.0;
        effect.values[CompP::kRelease] = 80.0;
        effect.values[CompP::kAutoRelease] = 40.0;
        effect.values[CompP::kHold] = 4.0;
        effect.values[CompP::kSidechainHp] = 100.0;
        effect.values[CompP::kAutoMakeup] = 1.0;
        effect.values[CompP::kMix] = 80.0;
        effect.values[CompP::kCharacter] = character;
        effect.values[CompP::kLookahead] = lookahead;
        effect.values[CompP::kOversample] = oversample ? 1.0 : 0.0;
        return effect;
    };
    // Coloured by the saturation's core, before or after (ADR-0412).
    const auto coloured = [](Effect effect, double colour, double place) {
        effect.values[CompP::kColour] = colour;
        effect.values[CompP::kColourPlace] = place;
        effect.values[CompP::kColourDrive] = 9.0;
        effect.values[CompP::kColourLink] = 50.0;
        return effect;
    };
    Song s = band();
    s.setEffects(ChainPlace::ofTrack(0), {utility(-2.5, 140.0), utility(1.0, 60.0, true),
                                          coloured(compressor(1.0, 1.5, true), 2.0, 1.0)});
    // A transient shaper after the track's equaliser, its sides half linked
    // (ADR-0349).
    Effect shaper = Effect::of(EffectKind::TransientShaper);
    using TsP = ghostnote::core::TransientShaperParameter;
    shaper.values[TsP::kAttack] = 9.0;
    shaper.values[TsP::kSustain] = -6.0;
    shaper.values[TsP::kLink] = 50.0;
    shaper.values[TsP::kOutput] = -1.0;
    // Its lows left alone and its clip the saturation core's (ADR-0412).
    shaper.values[TsP::kLows] = 150.0;
    shaper.values[TsP::kClip] = 1.0;
    s.setEffects(ChainPlace::ofTrack(1),
                 {utility(3.0, 100.0),
                  eq({{.shape = EqShape::LowCut, .frequency = 60.0, .slope = EqSlope::TwentyFour},
                      {.shape = EqShape::Bell, .frequency = 400.0, .gain = 6.0, .q = 4.0},
                      {.shape = EqShape::HighShelf, .frequency = 6000.0, .gain = -4.0}}),
                  shaper});
    // And a saturation at 4x, as playback and export both run it (ADR-0344).
    Effect saturation = Effect::of(EffectKind::Saturation);
    using S = ghostnote::core::SaturationParameter;
    saturation.values[S::kStyle] = 2.0; // warm
    saturation.values[S::kDrive] = 18.0;
    saturation.values[S::kMix] = 70.0;
    saturation.values[S::kOversampling] = 1.0;
    s.setEffects(
        ChainPlace::ofTrack(2),
        {utility(-1.0, 180.0), coloured(compressor(2.0, 0.0, false), 4.0, 0.0), saturation});
    s.track(0).setSends({.reverb = 0.6, .delay = 0.3});
    s.track(2).setSends({.reverb = 0.4});
    // A reverb on the reverb bus, its pre-delay in note values across a
    // tempo change (ADR-0345).
    Effect reverb = Effect::of(EffectKind::Reverb);
    using RevP = ghostnote::core::ReverbParameter;
    reverb.values[RevP::kType] = 0.0; // room
    reverb.values[RevP::kDecay] = 0.8;
    reverb.values[RevP::kPreDelayNote] = static_cast<double>(ghostnote::core::TempoSync::Sixteenth);
    reverb.values[RevP::kLowCut] = 150.0;
    reverb.values[RevP::kHighCut] = 9000.0;
    reverb.values[RevP::kWidth] = 70.0;
    s.measureHeader(2).tempoChanges.push_back(
        ghostnote::core::TempoChange{.tempo = ghostnote::core::Tempo(90.0)});
    s.setEffects(ChainPlace::ofBus(Bus::Reverb),
                 {utility(-4.0, 0.0), compressor(3.0, 0.0, false), reverb});
    // A ping-pong delay on the delay bus, its time in note values across the
    // tempo change (ADR-0346).
    Effect echo = Effect::of(EffectKind::Delay);
    using DelP = ghostnote::core::DelayParameter;
    echo.values[DelP::kTimeNote] = static_cast<double>(ghostnote::core::TempoSync::EighthTriplet);
    echo.values[DelP::kFeedback] = 55.0;
    echo.values[DelP::kMode] = static_cast<double>(ghostnote::core::DelayMode::PingPong);
    echo.values[DelP::kWidth] = 80.0;
    // Its repeats through tape, wobbling, a new time slid to (ADR-0412).
    echo.values[DelP::kCharacter] = static_cast<double>(ghostnote::core::DelayCharacter::Tape);
    echo.values[DelP::kDrive] = 12.0;
    echo.values[DelP::kWow] = 35.0;
    echo.values[DelP::kGlide] = 150.0;
    echo.values[DelP::kDuck] = 6.0; // ducked while the track plays
    // Multiband dynamics after the echo (ADR-0389).
    using MbP = ghostnote::core::MultibandParameter;
    Effect multiband = Effect::of(EffectKind::Multiband);
    multiband.values[MbP::kDepth] = 80.0;
    multiband.values[MbP::kLowThreshold] = -36.0;
    multiband.values[MbP::kMidThreshold] = -30.0;
    multiband.values[MbP::kHighRatio] = 6.0;
    multiband.values[MbP::kMidGain] = 2.0;
    s.setEffects(ChainPlace::ofBus(Bus::Delay), {utility(-6.0, 200.0, true), echo, multiband});
    s.setEffects(ChainPlace::ofBus(Bus::Master),
                 {utility(1.5, 120.0),
                  warm(eq({{.shape = EqShape::Notch, .frequency = 1000.0, .q = 2.0},
                           {.shape = EqShape::HighCut, .frequency = 12000.0, .q = 1.5}}),
                       15.0),
                  compressor(0.0, 3.0, false)});
    // And they change during the song (ADR-0342): at once and gradually, on
    // a track, a bus and the master, a switch among them.
    using ghostnote::core::EffectChange;
    using ghostnote::core::Fraction;
    using EqP = ghostnote::core::EqParameter;
    const auto changed = [&s](ChainPlace place, std::size_t index,
                              std::vector<EffectChange> changes) {
        std::vector<Effect> chain = s.effects(place);
        chain[index].changes = std::move(changes);
        s.setEffects(place, chain);
    };
    changed(ChainPlace::ofTrack(0), 0,
            {{.measure = 1, .parameter = P::kGain, .value = -12.0},
             {.measure = 2,
              .offset = Fraction(1, 4),
              .parameter = P::kGain,
              .value = 2.0,
              .gradual = true},
             {.measure = 2, .offset = Fraction(1, 2), .parameter = P::kWidth, .value = 40.0}});
    changed(ChainPlace::ofTrack(1), 1,
            {{.measure = 1, .parameter = EqP::of(1, EqP::kGain), .value = -9.0, .gradual = true},
             // Its warmth turned on, growing, then off (ADR-0412).
             {.measure = 1, .offset = Fraction(1, 4), .parameter = EqP::kWarmth, .value = 10.0},
             {.measure = 2, .parameter = EqP::kWarmth, .value = 45.0, .gradual = true},
             {.measure = 2,
              .offset = Fraction(3, 8),
              .parameter = EqP::of(1, EqP::kFrequency),
              .value = 2500.0,
              .gradual = true},
             {.measure = 3, .parameter = EqP::of(2, EqP::kBypass), .value = 1.0},
             {.measure = 3, .offset = Fraction(1, 4), .parameter = EqP::kWarmth, .value = 0.0}});
    changed(ChainPlace::ofBus(Bus::Reverb), 0,
            {{.measure = 2, .parameter = P::kGain, .value = 0.0, .gradual = true}});
    // The reverb's decay and space gradually, its pre-delay note and type at
    // once.
    changed(ChainPlace::ofBus(Bus::Reverb), 2,
            {{.measure = 1, .parameter = RevP::kDecay, .value = 2.0, .gradual = true},
             {.measure = 1,
              .offset = Fraction(1, 2),
              .parameter = RevP::kSpace,
              .value = 90.0,
              .gradual = true},
             {.measure = 2,
              .parameter = RevP::kPreDelayNote,
              .value = static_cast<double>(ghostnote::core::TempoSync::DottedEighth)},
             {.measure = 3, .parameter = RevP::kType, .value = 2.0}});
    // The delay's feedback and wow gradually, its character at once, its
    // note slid to and then a time in ms crossfaded, the glide turned off.
    changed(ChainPlace::ofBus(Bus::Delay), 1,
            {{.measure = 1, .parameter = DelP::kFeedback, .value = 85.0, .gradual = true},
             {.measure = 1, .parameter = DelP::kWow, .value = 80.0, .gradual = true},
             {.measure = 2,
              .parameter = DelP::kCharacter,
              .value = static_cast<double>(ghostnote::core::DelayCharacter::Warm)},
             {.measure = 2,
              .offset = Fraction(1, 4),
              .parameter = DelP::kTimeNote,
              .value = static_cast<double>(ghostnote::core::TempoSync::DottedEighth)},
             {.measure = 3, .parameter = DelP::kTimeNote, .value = 0.0},
             {.measure = 3, .parameter = DelP::kGlide, .value = 0.0},
             {.measure = 3, .parameter = DelP::kDuck, .value = 15.0, .gradual = true},
             {.measure = 3,
              .offset = Fraction(1, 2),
              .parameter = DelP::kTime,
              .value = 90.0,
              .gradual = true}});
    // The shaper's sustain gradually, its attack at once, its clip on, its
    // speed gradually.
    changed(ChainPlace::ofTrack(1), 2,
            {{.measure = 1, .parameter = TsP::kSustain, .value = 10.0, .gradual = true},
             {.measure = 2, .parameter = TsP::kClip, .value = 1.0},
             {.measure = 2, .offset = Fraction(1, 4), .parameter = TsP::kAttack, .value = -8.0},
             {.measure = 3, .parameter = TsP::kSpeed, .value = 250.0, .gradual = true}});
    changed(ChainPlace::ofBus(Bus::Master), 0,
            {{.measure = 3, .offset = Fraction(1, 8), .parameter = P::kMono, .value = 1.0}});
    // The multiband's crossovers and depth gradually, its bands at once.
    changed(ChainPlace::ofBus(Bus::Delay), 2,
            {{.measure = 1, .parameter = MbP::kLowCrossover, .value = 500.0, .gradual = true},
             {.measure = 2, .parameter = MbP::kHighCrossover, .value = 8000.0, .gradual = true},
             {.measure = 2, .offset = Fraction(1, 2), .parameter = MbP::kBands, .value = 0.0},
             {.measure = 3, .parameter = MbP::kDepth, .value = 20.0, .gradual = true}});
    // The master's compressor: a threshold falling gradually, a colour whose
    // drive follows it turned on, then a limiter; its side chain heard for
    // a while.
    changed(ChainPlace::ofBus(Bus::Master), 2,
            {{.measure = 1, .parameter = CompP::kThreshold, .value = -40.0, .gradual = true},
             {.measure = 1, .offset = Fraction(1, 2), .parameter = CompP::kColour, .value = 1.0},
             {.measure = 2, .parameter = CompP::kListen, .value = 1.0},
             {.measure = 2, .offset = Fraction(1, 8), .parameter = CompP::kListen, .value = 0.0},
             {.measure = 2,
              .offset = Fraction(1, 4),
              .parameter = CompP::kRatio,
              .value = std::numeric_limits<double>::infinity()},
             {.measure = 3, .parameter = CompP::kMix, .value = 40.0, .gradual = true}});
    // The saturation's drive, mix, cuts and low split gradually, its style
    // (clip, fold, fuzz, crush), its dynamics, bands, solo, a band muted and
    // mix 0 at once (ADR-0425).
    changed(ChainPlace::ofTrack(2), 2,
            {{.measure = 1, .parameter = S::kDrive, .value = 30.0, .gradual = true},
             {.measure = 1, .parameter = S::kLowCut, .value = 300.0, .gradual = true},
             {.measure = 1, .offset = Fraction(1, 4), .parameter = S::kBands, .value = 2.0},
             {.measure = 1, .offset = Fraction(1, 2), .parameter = S::kStyle, .value = 3.0},
             {.measure = 1, .offset = Fraction(1, 2), .parameter = S::kDynamics, .value = 70.0},
             {.measure = 1, .offset = Fraction(3, 4), .parameter = S::kStyle, .value = 5.0},
             {.measure = 2, .parameter = S::kMix, .value = 0.0},
             {.measure = 2, .parameter = S::kHighCut, .value = 4000.0},
             {.measure = 2, .parameter = S::kLowSplit, .value = 500.0, .gradual = true},
             {.measure = 2, .offset = Fraction(1, 2), .parameter = S::kLowMute, .value = 1.0},
             {.measure = 3, .parameter = S::kMix, .value = 90.0, .gradual = true},
             {.measure = 3, .parameter = S::kDynamics, .value = -60.0},
             {.measure = 3, .parameter = S::kSolo, .value = 3.0},
             {.measure = 3, .offset = Fraction(1, 4), .parameter = S::kStyle, .value = 4.0},
             {.measure = 3, .offset = Fraction(1, 4), .parameter = S::kBands, .value = 1.0},
             {.measure = 3, .offset = Fraction(1, 2), .parameter = S::kStyle, .value = 6.0},
             {.measure = 3, .offset = Fraction(1, 2), .parameter = S::kLowCut, .value = 0.0},
             {.measure = 3, .offset = Fraction(3, 4), .parameter = S::kHighCut, .value = 20000.0}});
    return s;
}

// Float WAV files at `rate`, so that what is read back is what was written.
SinkMaker floatsAt(double rate) {
    return [rate](const std::filesystem::path& path,
                  std::uint64_t frames) -> std::expected<std::unique_ptr<AudioSink>, std::string> {
        auto writer = WavFileWriter::create(path,
                                            {.sampleRate = static_cast<std::uint32_t>(rate),
                                             .channels = 2,
                                             .encoding = WavEncoding::Float32},
                                            frames);
        if (!writer) {
            return std::unexpected(writer.error());
        }
        return std::make_unique<WavFileWriter>(std::move(*writer));
    };
}

// Exports `s` as `sequence` plays it into float WAV files in `where`, as the
// window and the CLI do, and reads each back: the mix's, or each stem's.
std::vector<std::vector<float>> exported(const Song& s, const Sequence& sequence,
                                         const RenderOptions& options, bool stems,
                                         const char* where) {
    // A folder of this process's, gone when the test ends (CONTRIBUTING, rule 5).
    const std::filesystem::path in =
        ghostnote::testing::temporaryPath(std::string("ghostnote-export-playback-") + where);
    const ghostnote::testing::RemovedAfter removed(in);
    std::filesystem::remove_all(in);
    std::filesystem::create_directories(in);
    std::vector<ExportFile> files = exportFiles(s, sequence, in / "song.wav", stems);
    ExportProgress progress;
    const auto written = exportAudio(s, sequence, options, Normalisation{}, files,
                                     floatsAt(options.sampleRate), progress);
    REQUIRE(written.has_value());
    REQUIRE(written->whole);
    std::vector<std::vector<float>> samples;
    for (const ExportFile& file : files) {
        auto audio = readWav(file.path);
        REQUIRE(audio.has_value());
        REQUIRE(audio->format.channels == 2);
        samples.push_back(std::move(audio->samples));
    }
    return samples;
}

// `frames` frames from the player, asked for in blocks of `block` as an audio
// callback asks, interleaved as a file holds them.
void play(Player& player, std::int64_t frames, std::size_t block, std::vector<float>& out) {
    std::vector<float> left(block);
    std::vector<float> right(block);
    for (std::int64_t done = 0; done < frames;) {
        const auto n = static_cast<std::size_t>(
            std::min<std::int64_t>(static_cast<std::int64_t>(block), frames - done));
        player.render(std::span<float>(left).first(n), std::span<float>(right).first(n));
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(left[i]);
            out.push_back(right[i]);
        }
        done += static_cast<std::int64_t>(n);
    }
}

// What the player played `latency` frames on: the master's chain delays it
// that much (a compressor's or a limiter's lookahead), which the export makes
// up for (ADR-0348).
std::vector<float> madeUpFor(std::vector<float> played, std::int64_t latency) {
    played.erase(played.begin(), played.begin() + (2 * latency));
    return played;
}

// The frames the master's chain of `s` delays the mix by, which the export of
// it with `options` makes up for (OfflineRenderer::latency()).
std::int64_t masterLatency(const Song& s, const Sequence& sequence, const RenderOptions& options) {
    return ghostnote::audio::OfflineRenderer(s, sequence, options).latency();
}

// How many samples of `a` and `b` differ, for a message more useful than
// two million floats.
std::size_t differing(const std::vector<float>& a, const std::vector<float>& b) {
    std::size_t count = a.size() > b.size() ? a.size() - b.size() : b.size() - a.size();
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        count += a[i] != b[i] ? 1U : 0U;
    }
    return count;
}

} // namespace

TEST_CASE("export matches playback: the file holds what the player plays, sample by sample",
          "[audio][export][player]") {
    // The whole song with the metronome clicking, then the tail: playback
    // stops at the end and lets the last notes ring out.
    const double rate = GENERATE(44100.0, 48000.0);
    const std::size_t block = GENERATE(std::size_t{256}, std::size_t{441}, std::size_t{4800});
    INFO("rate " << rate << ", blocks of " << block);
    const Song s = band();
    const Sequence sequence(s, {.metronome = true});
    const RenderOptions options{.sampleRate = rate, .tail = 1.5};
    const std::vector<float> file = exported(s, sequence, options, false, "whole").at(0);

    Player player(rate); // its mixing buffers hold 4096 frames: 4800 is split
    player.load(s, sequence);
    player.play();
    std::vector<float> played;
    play(player, renderedLength(sequence, options), block, played);
    CHECK_FALSE(player.isPlaying());
    REQUIRE(file.size() == played.size());
    CHECK(differing(file, played) == 0);
    // Loud enough that the limiter bent the peaks it compares.
    CHECK(std::ranges::max(file, {}, [](float x) { return std::abs(x); }) > 0.75f);
}

TEST_CASE("export matches playback: a range is playback started at its start, paused at its end",
          "[audio][export][player][range]") {
    // From within a chord to within another: the notes struck before the
    // start are not heard, those held at the end are let go there and ring
    // out through the tail, as a pause lets them.
    const Song s = band();
    const Sequence sequence(s);
    constexpr double kRate = 48000.0;
    RenderOptions options{.sampleRate = kRate, .tail = 1.0};
    options.range = std::pair{1.3, 5.7};
    const std::vector<float> file = exported(s, sequence, options, false, "range").at(0);

    Player player(kRate);
    player.load(s, sequence);
    player.seek(1.3);
    player.play();
    std::vector<float> played;
    const std::int64_t start = std::llround(1.3 * kRate);
    const std::int64_t stop = std::llround(5.7 * kRate);
    play(player, stop - start, 512, played);
    player.pause();
    play(player, renderedLength(sequence, options) - (stop - start), 512, played);
    REQUIRE(file.size() == played.size());
    CHECK(differing(file, played) == 0);
}

TEST_CASE("export matches playback: a stem is playback with its track soloed",
          "[audio][export][player][stems]") {
    // Each stem renders its track alone at its place in the mix, through the
    // master's limiter: what the player plays with that track soloed and the
    // metronome off. The metronome's is what it plays with every track muted.
    const Song s = band();
    const Sequence sequence(s, {.metronome = true});
    constexpr double kRate = 48000.0;
    const RenderOptions options{.sampleRate = kRate, .tail = 0.5};
    const std::vector<std::vector<float>> stems = exported(s, sequence, options, true, "stems");
    REQUIRE(stems.size() == s.trackCount() + 1);
    for (std::size_t t = 0; t < stems.size(); ++t) {
        INFO("stem " << t);
        Song alone = s;
        for (std::size_t other = 0; other < s.trackCount(); ++other) {
            TrackMix mix = alone.track(other).mix();
            mix.solo = other == t;
            mix.mute = t == s.trackCount();
            alone.track(other).setMix(mix);
        }
        const Sequence soloed(alone, {.metronome = t == s.trackCount()});
        Player player(kRate);
        player.load(alone, soloed);
        player.play();
        std::vector<float> played;
        play(player, renderedLength(soloed, options), 480, played);
        REQUIRE(stems[t].size() == played.size());
        CHECK(differing(stems[t], played) == 0);
        CHECK(std::ranges::any_of(stems[t], [](float x) { return x != 0.0f; }));
    }
}

TEST_CASE("export matches playback: through tracks', buses' and the master's effects",
          "[audio][export][player][effects]") {
    // The chains run on the samples alone, so the file and the player agree
    // however the frames are split; a stem holds its track's chain and sends
    // and the buses' and master's chains, as the player soloing it plays.
    const std::size_t block = GENERATE(std::size_t{256}, std::size_t{441}, std::size_t{4800});
    INFO("blocks of " << block);
    const Song s = bandWithEffects();
    const Sequence sequence(s, {.metronome = true});
    constexpr double kRate = 48000.0;
    const RenderOptions options{.sampleRate = kRate, .tail = 1.0};
    const std::vector<float> file = exported(s, sequence, options, false, "effects").at(0);
    // The master's compressor looks 3 ms ahead and its equaliser's warmth
    // runs at 2x (ADR-0412): the player plays it that much later, the file
    // where the song has it (ADR-0348).
    const std::int64_t latency = masterLatency(s, sequence, options);
    CHECK(latency == 144 + 5);
    Player player(kRate);
    player.load(s, sequence);
    player.play();
    std::vector<float> played;
    play(player, renderedLength(sequence, options) + latency, block, played);
    played = madeUpFor(std::move(played), latency);
    REQUIRE(file.size() == played.size());
    CHECK(differing(file, played) == 0);
    // A song without them sounds otherwise; given this song's sequence, its
    // own chains, which have no changes, leave this song's lanes out.
    CHECK(differing(file, exported(band(), sequence, options, false, "dry").at(0)) > 0);

    if (block != 441) {
        return;
    }
    const std::vector<std::vector<float>> stems =
        exported(s, sequence, options, true, "effects-stems");
    for (std::size_t t = 0; t < s.trackCount(); ++t) {
        INFO("stem " << t);
        Song alone = s;
        for (std::size_t other = 0; other < s.trackCount(); ++other) {
            TrackMix mix = alone.track(other).mix();
            mix.solo = other == t;
            alone.track(other).setMix(mix);
        }
        const Sequence soloed(alone);
        Player soloPlayer(kRate);
        soloPlayer.load(alone, soloed);
        soloPlayer.play();
        std::vector<float> stem;
        play(soloPlayer, renderedLength(soloed, options) + latency, block, stem);
        stem = madeUpFor(std::move(stem), latency);
        REQUIRE(stems[t].size() == stem.size());
        CHECK(differing(stems[t], stem) == 0);
    }
}

TEST_CASE("export matches playback: a saturation left at 2x is exported at 4x",
          "[audio][export][player][effects][saturation]") {
    // The one place where the file is not what was heard (ADR-0344): an
    // export runs every saturation at 4x, as one set to 4x plays.
    using S = ghostnote::core::SaturationParameter;
    const auto at = [](double factor) {
        Song s = bandWithEffects();
        std::vector<Effect> chain = s.effects(ChainPlace::ofTrack(2));
        chain.back().values[S::kOversampling] = factor;
        s.setEffects(ChainPlace::ofTrack(2), chain);
        return s;
    };
    const Song twice = at(0.0);
    const Song four = at(1.0);
    const Sequence sequence(twice, {.metronome = true});
    constexpr double kRate = 48000.0;
    const RenderOptions options{.sampleRate = kRate, .tail = 1.0};
    const std::vector<float> file = exported(twice, sequence, options, false, "sat-2x").at(0);
    CHECK(differing(file, exported(four, sequence, options, false, "sat-4x").at(0)) == 0);
    Player player(kRate);
    player.load(twice, sequence);
    player.play();
    std::vector<float> played;
    const std::int64_t latency = masterLatency(twice, sequence, options);
    play(player, renderedLength(sequence, options) + latency, 512, played);
    played = madeUpFor(std::move(played), latency);
    REQUIRE(file.size() == played.size());
    CHECK(differing(file, played) > 0);
}

TEST_CASE("export matches playback: a limiter at the end of the master, its lookahead made up for",
          "[audio][export][player][effects][limiter]") {
    // band() driven into a limiter on the master whose ceiling moves during
    // the song, its true peak held, the metronome clicking (ADR-0348).
    using L = ghostnote::core::LimiterParameter;
    using U = ghostnote::core::UtilityParameter;
    Effect drive = Effect::of(EffectKind::Utility);
    drive.values[U::kGain] = 6.0;
    Effect limiter = Effect::of(EffectKind::Limiter);
    limiter.values[L::kGain] = 3.0;
    limiter.values[L::kRelease] = 40.0;
    limiter.changes = {{.measure = 1, .parameter = L::kCeiling, .value = -6.0, .gradual = true},
                       {.measure = 2,
                        .offset = ghostnote::core::Fraction(1, 4),
                        .parameter = L::kCeiling,
                        .value = -0.3},
                       {.measure = 3, .parameter = L::kAutoRelease, .value = 0.0}};
    Song s = band();
    s.setEffects(ChainPlace::ofBus(Bus::Master), {drive, limiter});
    const Sequence sequence(s, {.metronome = true});
    const double rate = GENERATE(44100.0, 48000.0);
    const std::size_t block = GENERATE(std::size_t{256}, std::size_t{441}, std::size_t{4800});
    INFO("rate " << rate << ", blocks of " << block);
    const RenderOptions options{.sampleRate = rate, .tail = 1.0};
    const std::vector<float> file = exported(s, sequence, options, false, "limiter").at(0);
    const std::int64_t latency = masterLatency(s, sequence, options);
    CHECK(latency == (rate == 48000.0 ? 251 : 231));
    Player player(rate);
    player.load(s, sequence);
    player.play();
    std::vector<float> played;
    play(player, renderedLength(sequence, options) + latency, block, played);
    played = madeUpFor(std::move(played), latency);
    REQUIRE(file.size() == played.size());
    CHECK(differing(file, played) == 0);
    // Held: nothing above full scale, the clicks included.
    CHECK(std::ranges::all_of(file, [](float x) { return std::abs(x) <= 1.0f; }));
}

TEST_CASE("export matches playback: what a limiter leaves alone is where it was, to the sample",
          "[audio][export][limiter]") {
    // Quiet enough that the limiter takes nothing off: the export with it is
    // the export without it, sample for sample, its lookahead made up for;
    // the metronome's clicks on their beats either way.
    using U = ghostnote::core::UtilityParameter;
    Effect quiet = Effect::of(EffectKind::Utility);
    quiet.values[U::kGain] = -20.0;
    Song without = band();
    without.setEffects(ChainPlace::ofBus(Bus::Master), {quiet});
    Song with = without;
    with.setEffects(ChainPlace::ofBus(Bus::Master), {quiet, Effect::of(EffectKind::Limiter)});
    constexpr double kRate = 48000.0;
    const RenderOptions options{.sampleRate = kRate, .tail = 0.5};
    const Sequence plain(without);
    CHECK(masterLatency(with, plain, options) == 251);
    const std::vector<float> limited = exported(with, plain, options, false, "left-alone").at(0);
    const std::vector<float> dry = exported(without, plain, options, false, "no-limiter").at(0);
    CHECK(std::ranges::max(dry, {}, [](float x) { return std::abs(x); }) < 0.75f);
    CHECK(differing(limited, dry) == 0);
    // The clicks alone: the metronome's stem, through the master's chain.
    const Sequence clicking(without, {.metronome = true});
    const auto firstClick = [&](const Song& s, const char* where) {
        const std::vector<float> stem = exported(s, clicking, options, true, where).back();
        return std::ranges::find_if(stem, [](float x) { return x != 0.0f; }) - stem.begin();
    };
    CHECK(firstClick(with, "clicks-limited") == firstClick(without, "clicks-dry"));
}
