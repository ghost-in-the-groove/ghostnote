// SPDX-License-Identifier: AGPL-3.0-or-later
// What every mixing effect promises (ADR-0340, sections 3 and 4), checked for
// every kind through the chain playback and the render run: silence stays
// silence and the chain sleeps, it falls asleep after its tail, its samples
// do not depend on how the frames are cut into blocks, sleep() forgets what
// it ran, bypassed it gives the sound as it comes, settings that core says
// leave the sound as it is (core::changesSound()) leave it so, and one that
// moves off them neither jumps nor gives the sound from before them. A new
// kind joins by adding itself to kinds().
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::EffectLane;
using ghostnote::core::changesSound;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::EqBand;
using ghostnote::core::EqShape;
using ghostnote::core::ParameterUnit;

namespace {

constexpr double kRate = 48000.0;
constexpr std::size_t kBlock = 512;

// One kind: an effect of it that changes the sound, and one that core says
// leaves it as it is (none for a limiter, which always holds its ceiling).
struct Kind {
    std::string name;
    Effect sounding;
    std::optional<Effect> neutral;
};

Effect with(EffectKind kind, std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(kind);
    for (const auto& [index, value] : values) {
        effect.values[index] = value;
    }
    return effect;
}

std::vector<Kind> kinds() {
    using Comp = ghostnote::core::CompressorParameter;
    using Del = ghostnote::core::DelayParameter;
    using Lim = ghostnote::core::LimiterParameter;
    using Mb = ghostnote::core::MultibandParameter;
    using Amp = ghostnote::core::AmpParameter;
    using Ped = ghostnote::core::DrivePedalParameter;
    using Rev = ghostnote::core::ReverbParameter;
    using Sat = ghostnote::core::SaturationParameter;
    using Ts = ghostnote::core::TransientShaperParameter;
    using Util = ghostnote::core::UtilityParameter;

    Effect eq = Effect::of(EffectKind::Equalizer);
    ghostnote::core::setEqBand(eq.values, 0,
                               EqBand{.shape = EqShape::Bell, .frequency = 1000.0, .gain = 6.0});
    return {
        {"utility", with(EffectKind::Utility, {{Util::kGain, -6.0}}),
         Effect::of(EffectKind::Utility)},
        {"equaliser", eq, Effect::of(EffectKind::Equalizer)},
        {"compressor",
         with(EffectKind::Compressor, {{Comp::kThreshold, -30.0}, {Comp::kRatio, 4.0}}),
         with(EffectKind::Compressor, {{Comp::kMix, 0.0}})},
        {"saturation", with(EffectKind::Saturation, {{Sat::kDrive, 12.0}, {Sat::kMix, 100.0}}),
         with(EffectKind::Saturation, {{Sat::kMix, 0.0}, {Sat::kOutput, 0.0}})},
        {"reverb", with(EffectKind::Reverb, {{Rev::kDecay, 0.5}, {Rev::kMix, 30.0}}),
         with(EffectKind::Reverb, {{Rev::kMix, 0.0}})},
        // Its repeats through tape and wobbling (ADR-0412), the plain delay
        // in tests/audio/test_delay.cpp.
        {"delay",
         with(EffectKind::Delay,
              {{Del::kTime, 50.0},
               {Del::kFeedback, 30.0},
               {Del::kMix, 50.0},
               {Del::kCharacter, static_cast<double>(ghostnote::core::DelayCharacter::Tape)},
               {Del::kWow, 40.0},
               {Del::kDuck, 12.0}}),
         with(EffectKind::Delay,
              {{Del::kMix, 0.0},
               {Del::kCharacter, static_cast<double>(ghostnote::core::DelayCharacter::Tape)}})},
        {"transient shaper",
         with(EffectKind::TransientShaper, {{Ts::kAttack, 6.0}, {Ts::kMix, 100.0}}),
         with(EffectKind::TransientShaper,
              {{Ts::kAttack, 0.0}, {Ts::kSustain, 0.0}, {Ts::kOutput, 0.0}, {Ts::kClip, 0.0}})},
        {"limiter", with(EffectKind::Limiter, {{Lim::kGain, 12.0}}), std::nullopt},
        {"multiband",
         with(EffectKind::Multiband, {{Mb::kDepth, 100.0}, {Mb::kMidThreshold, -30.0}}),
         with(EffectKind::Multiband, {{Mb::kDepth, 0.0}})},
        {"overdrive", with(EffectKind::Overdrive, {{Ped::kDrive, 18.0}}), std::nullopt},
        {"distortion", with(EffectKind::Distortion, {{Ped::kDrive, 30.0}}), std::nullopt},
        {"amp", with(EffectKind::Amp, {{Amp::kGain, 70.0}, {Amp::kPresence, 50.0}}), std::nullopt},
        {"fuzz", with(EffectKind::Fuzz, {{Ped::kDrive, 30.0}, {Ped::kStarve, 20.0}}), std::nullopt},
        {"chorus", with(EffectKind::Chorus, {{ghostnote::core::ChorusParameter::kMix, 60.0}}),
         with(EffectKind::Chorus, {{ghostnote::core::ChorusParameter::kMix, 0.0}})},
        {"flanger", with(EffectKind::Flanger, {{ghostnote::core::FlangerParameter::kMix, 60.0}}),
         with(EffectKind::Flanger, {{ghostnote::core::FlangerParameter::kMix, 0.0}})},
        {"phaser", with(EffectKind::Phaser, {{ghostnote::core::PhaserParameter::kMix, 60.0}}),
         with(EffectKind::Phaser, {{ghostnote::core::PhaserParameter::kMix, 0.0}})},
        {"tremolo", with(EffectKind::Tremolo, {{ghostnote::core::TremoloParameter::kDepth, 80.0}}),
         with(EffectKind::Tremolo, {{ghostnote::core::TremoloParameter::kDepth, 0.0}})},
        {"volume", with(EffectKind::Volume, {{ghostnote::core::VolumeParameter::kPosition, 40.0}}),
         with(EffectKind::Volume, {{ghostnote::core::VolumeParameter::kPosition, 100.0}})},
        {"rotary", with(EffectKind::Rotary, {{ghostnote::core::RotaryParameter::kMix, 100.0}}),
         with(EffectKind::Rotary, {{ghostnote::core::RotaryParameter::kMix, 0.0}})},
        {"wah", with(EffectKind::Wah, {{ghostnote::core::WahParameter::kMix, 100.0}}),
         with(EffectKind::Wah, {{ghostnote::core::WahParameter::kMix, 0.0}})},
    };
}

// Settings of `kind` far from those of kinds(): every parameter at its most,
// and each switch on and each choice at its last one alone. An equaliser, of
// 24 bands alike, has tests of its own.
std::vector<std::pair<std::string, Effect>> farSettings(const Kind& kind) {
    std::vector<std::pair<std::string, Effect>> out;
    if (kind.sounding.kind == EffectKind::Equalizer) {
        return out;
    }
    const auto parameters = ghostnote::core::effectParameters(kind.sounding.kind);
    Effect most = kind.sounding;
    for (std::size_t p = 0; p < parameters.size(); ++p) {
        if (!parameters[p].allows(parameters[p].max)) {
            continue;
        }
        most.values[p] = parameters[p].max;
        if (parameters[p].unit == ParameterUnit::Switch ||
            parameters[p].unit == ParameterUnit::Choice) {
            Effect one = kind.sounding;
            one.values[p] = parameters[p].max;
            out.emplace_back(std::string(parameters[p].name), one);
        }
    }
    out.emplace_back("everything", most);
    return out;
}

// The kinds that cross into the saturation's core (ADR-0344, ADR-0412), each
// with the settings it is turned on from, which leave the sound as it is.
std::vector<Kind> colours() {
    using Comp = ghostnote::core::CompressorParameter;
    using Sat = ghostnote::core::SaturationParameter;
    using ghostnote::core::EffectColour;
    return {
        {"saturation", with(EffectKind::Saturation, {{Sat::kMix, 100.0}}),
         with(EffectKind::Saturation, {{Sat::kMix, 0.0}})},
        {"equaliser, warm",
         with(EffectKind::Equalizer, {{ghostnote::core::EqParameter::kWarmth, 100.0}}),
         Effect::of(EffectKind::Equalizer)},
        {"compressor, coloured",
         with(EffectKind::Compressor,
              {{Comp::kMix, 0.0}, {Comp::kColour, static_cast<double>(EffectColour::Tube)}}),
         with(EffectKind::Compressor, {{Comp::kMix, 0.0}})},
        {"transient shaper, clipping",
         with(EffectKind::TransientShaper,
              {{ghostnote::core::TransientShaperParameter::kClip, 1.0}}),
         Effect::of(EffectKind::TransientShaper)},
    };
}

// A utility that keeps a chain awake whatever the other effects do.
Effect quieter() {
    return with(EffectKind::Utility, {{ghostnote::core::UtilityParameter::kGain, -1.0}});
}

// Frames, left and right (right empty for a mono sound).
struct Frames {
    std::vector<float> left;
    std::vector<float> right;

    friend bool operator==(const Frames&, const Frames&) = default;
};

// `sounding` frames of a decaying noise, then `silent` frames of silence:
// the same for every run, the right side apart from the left.
Frames burst(std::size_t sounding, std::size_t silent, bool stereo) {
    Frames frames{std::vector<float>(sounding + silent, 0.0f), {}};
    if (stereo) {
        frames.right.assign(sounding + silent, 0.0f);
    }
    std::uint32_t seed = 12345U;
    const auto next = [&seed] {
        seed = (seed * 1664525U) + 1013904223U;
        return (static_cast<float>(seed >> 8U) / static_cast<float>(1U << 24U)) - 0.5f;
    };
    for (std::size_t i = 0; i < sounding; ++i) {
        const float envelope = 1.0f - (static_cast<float>(i) / static_cast<float>(sounding));
        frames.left[i] = envelope * next();
        if (stereo) {
            frames.right[i] = envelope * next();
        }
    }
    return frames;
}

// `count` frames of a sine of 100 Hz from its peak, mono.
Frames sine(std::size_t count, double amplitude) {
    Frames frames{std::vector<float>(count), {}};
    for (std::size_t i = 0; i < count; ++i) {
        frames.left[i] = static_cast<float>(
            amplitude * std::cos(2.0 * std::numbers::pi * 100.0 * static_cast<double>(i) / kRate));
    }
    return frames;
}

std::span<float> part(std::vector<float>& side, std::size_t at, std::size_t count) {
    return side.empty() ? std::span<float>() : std::span<float>(side).subspan(at, count);
}

// Runs `chain` over `frames` in place, in blocks whose sizes cycle through
// `sizes`.
void run(EffectChain& chain, Frames& frames, std::span<const std::size_t> sizes) {
    std::size_t next = 0;
    for (std::size_t at = 0; at < frames.left.size();) {
        const std::size_t count = std::min(sizes[next++ % sizes.size()], frames.left.size() - at);
        chain.process(part(frames.left, at, count), part(frames.right, at, count));
        at += count;
    }
}

void run(EffectChain& chain, Frames& frames) {
    const std::size_t block = kBlock;
    run(chain, frames, std::span(&block, 1));
}

float peak(const Frames& frames) {
    float most = 0.0f;
    for (const float sample : frames.left) {
        most = std::max(most, std::abs(sample));
    }
    return most;
}

bool silent(const Frames& frames) {
    const auto zero = [](float sample) {
        return sample == 0.0f;
    };
    return std::ranges::all_of(frames.left, zero) && std::ranges::all_of(frames.right, zero);
}

} // namespace

TEST_CASE("Effect conformance: every kind is listed", "[audio][effects]") {
    // A new kind joins kinds() above, which checks it against every promise.
    // A cabinet, a split and a mix sit only in a rig, never in a chain.
    std::size_t inChains = 0;
    for (std::size_t k = 0; k < ghostnote::core::kEnumCount<EffectKind>; ++k) {
        if (!ghostnote::core::onlyInRig(static_cast<EffectKind>(k))) {
            ++inChains;
        }
    }
    CHECK(kinds().size() == inChains);
    for (const Kind& kind : kinds()) {
        INFO(kind.name);
        CHECK(changesSound(kind.sounding));
        if (kind.neutral) {
            CHECK_FALSE(changesSound(*kind.neutral));
        }
    }
}

TEST_CASE("Effect conformance: silence in is silence out, the chain asleep", "[audio][effects]") {
    for (const Kind& kind : kinds()) {
        for (const bool stereo : {false, true}) {
            INFO(kind.name << (stereo ? ", stereo" : ", mono"));
            EffectChain chain(std::span(&kind.sounding, 1), kRate);
            Frames frames = burst(0, 48000, stereo);
            run(chain, frames);
            CHECK(silent(frames));
            CHECK_FALSE(chain.awake());
        }
    }
}

TEST_CASE("Effect conformance: the chain falls asleep after its tail, then gives silence",
          "[audio][effects]") {
    for (const Kind& kind : kinds()) {
        for (const bool stereo : {false, true}) {
            INFO(kind.name << (stereo ? ", stereo" : ", mono"));
            EffectChain chain(std::span(&kind.sounding, 1), kRate);
            Frames sound = burst(4800, 0, stereo);
            run(chain, sound);
            CHECK(chain.awake());
            // Silence until its tail has run out: well under a minute.
            std::size_t blocks = 0;
            for (; chain.awake() && blocks < 60 * 48000 / kBlock; ++blocks) {
                Frames quiet = burst(0, kBlock, stereo);
                run(chain, quiet);
            }
            CHECK_FALSE(chain.awake());
            Frames after = burst(0, kBlock, stereo);
            run(chain, after);
            CHECK(silent(after));
        }
    }
}

TEST_CASE("Effect conformance: the samples do not depend on how the block is cut",
          "[audio][effects]") {
    constexpr std::array<std::size_t, 7> kSizes{1, 7, 64, 333, 1000, 4096, 17};
    for (const Kind& kind : kinds()) {
        for (const bool stereo : {false, true}) {
            INFO(kind.name << (stereo ? ", stereo" : ", mono"));
            EffectChain whole(std::span(&kind.sounding, 1), kRate);
            EffectChain cut(std::span(&kind.sounding, 1), kRate);
            Frames once = burst(12000, 36000, stereo);
            Frames pieces = once;
            const std::size_t all = once.left.size();
            run(whole, once, std::span(&all, 1));
            run(cut, pieces, kSizes);
            CHECK(once == pieces);
        }
    }
}

TEST_CASE("Effect conformance: sleep() forgets what the chain ran", "[audio][effects]") {
    for (const Kind& kind : kinds()) {
        for (const bool stereo : {false, true}) {
            INFO(kind.name << (stereo ? ", stereo" : ", mono"));
            EffectChain used(std::span(&kind.sounding, 1), kRate);
            EffectChain fresh(std::span(&kind.sounding, 1), kRate);
            Frames before = burst(9600, 0, stereo);
            run(used, before);
            used.sleep();
            Frames again = burst(4800, 4800, stereo);
            Frames first = again;
            run(used, again);
            run(fresh, first);
            CHECK(again == first);
        }
    }
}

TEST_CASE("Effect conformance: at far settings too, neither the cut nor what was run is heard",
          "[audio][effects]") {
    constexpr std::array<std::size_t, 6> kSizes{1, 7, 64, 333, 1000, 17};
    for (const Kind& kind : kinds()) {
        for (const auto& [name, effect] : farSettings(kind)) {
            INFO(kind.name << ", " << name << " at its most");
            const std::span<const Effect> one(&effect, 1);
            const Frames in = burst(3000, 1000, true);
            EffectChain fresh(one, kRate);
            Frames once = in;
            const std::size_t all = in.left.size();
            run(fresh, once, std::span(&all, 1));
            // In pieces, then the same again after sleep().
            EffectChain used(one, kRate);
            Frames pieces = in;
            run(used, pieces, kSizes);
            CHECK(once == pieces);
            used.sleep();
            Frames again = in;
            run(used, again, std::span(&all, 1));
            CHECK(once == again);
        }
    }
}

TEST_CASE("Effect conformance: a colour turned on while a sound passes does not jump",
          "[audio][effects]") {
    for (const Kind& kind : colours()) {
        REQUIRE_FALSE(changesSound(*kind.neutral));
        for (const bool alone : {true, false}) {
            INFO(kind.name << (alone ? ", alone" : ", after another"));
            std::vector<Effect> effects{*kind.neutral};
            if (!alone) {
                effects.insert(effects.begin(), quieter());
            }
            EffectChain chain(effects, kRate);
            // Turned on at the sine's peak: a gap of a few frames there is a
            // step of 0.25, the sine's own steps up to 0.0033.
            Frames frames = sine(9600, 0.25);
            chain.process(part(frames.left, 0, 4800), {});
            effects.back() = kind.sounding;
            REQUIRE(chain.update(effects));
            for (std::size_t at = 4800; at < frames.left.size(); at += 480) {
                chain.process(part(frames.left, at, 480), {});
            }
            float steepest = 0.0f;
            for (std::size_t i = 4800; i < frames.left.size(); ++i) {
                steepest = std::max(steepest, std::abs(frames.left[i] - frames.left[i - 1]));
            }
            CHECK(steepest < 0.02f);
        }
    }
}

TEST_CASE("Effect conformance: a colour turned on in silence stands at once, whatever the blocks",
          "[audio][effects]") {
    constexpr std::size_t kNote = 72000; // past every tail
    for (const Kind& kind : colours()) {
        const auto moved = static_cast<std::size_t>(
            std::ranges::mismatch(kind.neutral->values, kind.sounding.values).in1 -
            kind.neutral->values.begin());
        // Turned on in the grid block [2304, 2560): by then the sound before
        // has ended, ends right there, or ends inside it.
        const std::vector<EffectLane> lanes{
            {.effect = 0,
             .parameter = moved,
             .points = {{.time = 0.0, .value = kind.neutral->values[moved]},
                        {.time = 2560.0 / kRate, .value = kind.sounding.values[moved]}}}};
        Effect changing = *kind.neutral;
        changing.changes.push_back({.parameter = moved, .value = kind.neutral->values[moved]});
        for (const std::size_t end : {std::size_t{2200}, std::size_t{2304}, std::size_t{2310}}) {
            INFO(kind.name << ", the sound before it " << end << " frames long");
            Frames song = burst(end, kNote - end, false);
            const Frames note = sine(6000, 0.5);
            song.left.insert(song.left.end(), note.left.begin(), note.left.end());
            const auto play = [&](std::size_t from, std::size_t block) {
                EffectChain chain(std::vector{changing}, kRate, lanes);
                std::vector<float> out = song.left;
                for (std::size_t at = from; at < out.size(); at += block) {
                    chain.process(part(out, at, std::min(block, out.size() - at)), {},
                                  static_cast<std::int64_t>(at), false);
                }
                return out;
            };
            const std::vector<float> whole = play(0, song.left.size());
            CHECK(play(0, 512) == whole);
            CHECK(play(0, 64) == whole);
            // Played from the rest, and as a chain made with it on gives it.
            const std::vector<float> rest = play(65536, 512);
            CHECK(std::ranges::equal(std::span(rest).subspan(kNote),
                                     std::span(whole).subspan(kNote)));
            EffectChain made(std::span(&kind.sounding, 1), kRate);
            Frames alone = note;
            run(made, alone);
            CHECK(std::ranges::equal(alone.left, std::span(whole).subspan(kNote)));
        }
        // By hand, the chain run over silence or put to sleep meanwhile.
        for (const bool slept : {false, true}) {
            INFO(kind.name << (slept ? ", by hand, put to sleep" : ", by hand"));
            EffectChain chain(std::span(&*kind.neutral, 1), kRate);
            Frames before = sine(480, 0.5);
            run(chain, before);
            Frames silence{std::vector<float>(480, 0.0f), {}};
            if (slept) {
                chain.sleep();
            } else {
                run(chain, silence);
            }
            REQUIRE(chain.update(std::span(&kind.sounding, 1)));
            EffectChain made(std::span(&kind.sounding, 1), kRate);
            Frames after = sine(4800, 0.5);
            Frames first = after;
            run(chain, after);
            run(made, first);
            CHECK(after == first);
        }
    }
}

TEST_CASE("Effect conformance: turned on again, it gives nothing of the sound before it was off",
          "[audio][effects]") {
    for (const Kind& kind : kinds()) {
        if (!kind.neutral) {
            continue;
        }
        INFO(kind.name);
        // A loud sine, then a quiet one that passes the effect by for a
        // quarter of a second, the chain awake.
        std::vector<Effect> effects{quieter(), kind.sounding};
        EffectChain used(effects, kRate);
        Frames loud = sine(9600, 0.5);
        run(used, loud);
        effects[1] = *kind.neutral;
        REQUIRE(used.update(effects));
        EffectChain fresh(effects, kRate);
        Frames passing = sine(12000, 0.001);
        Frames same = passing;
        run(used, passing);
        run(fresh, same);
        effects[1] = kind.sounding;
        REQUIRE(used.update(effects));
        REQUIRE(fresh.update(effects));
        Frames after = sine(24000, 0.001);
        Frames first = after;
        run(used, after);
        run(fresh, first);
        CHECK(peak(after) < 1.5f * peak(first));
    }
}

TEST_CASE("Effect conformance: bypassed, an effect gives the sound as it comes",
          "[audio][effects]") {
    for (const Kind& kind : kinds()) {
        for (const bool stereo : {false, true}) {
            INFO(kind.name << (stereo ? ", stereo" : ", mono"));
            EffectChain chain(std::span(&kind.sounding, 1), kRate);
            Frames sound = burst(4800, 0, stereo);
            run(chain, sound);
            Effect bypassed = kind.sounding;
            bypassed.bypassed = true;
            REQUIRE(chain.update(std::span(&bypassed, 1)));
            // The crossfade, then the sound as it comes.
            Frames fading = burst(kBlock, 0, stereo);
            run(chain, fading);
            const Frames in = burst(4800, 0, stereo);
            Frames out = in;
            run(chain, out);
            CHECK(out == in);
        }
    }
}

TEST_CASE("Effect conformance: settings that leave the sound as it is leave it so",
          "[audio][effects]") {
    for (const Kind& kind : kinds()) {
        if (!kind.neutral) {
            continue;
        }
        for (const bool stereo : {false, true}) {
            INFO(kind.name << (stereo ? ", stereo" : ", mono"));
            // core::changesSound() and the chain agree: skipped.
            EffectChain chain(std::span(&*kind.neutral, 1), kRate);
            const Frames in = burst(4800, 4800, stereo);
            Frames out = in;
            run(chain, out);
            CHECK(out == in);
        }
    }
}
