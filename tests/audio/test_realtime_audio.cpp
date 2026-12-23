// SPDX-License-Identifier: AGPL-3.0-or-later
// Real-time audio thread safety for Player::render() across every sound engine
// (built-in synthesizer, FluidSynth, and SFZ sampler; LAB-12).
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/audio/tone_generator.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include "cabinet.hpp"
#include "convolution.hpp"
#include "nam_models.hpp"
#include "test_soundfont.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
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

using ghostnote::audio::kDefaultSampleRate;
using ghostnote::audio::peakLevel;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
using ghostnote::audio::SfzBank;
using ghostnote::audio::SoundFont;
using ghostnote::audio::test::defaultTestPresets;
using ghostnote::audio::test::writeTestSoundFont;
using ghostnote::core::Beat;
using ghostnote::core::BendCurve;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::Harmonic;
using ghostnote::core::HarmonicKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteEffects;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;
using ghostnote::testing::RemovedAfter;
using ghostnote::testing::temporaryPath;

constexpr double kRate = kDefaultSampleRate;
constexpr std::size_t kMaxBlockFrames = 256;

// Enters Clang's RealtimeSanitizer real-time context only around
// Player::render() so test setup, Catch2 assertions, and cleanup remain outside.
void renderRealtime(Player& player, std::span<float> left,
                    std::span<float> right) noexcept GHOSTNOTE_NONBLOCKING {
    player.render(left, right);
}

// Enters the real-time context only around Convolution::process(), and
// around reset() when `reset` is set.
void convolveRealtime(ghostnote::audio::detail::Convolution& convolution, std::span<float> frames,
                      bool reset = false) noexcept GHOSTNOTE_NONBLOCKING {
    convolution.process(frames);
    if (reset) {
        convolution.reset();
    }
}

// Enters the real-time context only around a cabinet's block: taking a
// response offered, crossfading to it and giving the old one back.
void cabinetRealtime(ghostnote::audio::detail::Cabinet& cabinet, std::span<float> left,
                     std::span<float> right) noexcept GHOSTNOTE_NONBLOCKING {
    cabinet.prepare();
    cabinet.run(left, right);
}

// Enters the real-time context only around a rig's block, whose blocks
// may sleep, wake and settle there.
void rigRealtime(ghostnote::audio::Rig& rig, std::span<float> left,
                 std::span<float> right) noexcept GHOSTNOTE_NONBLOCKING {
    rig.process(left, right);
}

// Renders `frames` frames in chunks of `blockFrames` using preallocated buffers
// and returns the peak output level observed across both channels.
float renderBlocksRealtime(Player& player, std::span<float> leftScratch,
                           std::span<float> rightScratch, std::size_t totalFrames,
                           std::size_t blockFrames) noexcept {
    float peak = 0.0f;
    for (std::size_t done = 0; done < totalFrames;) {
        const std::size_t n = std::min(blockFrames, totalFrames - done);
        const std::span<float> left = leftScratch.first(n);
        const std::span<float> right = rightScratch.first(n);
        renderRealtime(player, left, right);
        peak = std::max({peak, peakLevel(left), peakLevel(right)});
        done += n;
    }
    return peak;
}

Beat noteBeat(NoteValue value, std::vector<int> keys, NoteEffects effects = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key), .effects = effects});
    }
    return result;
}

// One key on two strings, struck, bent and let go apart (ADR-0486).
void addUnison(Song& song, std::size_t track, std::size_t measure) {
    auto& voices = song.track(track).staff(0).measure(measure).voices;
    NoteEffects bend;
    bend.bend = BendCurve({{.position = 0, .cents = 0}, {.position = 50, .cents = 100}});
    voices[2].beats = {noteBeat(NoteValue::Half, {64}), noteBeat(NoteValue::Half, {65})};
    voices[3].beats = {noteBeat(NoteValue::Whole, {64}, bend)};
    voices[2].beats[0].notes[0].position = {.string = 1, .fret = 0};
    voices[2].beats[1].notes[0].position = {.string = 1, .fret = 1};
    voices[3].beats[0].notes[0].position = {.string = 2, .fret = 5};
}

Song builtinSong() {
    Song song;
    song.addTrack(
        Track("Piano", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 0}, {Staff{}}));
    song.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}, {Staff{}}));
    song.addTrack(
        Track("Lead", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 29}, {Staff{}}));
    song.addTrack(
        Track("Bass", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 33}, {Staff{}}));
    song.addTrack(Track("Drums", Instrument{.kind = InstrumentKind::Percussion, .midiProgram = 0},
                        {Staff{}}));
    song.appendMeasures(4);

    NoteEffects bend;
    bend.bend = BendCurve({{.position = 0, .cents = 0}, {.position = 5, .cents = 200}});
    NoteEffects palmMute;
    palmMute.palmMute = true;
    NoteEffects dead;
    dead.deadNote = true;
    NoteEffects harmonic;
    harmonic.harmonic = Harmonic{.kind = HarmonicKind::Artificial, .fretTenths = 120};
    NoteEffects legato;
    legato.legatoFromPrevious = true;

    for (std::size_t m = 0; m < 4; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Half, {60, 64, 67}),
            noteBeat(NoteValue::Half, {62, 65, 69}),
        };
        song.track(1).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Quarter, {52, 59, 64}, bend),
            noteBeat(NoteValue::Quarter, {55}, palmMute),
            noteBeat(NoteValue::Quarter, {57}, legato),
            noteBeat(NoteValue::Quarter, {59}, m % 2 == 0 ? dead : harmonic),
        };
        song.track(2).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Half, {45, 52}, bend),
            noteBeat(NoteValue::Half, {48, 55}),
        };
        song.track(3).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Whole, {36}),
        };
        song.track(4).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Quarter, {36, 42}),
            noteBeat(NoteValue::Quarter, {38, 46}),
            noteBeat(NoteValue::Quarter, {36, 42}),
            noteBeat(NoteValue::Quarter, {38, 49}),
        };
        addUnison(song, 1, m);
    }

    song.setMixChanges(
        0,
        {{.measure = 0, .offset = Fraction(1, 2), .parameter = MixParameter::Program, .value = 16},
         {.measure = 1, .offset = Fraction(0), .parameter = MixParameter::Program, .value = 48},
         {.measure = 0,
          .offset = Fraction(0),
          .parameter = MixParameter::Volume,
          .value = 0.5,
          .gradual = true},
         {.measure = 2, .offset = Fraction(0), .parameter = MixParameter::Volume, .value = 0.9},
         {.measure = 1,
          .offset = Fraction(0),
          .parameter = MixParameter::Pan,
          .value = -0.6,
          .gradual = true},
         {.measure = 3, .offset = Fraction(0), .parameter = MixParameter::Pan, .value = 0.6}});
    return song;
}

Song soundFontSong() {
    Song song;
    song.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}, {Staff{}}));
    song.addTrack(
        Track("Bass", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 33}, {Staff{}}));
    song.addTrack(Track("Drums", Instrument{.kind = InstrumentKind::Percussion, .midiProgram = 0},
                        {Staff{}}));
    song.appendMeasures(3);

    NoteEffects bend;
    bend.bend = BendCurve({{.position = 0, .cents = 0}, {.position = 5, .cents = 200}});
    NoteEffects palmMute;
    palmMute.palmMute = true;
    NoteEffects dead;
    dead.deadNote = true;
    NoteEffects harmonic;
    harmonic.harmonic = Harmonic{.kind = HarmonicKind::Artificial, .fretTenths = 120};

    for (std::size_t m = 0; m < 3; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Quarter, {57, 64}, bend),
            noteBeat(NoteValue::Quarter, {57}, palmMute),
            noteBeat(NoteValue::Quarter, {57}, dead),
            noteBeat(NoteValue::Quarter, {57}, harmonic),
        };
        song.track(1).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Half, {45}),
            noteBeat(NoteValue::Half, {40}),
        };
        song.track(2).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Quarter, {36}),
            noteBeat(NoteValue::Quarter, {38}),
            noteBeat(NoteValue::Quarter, {42}),
            noteBeat(NoteValue::Quarter, {49}),
        };
        addUnison(song, 0, m);
    }

    song.setMixChanges(
        0,
        {{.measure = 1, .offset = Fraction(0), .parameter = MixParameter::Program, .value = 0},
         {.measure = 0,
          .offset = Fraction(0),
          .parameter = MixParameter::Volume,
          .value = 0.7,
          .gradual = true},
         {.measure = 2, .offset = Fraction(0), .parameter = MixParameter::Volume, .value = 1.0}});
    return song;
}

Song sfzSong() {
    Song song;
    song.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}, {Staff{}}));
    song.addTrack(
        Track("Lead", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 30}, {Staff{}}));
    song.addTrack(Track("Drums", Instrument{.kind = InstrumentKind::Percussion, .midiProgram = 0},
                        {Staff{}}));
    song.appendMeasures(3);

    NoteEffects bend;
    bend.bend = BendCurve({{.position = 0, .cents = 0}, {.position = 5, .cents = 200}});
    NoteEffects palmMute;
    palmMute.palmMute = true;
    NoteEffects dead;
    dead.deadNote = true;
    NoteEffects harmonic;
    harmonic.harmonic = Harmonic{.kind = HarmonicKind::Artificial, .fretTenths = 120};
    NoteEffects legato;
    legato.legatoFromPrevious = true;

    for (std::size_t m = 0; m < 3; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Quarter, {57, 64}, bend),
            noteBeat(NoteValue::Quarter, {59}, legato),
            noteBeat(NoteValue::Quarter, {52}, palmMute),
            noteBeat(NoteValue::Quarter, {55}, m % 2 == 0 ? dead : harmonic),
        };
        song.track(1).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Half, {45, 52}, bend),
            noteBeat(NoteValue::Half, {57}),
        };
        song.track(2).staff(0).measure(m).voices[0].beats = {
            noteBeat(NoteValue::Quarter, {36}),
            noteBeat(NoteValue::Quarter, {38}),
            noteBeat(NoteValue::Quarter, {42}),
            noteBeat(NoteValue::Quarter, {49}),
        };
        addUnison(song, 0, m);
    }

    song.setMixChanges(
        0, {{.measure = 1, .offset = Fraction(0), .parameter = MixParameter::Program, .value = 24},
            {.measure = 0,
             .offset = Fraction(0),
             .parameter = MixParameter::Pan,
             .value = -0.5,
             .gradual = true},
            {.measure = 2, .offset = Fraction(0), .parameter = MixParameter::Pan, .value = 0.5}});
    return song;
}

void writeSineWav(const std::filesystem::path& path, double frequency, double seconds,
                  std::uint32_t sampleRate) {
    std::vector<float> samples(static_cast<std::size_t>(seconds * sampleRate));
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * frequency *
                                                       static_cast<double>(i) / sampleRate));
    }
    REQUIRE(
        ghostnote::audio::writeWavPcm16(path, samples, {.sampleRate = sampleRate, .channels = 1}));
}

void exercisePlayerPlayback(Player& player, const Song& song, const Sequence& sequence,
                            const Sequence& trainerSequence) {
    std::vector<float> left(1024, 0.0f);
    std::vector<float> right(1024, 0.0f);
    float peak = 0.0f;

    // Idle render before playback starts.
    static_cast<void>(renderBlocksRealtime(player, left, right, 512, 128));

    // Count-in (2.0 s at 120 BPM) followed by measure 0 (chords, bends, touches,
    // program change, drums, and metronome).
    player.play(sequence.countInAt(0.0));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 96000, 256));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 96000, 512));

    // Mute and unmute a track to exercise silence settling and held-note chase.
    Song muted = song;
    muted.track(0).setMix(TrackMix{.mute = true});
    player.updateMix(muted);
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 9600, 256));
    player.updateMix(song);
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 14400, 512));

    // Seek into measure 1, then render a block larger than maxBlockFrames_.
    player.seek(2.0);
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 48000, 1024));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 48000, 512));

    // Loop playback and trainer handover across a loop boundary.
    player.setLoop(1.0, 1.5);
    player.seek(1.4);
    REQUIRE(player.publishAtLoop(player.preparer()(song, trainerSequence), 1.0, 2.0));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 12000, 256));
    player.tidy();

    // Clear the loop and publish a replacement song while playing.
    player.setLoop(0.0, 0.0);
    REQUIRE(player.publish(player.preparer()(song, sequence)));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 4096, 256));
    player.tidy();

    // Pause, ring out, and reach idle silence.
    player.pause();
    static_cast<void>(renderBlocksRealtime(player, left, right, 48000, 512));

    // Play through the end of the song to auto-stop.
    player.seek(std::max(0.0, player.duration() - 0.1));
    player.play();
    static_cast<void>(renderBlocksRealtime(player, left, right, 16384, 512));
    CHECK_FALSE(player.isPlaying());
    CHECK(peak > 0.01f);
}

} // namespace

TEST_CASE("Player realtime: built-in synthesizer renders without allocations or locks",
          "[audio][realtime][player]") {
    const Song song = builtinSong();
    const Sequence sequence(song, {.metronome = true});
    const Sequence trainerSequence(song, {.speed = 0.75, .metronome = true});
    Player player(kRate, kMaxBlockFrames);
    player.load(song, sequence);

    exercisePlayerPlayback(player, song, sequence, trainerSequence);
}

TEST_CASE("Player realtime: FluidSynth renders without allocations or locks",
          "[audio][realtime][player][soundfont]") {
    const std::filesystem::path sf2Path = temporaryPath("ghostnote-realtime-test.sf2");
    const RemovedAfter cleanup(sf2Path);
    writeTestSoundFont(sf2Path, defaultTestPresets());
    const auto opened = SoundFont::open(sf2Path);
    REQUIRE(opened.has_value());
    REQUIRE(
        (*opened)->choose(Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}).title() ==
        "Test Guitar");

    const Song song = soundFontSong();
    const Sequence sequence(song, {.metronome = true});
    const Sequence trainerSequence(song, {.speed = 0.75, .metronome = true});
    Player player(kRate, kMaxBlockFrames);
    player.setSoundBank(*opened);
    player.load(song, sequence);

    exercisePlayerPlayback(player, song, sequence, trainerSequence);
}

TEST_CASE("Player realtime: SFZ sampler renders without allocations or locks",
          "[audio][realtime][player][sfz]") {
    const std::filesystem::path folder = temporaryPath("ghostnote-realtime-sfz");
    const RemovedAfter cleanup(folder);
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    writeSineWav(folder / "a3.wav", 220.0, 0.25, static_cast<std::uint32_t>(kRate));
    {
        std::ofstream out(folder / "instrument.sfz", std::ios::binary);
        out << "<global> sw_lokey=24 sw_hikey=27 sw_default=24\n"
               "<group> sw_last=24 sw_label=Sustain\n"
               "<region> sample=a3.wav pitch_keycenter=57 lokey=40 hikey=80 "
               "loop_mode=loop_continuous loop_start=1000 loop_end=10000 seq_length=2 "
               "seq_position=1 ampeg_release=0.05\n"
               "<region> sample=*sine pitch_keycenter=69 lokey=40 hikey=80 seq_length=2 "
               "seq_position=2 ampeg_release=0.05\n"
               "<region> sample=*sine trigger=legato lokey=40 hikey=80 ampeg_release=0.05\n"
               "<region> sample=*sine trigger=release lokey=40 hikey=80 ampeg_release=0.02\n"
               "<group> sw_last=25 sw_label=Palm Mute\n"
               "<region> sample=*sine lokey=40 hikey=80 ampeg_release=0.04\n"
               "<group> sw_last=26 sw_label=Dead notes\n"
               "<region> sample=*sine lokey=40 hikey=80 ampeg_release=0.02\n"
               "<group> sw_last=27 sw_label=Harmonics\n"
               "<region> sample=*sine lokey=40 hikey=80 ampeg_release=0.08\n";
    }
    const auto bank = SfzBank::open(folder / "instrument.sfz");
    REQUIRE(bank.has_value());

    const Song song = sfzSong();
    const Sequence sequence(song, {.metronome = true});
    const Sequence trainerSequence(song, {.speed = 0.75, .metronome = true});
    Player player(kRate, kMaxBlockFrames);
    player.setSoundBank(*bank);
    player.load(song, sequence);

    exercisePlayerPlayback(player, song, sequence, trainerSequence);
}

TEST_CASE("Player realtime: mixing effects run and change without allocations or locks",
          "[audio][realtime][player][effects]") {
    // A chain on every track, sends to both buses, chains on the buses and
    // the master (ADR-0340); values and bypasses handed over while playing.
    using ghostnote::core::Bus;
    using ghostnote::core::ChainPlace;
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;
    using P = ghostnote::core::UtilityParameter;
    const auto utility = [](double gain, double width) {
        Effect effect = Effect::of(EffectKind::Utility);
        effect.values[P::kGain] = gain;
        effect.values[P::kWidth] = width;
        return effect;
    };
    // An equaliser of every shape, its bands retuned while playing (ADR-0341),
    // its warmth turned on (ADR-0412).
    using EqP = ghostnote::core::EqParameter;
    const auto eq = [](double shift) {
        Effect effect = Effect::of(EffectKind::Equalizer);
        for (std::size_t b = 0; b < EqP::kBands; ++b) {
            ghostnote::core::setEqBand(effect.values, b,
                                       {.shape = static_cast<ghostnote::core::EqShape>(1 + (b % 6)),
                                        .frequency = (40.0 * static_cast<double>(b + 1)) + shift,
                                        .gain = b % 2 == 0 ? 3.0 : -3.0,
                                        .q = 1.0 + static_cast<double>(b % 3),
                                        .slope = static_cast<ghostnote::core::EqSlope>(b % 4)});
        }
        effect.values[EqP::kOutput] = -3.0;
        effect.values[EqP::kWarmth] = shift > 0.0 ? 30.0 : 0.0;
        return effect;
    };
    // A compressor in each character, looking ahead and oversampled, its
    // values moved while playing (ADR-0343), each coloured in a style of the
    // saturation's core, before or after (ADR-0412).
    using CompP = ghostnote::core::CompressorParameter;
    const auto compressor = [](double character, double threshold) {
        Effect effect = Effect::of(EffectKind::Compressor);
        effect.values[CompP::kThreshold] = threshold;
        effect.values[CompP::kCharacter] = character;
        effect.values[CompP::kAutoRelease] = 50.0;
        effect.values[CompP::kHold] = 5.0;
        effect.values[CompP::kSidechainHp] = 80.0;
        effect.values[CompP::kLink] = 50.0;
        effect.values[CompP::kLookahead] = 2.0;
        effect.values[CompP::kOversample] = 1.0;
        effect.values[CompP::kAutoMakeup] = 1.0;
        effect.values[CompP::kMix] = 70.0;
        effect.values[CompP::kColour] = character + 1.0;
        effect.values[CompP::kColourPlace] = std::fmod(character, 2.0);
        return effect;
    };
    // A saturation of every style (ADR-0344; tube, clip, crush, warm and fold
    // on the tracks, tape on the master, a fuzz while playing), its drive,
    // mix, style and oversampling changed while playing.
    using SatP = ghostnote::core::SaturationParameter;
    const auto saturation = [](double style, double drive, double mix, double factor) {
        Effect effect = Effect::of(EffectKind::Saturation);
        effect.values[SatP::kStyle] = style;
        effect.values[SatP::kDrive] = drive;
        effect.values[SatP::kMix] = mix;
        effect.values[SatP::kClean] = static_cast<double>(static_cast<int>(style) % 3);
        effect.values[SatP::kTone] = 40.0;
        effect.values[SatP::kOversampling] = factor;
        // Its cuts and its drive following the level (ADR-0425).
        effect.values[SatP::kLowCut] = 80.0 * style;
        effect.values[SatP::kHighCut] = 18000.0 - (2000.0 * style);
        effect.values[SatP::kDynamics] = 30.0 * (style - 3.0);
        // Split into bands on some tracks, a band muted on one (ADR-0425).
        effect.values[SatP::kBands] = std::fmod(style, 3.0);
        effect.values[SatP::kLowStyle] = std::fmod(style + 2.0, 7.0);
        effect.values[SatP::kHighStyle] = std::fmod(style + 5.0, 7.0);
        effect.values[SatP::kHighMute] = style == 5.0 ? 1.0 : 0.0;
        return effect;
    };
    // A transient shaper, its sides linked or not, its values moved while
    // playing (ADR-0349).
    using TsP = ghostnote::core::TransientShaperParameter;
    const auto shaper = [](double link) {
        Effect effect = Effect::of(EffectKind::TransientShaper);
        effect.values[TsP::kAttack] = 10.0;
        effect.values[TsP::kSustain] = -8.0;
        effect.values[TsP::kLink] = link;
        effect.values[TsP::kClip] = 1.0;
        effect.changes.push_back(
            {.measure = 1, .parameter = TsP::kSustain, .value = 12.0, .gradual = true});
        effect.changes.push_back(
            {.measure = 1, .parameter = TsP::kSpeed, .value = 300.0, .gradual = true});
        return effect;
    };
    Song song = builtinSong();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setEffects(ChainPlace::ofTrack(t),
                        {utility(-1.0 - static_cast<double>(t), 120.0), utility(0.5, 80.0), eq(0.0),
                         compressor(static_cast<double>(t % 4), -30.0),
                         saturation(static_cast<double>((t * 3) % 7), 18.0, 80.0, 0.0),
                         shaper(t % 2 == 0 ? 100.0 : 30.0)});
        song.track(t).setSends({.reverb = 0.5, .delay = 0.25});
    }
    // A reverb on the reverb bus, its pre-delay in note values (ADR-0345).
    using RevP = ghostnote::core::ReverbParameter;
    const auto reverb = [](double type, double decay) {
        Effect effect = Effect::of(EffectKind::Reverb);
        effect.values[RevP::kType] = type;
        effect.values[RevP::kDecay] = decay;
        effect.values[RevP::kPreDelayNote] =
            static_cast<double>(ghostnote::core::TempoSync::EighthTriplet);
        return effect;
    };
    Effect hall = reverb(1.0, 2.5);
    hall.changes.push_back(
        {.measure = 1, .parameter = RevP::kDecay, .value = 1.0, .gradual = true});
    song.setEffects(ChainPlace::ofBus(Bus::Reverb), {utility(-6.0, 0.0), hall});
    // A delay on the delay bus, its time a dotted eighth (ADR-0346), its
    // repeats through tape, wobbling and sliding to a new time (ADR-0412).
    Effect echo = Effect::of(EffectKind::Delay);
    echo.values[ghostnote::core::DelayParameter::kFeedback] = 70.0;
    echo.values[ghostnote::core::DelayParameter::kCharacter] =
        static_cast<double>(ghostnote::core::DelayCharacter::Tape);
    echo.values[ghostnote::core::DelayParameter::kWow] = 40.0;
    echo.values[ghostnote::core::DelayParameter::kGlide] = 120.0;
    echo.values[ghostnote::core::DelayParameter::kDuck] = 9.0;
    echo.changes.push_back({.measure = 1,
                            .parameter = ghostnote::core::DelayParameter::kTime,
                            .value = 250.0,
                            .gradual = true});
    song.setEffects(ChainPlace::ofBus(Bus::Delay), {utility(-9.0, 200.0), echo});
    Effect master = utility(-2.0, 110.0);
    // Their values change during the song too (ADR-0342), on every grid block
    // of the first two measures.
    for (std::size_t m = 0; m < 2; ++m) {
        for (std::size_t i = 0; i < 16; ++i) {
            master.changes.push_back(
                {.measure = m,
                 .offset = ghostnote::core::Fraction(static_cast<std::int64_t>(i), 16),
                 .parameter = P::kGain,
                 .value = i % 2 == 0 ? -6.0 : 0.0,
                 .gradual = i % 3 != 0});
        }
    }
    master.changes.push_back({.measure = 2, .parameter = P::kMono, .value = 1.0});
    // Multiband dynamics on the master, its crossovers, depth and bands
    // changing during the song (ADR-0389).
    using MbP = ghostnote::core::MultibandParameter;
    Effect multiband = Effect::of(EffectKind::Multiband);
    multiband.values[MbP::kDepth] = 100.0;
    multiband.values[MbP::kLowThreshold] = -40.0;
    multiband.values[MbP::kMidThreshold] = -40.0;
    multiband.values[MbP::kHighGain] = 3.0;
    multiband.changes = {
        {.measure = 1, .parameter = MbP::kLowCrossover, .value = 400.0, .gradual = true},
        {.measure = 1, .parameter = MbP::kDepth, .value = 30.0, .gradual = true},
        {.measure = 2, .parameter = MbP::kBands, .value = 0.0}};
    song.setEffects(ChainPlace::ofBus(Bus::Master),
                    {master, compressor(1.0, -20.0), saturation(1.0, 6.0, 100.0, 1.0), multiband});
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        std::vector<Effect> chain = song.effects(ChainPlace::ofTrack(t));
        chain[1].changes = {
            {.measure = 1, .parameter = P::kWidth, .value = 150.0, .gradual = true}};
        song.setEffects(ChainPlace::ofTrack(t), chain);
    }
    const Sequence sequence(song, {.metronome = true});
    const Sequence trainerSequence(song, {.speed = 0.75, .metronome = true});
    Player player(kRate, kMaxBlockFrames);
    player.load(song, sequence);

    std::vector<float> left(1024, 0.0f);
    std::vector<float> right(1024, 0.0f);
    player.play();
    float peak = renderBlocksRealtime(player, left, right, 24000, 256);
    Song changed = song;
    std::vector<Effect> chain = song.effects(ChainPlace::ofTrack(0));
    chain[0].values[P::kGain] = -12.0;
    chain[1].bypassed = true;
    // A value that changes a track's latency reloads (ADR-0410, section 8):
    // those are changed on the master below.
    chain[2] = eq(25.0);
    chain[2].values[EqP::kWarmth] = 0.0;
    chain[3].values[CompP::kThreshold] = -40.0;
    chain[3].values[CompP::kRatio] = std::numeric_limits<double>::infinity();
    chain[3].values[CompP::kListen] = 1.0;
    chain[4].values[SatP::kDrive] = 36.0;
    changed.setEffects(ChainPlace::ofTrack(0), chain);
    std::vector<Effect> second = song.effects(ChainPlace::ofTrack(1));
    second[4].values[SatP::kMix] = 20.0;
    changed.setEffects(ChainPlace::ofTrack(1), second);
    changed.track(1).setSends({.reverb = 1.0});
    // The reverb bus's turned to a plate while playing: another tank, from
    // silence.
    Effect plate = reverb(2.0, 4.0);
    plate.changes = hall.changes;
    changed.setEffects(ChainPlace::ofBus(Bus::Reverb), {utility(-6.0, 0.0), plate});
    std::vector<Effect> masterChain = song.effects(ChainPlace::ofBus(Bus::Master));
    masterChain[3].values[MbP::kHighCrossover] = 6000.0;
    masterChain[3].values[MbP::kMix] = 50.0;
    // The master's latency may change live (ADR-0348): its compressor's
    // oversampling, lookahead and colour, its saturation turned to a fuzz
    // crossing to dry.
    Effect masterCompressor = compressor(3.0, -40.0);
    masterCompressor.values[CompP::kOversample] = 0.0;
    masterCompressor.values[CompP::kLookahead] = 3.0;
    masterCompressor.values[CompP::kColour] = 0.0;
    masterCompressor.changes = masterChain[1].changes;
    masterChain[1] = masterCompressor;
    Effect fuzz = saturation(4.0, 36.0, 0.0, 1.0);
    fuzz.changes = masterChain[2].changes;
    masterChain[2] = fuzz;
    changed.setEffects(ChainPlace::ofBus(Bus::Master), masterChain);
    REQUIRE(player.updateEffects(changed));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 24000, 512));
    REQUIRE(player.updateEffects(song));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 24000, 128));
    CHECK(peak > 0.01f);

    exercisePlayerPlayback(player, song, sequence, trainerSequence);
}

// A knob being dragged (ADR-0413): previewEffect() is called on the control
// thread while the audio thread plays, and must not wait for it either: the
// same context checks that it never allocates or locks.
bool previewRealtime(Player& player, const ghostnote::core::ChainPlace& place,
                     ghostnote::core::EffectId id, std::size_t parameter,
                     double value) noexcept GHOSTNOTE_NONBLOCKING {
    return player.previewEffect(place, id, parameter, value);
}

// A node held (ADR-0424): soloEffect() is called on the control thread while
// the audio thread plays, and must not wait either.
bool soloRealtime(Player& player, const ghostnote::core::ChainPlace& place,
                  ghostnote::core::EffectId id,
                  std::optional<std::size_t> part) noexcept GHOSTNOTE_NONBLOCKING {
    return player.soloEffect(place, id, part);
}

TEST_CASE("Player realtime: an effect's values previewed while playing, without allocations or "
          "locks",
          "[audio][realtime][player][effects]") {
    // One effect of every kind on the first track and on the master; every
    // parameter of every one moved while playing, as knobs dragged.
    using ghostnote::core::Bus;
    using ghostnote::core::ChainPlace;
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;
    using ghostnote::core::EffectParameter;
    Song song = builtinSong();
    std::vector<Effect> every;
    for (std::size_t k = 0; k < ghostnote::core::kEnumCount<EffectKind>; ++k) {
        // A kind that sits only in a rig (a cabinet) has no place in a chain.
        if (!ghostnote::core::onlyInRig(static_cast<EffectKind>(k))) {
            every.push_back(Effect::of(static_cast<EffectKind>(k)));
        }
    }
    // A chain holds fewer kinds than there are: the track takes the first
    // ones, the master the equaliser and the last ones, so that every kind
    // sits in one of them at least and both hold an equaliser.
    const std::size_t held = std::min(every.size(), ghostnote::core::kMaxEffects);
    song.setEffects(ChainPlace::ofTrack(0),
                    std::vector<Effect>(every.begin(), every.begin() + static_cast<long>(held)));
    std::vector<Effect> last{every[1]};
    last.insert(last.end(), every.end() - static_cast<long>(held - 1), every.end());
    song.setEffects(ChainPlace::ofBus(Bus::Master), last);
    const Sequence sequence(song);
    Player player(kRate, kMaxBlockFrames);
    player.load(song, sequence);
    std::vector<float> left(1024, 0.0f);
    std::vector<float> right(1024, 0.0f);
    player.play();
    float peak = renderBlocksRealtime(player, left, right, 4800, 256);
    std::size_t previewed = 0;
    for (const ChainPlace place : {ChainPlace::ofTrack(0), ChainPlace::ofBus(Bus::Master)}) {
        for (const Effect& effect : song.effects(place)) {
            const std::span<const EffectParameter> parameters =
                ghostnote::core::effectParameters(effect.kind);
            for (std::size_t p = 0; p < parameters.size(); ++p) {
                const EffectParameter& parameter = parameters[p];
                const double value = std::isinf(parameter.max)
                                         ? parameter.max
                                         : std::round((parameter.min + parameter.max) / 2.0);
                if (previewRealtime(player, place, effect.id, p, value)) {
                    ++previewed;
                }
                if (p % 8 == 0) {
                    peak = std::max(peak, renderBlocksRealtime(player, left, right, 256, 256));
                }
            }
        }
    }
    // Each equaliser's band heard alone, then none, as nodes held and let go.
    std::size_t soloed = 0;
    for (const ChainPlace place : {ChainPlace::ofTrack(0), ChainPlace::ofBus(Bus::Master)}) {
        for (const Effect& effect : song.effects(place)) {
            if (effect.kind != EffectKind::Equalizer) {
                continue;
            }
            for (const std::optional<std::size_t> band :
                 {std::optional<std::size_t>(0), std::optional<std::size_t>(5),
                  std::optional<std::size_t>()}) {
                if (soloRealtime(player, place, effect.id, band)) {
                    ++soloed;
                }
                peak = std::max(peak, renderBlocksRealtime(player, left, right, 1024, 256));
            }
        }
    }
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 9600, 512));
    CHECK(soloed == 6);
    CHECK(previewed > 100);
    CHECK(peak > 0.0f);
}

TEST_CASE("Player realtime: meters fill their rings, and the utility's lows move, without "
          "allocations or locks",
          "[audio][realtime][player][meters]") {
    // Meters of the master, a bus and a track read between blocks, one let
    // go and another taken (ADR-0386); a utility swapping its sides and
    // keeping its lows mono, its frequency moving during the song and
    // handed over while playing.
    using ghostnote::audio::Meter;
    using ghostnote::audio::MeterPoint;
    using ghostnote::core::Bus;
    using ghostnote::core::ChainPlace;
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;
    using P = ghostnote::core::UtilityParameter;
    Song song = builtinSong();
    Effect lows = Effect::of(EffectKind::Utility);
    lows.values[P::kSwap] = 1.0;
    lows.values[P::kMonoBelow] = 120.0;
    lows.changes.push_back(
        {.measure = 1, .parameter = P::kMonoBelow, .value = 300.0, .gradual = true});
    lows.changes.push_back({.measure = 2, .parameter = P::kMonoBelow, .value = 0.0});
    song.setEffects(ChainPlace::ofBus(Bus::Master), {lows});
    song.track(1).setSends({.reverb = 0.5});
    song.setEffects(ChainPlace::ofBus(Bus::Reverb), {Effect::of(EffectKind::Reverb)});
    const Sequence sequence(song);
    Player player(kRate, kMaxBlockFrames);
    player.load(song, sequence);
    std::optional<Meter> master = player.meter(MeterPoint::master());
    std::optional<Meter> reverb = player.meter(MeterPoint::ofBus(Bus::Reverb));
    std::optional<Meter> track = player.meter(MeterPoint::ofTrack(1));
    // Before and after the master's utility, inside its chain (ADR-0424).
    const ghostnote::core::EffectId lowsId = song.effects(ChainPlace::ofBus(Bus::Master))[0].id;
    std::optional<Meter> before =
        player.meter(MeterPoint::before(ChainPlace::ofBus(Bus::Master), lowsId));
    std::optional<Meter> after =
        player.meter(MeterPoint::after(ChainPlace::ofBus(Bus::Master), lowsId));
    REQUIRE(master.has_value());
    REQUIRE(reverb.has_value());
    REQUIRE(track.has_value());
    REQUIRE(before.has_value());
    REQUIRE(after.has_value());

    std::vector<float> left(1024, 0.0f);
    std::vector<float> right(1024, 0.0f);
    player.play();
    float peak = 0.0f;
    for (int round = 0; round < 40; ++round) {
        peak = std::max(peak, renderBlocksRealtime(player, left, right, 2400, 256));
        static_cast<void>(master->read());
        static_cast<void>(reverb->read());
        static_cast<void>(before->read());
        static_cast<void>(after->read());
        if (round == 10) {
            track.reset();
            track = player.meter(MeterPoint::ofTrack(3));
            REQUIRE(track.has_value());
        }
        static_cast<void>(track->read());
        if (round == 20) {
            Song changed = song;
            Effect moved = lows;
            moved.values[P::kMonoBelow] = 60.0;
            moved.values[P::kSwap] = 0.0;
            changed.setEffects(ChainPlace::ofBus(Bus::Master), {moved});
            REQUIRE(player.updateEffects(changed));
        }
    }
    CHECK(peak > 0.01f);
    CHECK(master->read().frames == 40 * 2400);
    CHECK(after->read().frames == 40 * 2400);
}

TEST_CASE("Convolution realtime: runs and resets without allocations or locks",
          "[audio][realtime][convolution]") {
    // A cabinet-sized response at each partition, in blocks of odd sizes and
    // larger than a partition (ADR-0410).
    using ghostnote::audio::detail::Convolution;
    using ghostnote::audio::detail::ConvolutionResponse;
    std::vector<float> response(4800);
    for (std::size_t i = 0; i < response.size(); ++i) {
        response[i] =
            std::exp(-0.001f * static_cast<float>(i)) * std::sin(0.37f * static_cast<float>(i));
    }
    std::vector<float> frames(1024);
    for (const std::size_t partition : {std::size_t{64}, std::size_t{128}, std::size_t{256}}) {
        Convolution convolution(ConvolutionResponse::make(response, partition));
        float peak = 0.0f;
        std::size_t phase = 0;
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{128},
                                        std::size_t{300}, std::size_t{1024}}) {
            for (int round = 0; round < 40; ++round) {
                const std::span<float> piece = std::span<float>(frames).first(block);
                for (float& x : piece) {
                    x = std::sin(0.05f * static_cast<float>(phase++));
                }
                convolveRealtime(convolution, piece);
                peak = std::max(peak, peakLevel(piece));
            }
        }
        convolveRealtime(convolution, std::span<float>(frames).first(1), true);
        CHECK(peak > 0.01f);
    }
}

TEST_CASE("Cabinet realtime: takes, crossfades and gives back responses without allocations",
          "[audio][realtime][cabinet]") {
    // Responses offered from this thread between blocks, as a worker would
    // (ADR-0410, section 10): the audio thread's part allocates and frees
    // nothing, mono or stereo.
    using ghostnote::audio::detail::Cabinet;
    using ghostnote::audio::detail::ConvolutionResponse;
    std::vector<float> response(2400);
    for (std::size_t i = 0; i < response.size(); ++i) {
        response[i] =
            std::exp(-0.002f * static_cast<float>(i)) * std::sin(0.21f * static_cast<float>(i));
    }
    Cabinet cabinet(ghostnote::core::Effect::of(ghostnote::core::EffectKind::Cabinet), 48000.0);
    std::vector<float> left(512);
    std::vector<float> right(512);
    float peak = 0.0f;
    std::size_t phase = 0;
    for (int round = 0; round < 24; ++round) {
        if (round % 4 == 0) {
            cabinet.offer(round % 8 == 4 ? nullptr : ConvolutionResponse::make(response));
            response[0] = -response[0]; // another response next time
        }
        for (const std::size_t block :
             {std::size_t{1}, std::size_t{37}, std::size_t{128}, std::size_t{300}}) {
            const std::span<float> l = std::span<float>(left).first(block);
            const std::span<float> r = std::span<float>(right).first(block);
            for (std::size_t i = 0; i < block; ++i) {
                l[i] = std::sin(0.05f * static_cast<float>(phase++));
                r[i] = l[i];
            }
            cabinetRealtime(cabinet, l, round % 2 == 0 ? std::span<float>() : r);
            peak = std::max(peak, peakLevel(l));
        }
    }
    CHECK(peak > 0.01f);
}

TEST_CASE("Capture realtime: a capture plays, resampled, sleeps and settles without allocations",
          "[audio][realtime][capture]") {
    // A rig of one capture at 44.1 kHz, so that its resamplers run too; the
    // stretches of silence put it to sleep, and sleep() makes it settle.
    ghostnote::core::Rig rig{.id = 1, .name = "Amp"};
    rig.blocks.push_back(
        {.id = 1,
         .effect = ghostnote::core::Effect::of(ghostnote::core::EffectKind::Capture),
         .files = {ghostnote::testing::captureFile(ghostnote::testing::smallCapture())}});
    rig.nextBlock = 2;
    const auto captures = ghostnote::audio::namCaptures();
    for (const double rate : {44100.0, 48000.0}) {
        INFO("at " << rate << " Hz");
        ghostnote::audio::Rig engine(rig, rate, true, {}, ghostnote::audio::kindWidth, false,
                                     captures.get());
        REQUIRE(engine.problems().empty());
        std::vector<float> left(512);
        std::vector<float> right(512);
        float peak = 0.0f;
        std::size_t phase = 0;
        for (int round = 0; round < 24; ++round) {
            if (round % 6 == 5) {
                engine.sleep();
            }
            for (const std::size_t block :
                 {std::size_t{1}, std::size_t{37}, std::size_t{256}, std::size_t{512}}) {
                const std::span<float> l = std::span<float>(left).first(block);
                const std::span<float> r = std::span<float>(right).first(block);
                for (std::size_t i = 0; i < block; ++i) {
                    l[i] = round % 3 == 2 ? 0.0f
                                          : 0.3f * std::sin(0.05f * static_cast<float>(phase++));
                    r[i] = l[i];
                }
                rigRealtime(engine, l, r);
                peak = std::max(peak, peakLevel(l));
            }
        }
        CHECK(peak > 0.001f);
    }
}

TEST_CASE("Player realtime: a rig made anew keeps its blocks' sound without allocations or locks",
          "[audio][realtime][player][rig]") {
    // A change of a rig's structure while it rings: the blocks left in place
    // are handed over with the song (ADR-0410, section 4), the audio thread
    // taking whether they rang as it first runs the new rig.
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;
    const auto block = [](EffectKind kind) {
        return Effect::of(kind);
    };
    Effect delay = block(EffectKind::Delay);
    delay.values[ghostnote::core::DelayParameter::kFeedback] = 60.0;
    delay.values[ghostnote::core::DelayParameter::kMix] = 50.0;
    ghostnote::core::Rig rig{.id = 1, .name = "Rig"};
    for (const Effect& effect : {block(EffectKind::Compressor), delay, block(EffectKind::Reverb),
                                 block(EffectKind::Amp)}) {
        rig.blocks.push_back({.id = rig.nextBlock++, .effect = effect});
    }
    Song song = builtinSong();
    song.setRigs(1, {rig});
    Player player(kDefaultSampleRate, 1024);
    player.load(song, Sequence(song));
    std::vector<float> left(1024, 0.0f);
    std::vector<float> right(1024, 0.0f);
    player.play();
    float peak = renderBlocksRealtime(player, left, right, 48000, 512);

    // A block added before the delay, the compressor taken out, the reverb
    // moved after the amp: each load handed over in the real-time context.
    ghostnote::core::Rig changed = rig;
    changed.blocks.erase(changed.blocks.begin());
    changed.blocks.insert(changed.blocks.begin(),
                          {.id = changed.nextBlock++, .effect = block(EffectKind::Utility)});
    song.setRigs(1, {changed});
    player.load(song, Sequence(song));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 9600, 256));
    std::swap(changed.blocks[2], changed.blocks[3]);
    song.setRigs(1, {changed});
    player.load(song, Sequence(song));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 9600, 512));
    // A seek forgets them; a load after it hands over rigs asleep.
    player.seek(0.5);
    changed.blocks.pop_back();
    song.setRigs(1, {changed});
    player.load(song, Sequence(song));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 9600, 512));
    CHECK(peak > 0.001f);
}

TEST_CASE("Rig realtime: its blocks timed while measured, without allocations or locks",
          "[audio][realtime][rig][costs]") {
    // ADR-0410, section 12: two clock readings a block and a reading handed
    // through the ring, on the audio thread; nothing at all while off.
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;
    ghostnote::core::Rig rig{.id = 1, .name = "Rig"};
    for (const EffectKind kind :
         {EffectKind::Compressor, EffectKind::Amp, EffectKind::Delay, EffectKind::Reverb}) {
        rig.blocks.push_back({.id = rig.nextBlock++, .effect = Effect::of(kind)});
    }
    ghostnote::audio::Rig engine(rig, kDefaultSampleRate, false);
    std::vector<float> left(256, 0.0f);
    std::vector<float> right(256, 0.0f);
    const auto runFor = [&](std::size_t blocks) {
        for (std::size_t b = 0; b < blocks; ++b) {
            for (std::size_t i = 0; i < left.size(); ++i) {
                left[i] = 0.2f * std::sin(static_cast<float>((b * 256) + i) * 0.05f);
            }
            rigRealtime(engine, left, right);
        }
    };
    runFor(40);
    engine.measure(true);
    runFor(400); // more readings than the ring holds: some dropped
    const ghostnote::audio::MeasuredRig costs = engine.takeCosts();
    CHECK(costs.frames > 0);
    engine.measure(false);
    runFor(40);
}

// A rig of two paths whose blocks reduce, widen and clip, for the meters;
// `limited` with the limiter its identifier 6 names.
ghostnote::core::Rig meteredRig(bool limited) {
    namespace core = ghostnote::core;
    const auto blockOf = [](core::RigBlockId id, core::EffectKind kind,
                            std::vector<core::RigCable> from) {
        return core::RigBlock{.id = id, .effect = core::Effect::of(kind), .from = std::move(from)};
    };
    core::Rig rig{.id = 1, .name = "Rig"};
    rig.blocks = {
        blockOf(1, core::EffectKind::Gate, {core::RigCable::ofInput()}),
        blockOf(2, core::EffectKind::Split, {{.from = 1}}),
        blockOf(3, core::EffectKind::Amp, {{.from = 2}}),
        blockOf(4, core::EffectKind::Compressor, {{.from = 2, .fromPort = 1}}),
        blockOf(5, core::EffectKind::Mix, {{.from = 3}, {.from = 4, .toPort = 1}}),
    };
    if (limited) {
        rig.blocks.push_back(blockOf(6, core::EffectKind::Limiter, {{.from = 5}}));
    }
    rig.blocks.push_back(blockOf(7, core::EffectKind::Utility, {{.from = limited ? 6U : 5U}}));
    rig.blocks.back().effect.values[core::UtilityParameter::kGain] = 24.0;
    rig.nextBlock = 8;
    return rig;
}

TEST_CASE("Player realtime: points in a rig asked and dropped, and its clips, without "
          "allocations or locks",
          "[audio][realtime][player][meters][rig]") {
    // ADR-0448: every point of a rig read in turn while it plays, the rig
    // made anew without one of its blocks, kept quiet, and its clips reset.
    using ghostnote::audio::Meter;
    using ghostnote::audio::MeterPoint;
    Song song = builtinSong();
    const ghostnote::core::Rig rig = meteredRig(true);
    song.setRigs(1, {rig});
    const Sequence sequence(song);
    Player player(kRate, kMaxBlockFrames);
    player.load(song, sequence);
    std::vector<float> left(1024, 0.0f);
    std::vector<float> right(1024, 0.0f);
    std::optional<Meter> in = player.meter(MeterPoint::rigInput(1, 1));
    std::optional<Meter> out = player.meter(MeterPoint::rigOutput(1, 1));
    REQUIRE(in.has_value());
    REQUIRE(out.has_value());
    player.play();
    float peak = 0.0f;
    for (const ghostnote::core::RigBlock& block : rig.blocks) {
        std::optional<Meter> before = player.meter(MeterPoint::beforeBlock(1, 1, block.id));
        std::optional<Meter> after = player.meter(MeterPoint::afterBlock(1, 1, block.id));
        REQUIRE(before.has_value());
        REQUIRE(after.has_value());
        peak = std::max(peak, renderBlocksRealtime(player, left, right, 4800, 256));
        CHECK(before->read().frames == 4800);
        CHECK(after->read().frames == 4800);
        static_cast<void>(in->read());
        CHECK(out->read().effects == rig.blocks.size());
    }
    CHECK(peak > 0.001f);
    CHECK(player.rigClips().at(0).over() > 0);
    std::optional<Meter> limiter = player.meter(MeterPoint::afterBlock(1, 1, 6));
    REQUIRE(limiter.has_value());
    Song edited = song;
    edited.setRigs(1, {meteredRig(false)});
    player.load(edited, Sequence(edited));
    static_cast<void>(renderBlocksRealtime(player, left, right, 4800, 256));
    player.resetRigClips(1, 1);
    CHECK(std::isinf(limiter->read().peak));
    TrackMix quiet = edited.track(1).mix();
    quiet.mute = true;
    edited.track(1).setMix(quiet);
    player.updateMix(edited);
    static_cast<void>(renderBlocksRealtime(player, left, right, 4800, 256));
    static_cast<void>(out->read());
    static_cast<void>(renderBlocksRealtime(player, left, right, 4800, 256));
    CHECK(std::isinf(out->read().peak)); // a track kept quiet runs no rig
}

TEST_CASE("Player realtime: a rig's points and clips read on one thread while another renders",
          "[audio][realtime][player][meters][rig]") {
    // For ThreadSanitizer: meters taken and let go, clips read and reset and
    // songs with and without a block handed over, the rig running all along.
    using ghostnote::audio::Meter;
    using ghostnote::audio::MeterPoint;
    using ghostnote::core::RigBlockId;
    Song song = builtinSong();
    song.setRigs(1, {meteredRig(true)});
    Song other = song;
    other.setRigs(1, {meteredRig(false)});
    const Sequence sequence(song);
    const Sequence otherSequence(other);
    Player player(kRate, kMaxBlockFrames);
    player.load(song, sequence);
    player.setLoop(0.0, 1.0);
    player.play();
    std::atomic<bool> done{false};
    std::thread audio([&] {
        std::vector<float> left(256);
        std::vector<float> right(256);
        while (!done.load()) {
            renderRealtime(player, left, right);
        }
    });
    std::optional<Meter> out = player.meter(MeterPoint::rigOutput(1, 1));
    bool given = out.has_value();
    bool named = true;
    for (int step = 0; given && step < 300; ++step) {
        const auto block = static_cast<RigBlockId>(1 + (step % 7));
        std::optional<Meter> around =
            player.meter(step % 2 == 0 ? MeterPoint::beforeBlock(1, 1, block)
                                       : MeterPoint::afterBlock(1, 1, block));
        given = around.has_value();
        std::this_thread::yield();
        if (around) {
            static_cast<void>(around->read());
        }
        const ghostnote::audio::MeterReading reading = out->read();
        for (std::size_t e = 0; e < reading.effects; ++e) {
            // Only the gate, the compressor and the limiter take anything off.
            const RigBlockId id = reading.blocks[e];
            named = named && (reading.gainReduction[e] == 0.0f || id == 1 || id == 4 || id == 6);
        }
        static_cast<void>(player.rigClips());
        if (step % 9 == 8) {
            player.resetRigClips(1, 1);
        }
        if (step % 20 == 10) {
            player.load(other, otherSequence);
        } else if (step % 20 == 0) {
            player.load(song, sequence);
        }
        player.tidy();
    }
    done.store(true);
    audio.join();
    CHECK(given);
    CHECK(named);
}

TEST_CASE("Player realtime: a rig's knobs held and let go while playing, without allocations or "
          "locks",
          "[audio][realtime][player][rig][preview]") {
    // ADR-0441, section 10: a block of each kind a rig holds without files,
    // a macro and a snapshot moving some, every parameter held in turn.
    namespace core = ghostnote::core;
    using ghostnote::audio::RigKnob;
    Song song = builtinSong();
    core::Rig rig{.id = 1, .name = "Rig"};
    for (const core::EffectKind kind :
         {core::EffectKind::Octaver, core::EffectKind::Whammy, core::EffectKind::Gate,
          core::EffectKind::Wah, core::EffectKind::Overdrive, core::EffectKind::Compressor,
          core::EffectKind::Amp, core::EffectKind::Equalizer, core::EffectKind::Chorus,
          core::EffectKind::Delay, core::EffectKind::Reverb, core::EffectKind::Utility}) {
        rig.blocks.push_back({.id = rig.nextBlock++, .effect = core::Effect::of(kind)});
    }
    const core::RigBlockId drive = rig.blocks[4].id;
    const core::RigBlockId room = rig.blocks[10].id;
    rig.macros = {{.slot = 0,
                   .name = "Push",
                   .value = 0.2,
                   .targets = {{.block = drive,
                                .parameter = core::DrivePedalParameter::kDrive,
                                .from = 6.0,
                                .to = 30.0},
                               {.block = rig.blocks[1].id,
                                .parameter = core::WhammyParameter::kPosition,
                                .from = 0.0,
                                .to = 100.0}},
                   .changes = {{.measure = 1, .parameter = 0, .value = 0.8, .gradual = true}}}};
    rig.snapshots = {
        {.slot = 0,
         .name = "Roomy",
         .values = {{.block = room, .parameter = core::ReverbParameter::kMix, .value = 50.0}}}};
    song.setRigs(1, {rig});
    song.setRigChanges(1, {{.measure = 1, .rig = 1, .snapshot = std::uint8_t{0}}});
    const Sequence sequence(song);
    Player player(kRate, kMaxBlockFrames);
    player.load(song, sequence);
    std::vector<float> left(1024, 0.0f);
    std::vector<float> right(1024, 0.0f);
    player.play();
    float peak = renderBlocksRealtime(player, left, right, 4800, 256);
    std::size_t held = 0;
    for (const core::RigBlock& block : rig.blocks) {
        const std::span<const core::EffectParameter> parameters =
            core::effectParameters(block.effect.kind);
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            const RigKnob knob = RigKnob::ofBlock(1, rig.id, block.id, p);
            const double value = std::isinf(parameters[p].max)
                                     ? parameters[p].max
                                     : std::round((parameters[p].min + parameters[p].max) / 2.0);
            held += player.previewRig(song, knob, value) ? std::size_t{1} : std::size_t{0};
            if (p % 4 == 0) {
                peak = std::max(peak, renderBlocksRealtime(player, left, right, 256, 128));
            }
            if (p % 2 == 0) {
                player.endRigPreview(knob);
            }
        }
    }
    CHECK(held > 40);
    CHECK(player.previewRig(song, RigKnob::ofMacro(1, rig.id, 0), 0.6));
    CHECK(player.previewRig(song, RigKnob::ofTrim(1, rig.id), -3.0));
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 48000, 512));
    // A load while they are held, then all let go.
    player.load(song, sequence);
    player.endRigPreviews();
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 4800, 256));
    player.tidy();
    peak = std::max(peak, renderBlocksRealtime(player, left, right, 24000, 256));
    CHECK(peak > 0.001f);
}

TEST_CASE("Player realtime: a rig's knob dragged on one thread while another renders",
          "[audio][realtime][player][rig][preview]") {
    // For ThreadSanitizer: the hand, the edits under it and the songs handed
    // over on the control thread, the rig running on another all along.
    namespace core = ghostnote::core;
    using ghostnote::audio::RigKnob;
    using P = core::UtilityParameter;
    Song song = builtinSong();
    core::Rig rig{.id = 1, .name = "Rig"};
    for (const core::EffectKind kind : {core::EffectKind::Utility, core::EffectKind::Delay}) {
        rig.blocks.push_back({.id = rig.nextBlock++, .effect = core::Effect::of(kind)});
    }
    rig.snapshots = {{.slot = 0,
                      .name = "Solo",
                      .values = {{.block = 1, .parameter = P::kGain, .value = -12.0}}}};
    song.setRigs(1, {rig});
    song.setRigChanges(1, {{.measure = 0, .rig = 1, .snapshot = std::uint8_t{0}}});
    const Sequence sequence(song);
    Player player(kRate, kMaxBlockFrames);
    player.load(song, sequence);
    player.setLoop(0.0, 1.0);
    player.play();
    std::atomic<bool> done{false};
    std::atomic<bool> finite{true};
    std::thread audio([&] {
        std::vector<float> left(256);
        std::vector<float> right(256);
        while (!done.load()) {
            renderRealtime(player, left, right);
            if (!std::isfinite(left[0] + right[0])) {
                finite.store(false);
            }
        }
    });
    const RigKnob knob = RigKnob::ofBlock(1, 1, 1, P::kGain);
    bool heard = true;
    for (int step = 0; step < 400; ++step) {
        heard = player.previewRig(song, knob, -static_cast<double>(step % 24)) && heard;
        static_cast<void>(player.previewRig(song, RigKnob::ofTrim(1, 1), (step % 12) - 6.0));
        if (step % 10 == 4) {
            heard = player.updateEffects(song) && heard;
        }
        if (step % 50 == 24) {
            player.load(song, sequence);
        }
        if (step % 10 == 9) {
            player.endRigPreview(knob);
        }
        player.tidy();
        std::this_thread::yield();
    }
    player.endRigPreviews();
    done.store(true);
    audio.join();
    CHECK(heard);
    CHECK(finite.load());
}

TEST_CASE("Player realtime: a level-mode gate filters its trigger without allocations or locks",
          "[audio][realtime][player][rig][gate]") {
    namespace core = ghostnote::core;
    using GateP = core::GateParameter;
    Song song = builtinSong();
    core::Effect gate = core::Effect::of(core::EffectKind::Gate);
    gate.values[GateP::kMode] = static_cast<double>(core::GateMode::Level);
    gate.values[GateP::kThreshold] = -50.0;
    gate.values[GateP::kHysteresis] = 6.0;
    gate.values[GateP::kAttack] = 1.0;
    gate.values[GateP::kHold] = 20.0;
    gate.values[GateP::kRelease] = 50.0;
    gate.values[GateP::kRange] = -80.0;
    core::Rig rig{.id = 1,
                  .name = "Rig",
                  .blocks = {{.id = 1, .effect = gate, .from = {core::RigCable::ofInput()}}},
                  .nextBlock = 2};
    song.setRigs(1, {rig});
    const Sequence sequence(song);
    Player player(kRate, kMaxBlockFrames);
    player.load(song, sequence);
    std::vector<float> left(1024, 0.0f);
    std::vector<float> right(1024, 0.0f);
    player.play();
    const float peak = renderBlocksRealtime(player, left, right, 9600, 256);
    CHECK(peak > 0.001f);
    player.seek(0.0);
    const float afterSeek = renderBlocksRealtime(player, left, right, 4800, 256);
    CHECK(afterSeek > 0.001f);
}
