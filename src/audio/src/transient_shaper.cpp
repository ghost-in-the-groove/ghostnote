// SPDX-License-Identifier: AGPL-3.0-or-later
// The transient shaper as the audio thread runs it (ADR-0349): the attack and
// the sustain of each sound raised or lowered, from the difference of a fast
// and a slow follower of its level. The difference is a ratio, so what it does
// is the same at any level, and it needs no threshold. No lookahead: the gain
// follows the sound sample by sample, and it is applied to that same sample.
// On demand (ADR-0412), the lows below a frequency are left as they are, a
// Linkwitz-Riley crossover splitting the sound; and the clip is the
// saturation core's, at 2x, its few frames of latency reported, what its
// filters ring past full scale held there.
#include <ghostnote/core/transient_curve.hpp>

#include "colour.hpp"
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>

namespace ghostnote::audio::detail {

namespace {

using TsP = core::TransientShaperParameter;

// dB per unit of log2 of a power, and of a level, and their inverses.
constexpr double kDbPerLog2Power = 3.010299956639812;
constexpr double kLog2PerDb = 1.0 / 6.020599913279624;
// Samples between two flushes of the followers, counted from the last reset,
// so that the render and playback flush at the same frames.
constexpr int kFlushEvery = 64;

using core::TransientFollowers;
using Followers = TransientFollowers;

class TransientShaper final : public EffectProcessor {
public:
    TransientShaper(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate), clipper_(sampleRate) {
        takeFirst();
        primed_ = true;
    }

protected:
    void take(std::span<const double> values, bool snapping) noexcept override {
        const bool snap = snapping || !primed_;
        const bool was = changes();
        const double speed = values[TsP::kSpeed] / 100.0;
        steps_ = core::TransientSteps::at(values[TsP::kSpeed], rate_);
        link_ = values[TsP::kLink] / 100.0;
        clip_ = values[TsP::kClip] != 0.0;
        // The saturation's clip, hard at full scale, undriven (ADR-0412).
        clipper_.set(clip_ ? core::EffectColour::Clip : core::EffectColour::None, 0.0, snap);
        takeLows(values[TsP::kLows], snap);
        attack_.retune(values[TsP::kAttack], snap);
        sustain_.retune(values[TsP::kSustain], snap);
        output_.retune(std::pow(10.0, values[TsP::kOutput] / 20.0), snap);
        mix_.retune(values[TsP::kMix] / 100.0, snap);
        shapes_ = attack_.now != 0.0f || attack_.to != 0.0f || sustain_.now != 0.0f ||
                  sustain_.to != 0.0f;
        // What it remembers of a sound, only if it shapes: the values alone.
        tail_ = shapes_ || anyMoves()
                    ? static_cast<std::int64_t>(std::ceil(
                          core::kTransientTailTimes * core::kTransientLetGoSeconds / speed * rate_))
                    : 0;
        if (primed_ && !was && changes()) {
            clearState(); // back from passing the sound: from a reset state
        }
    }

    [[nodiscard]] bool changes() const noexcept override {
        const bool mixed = mix_.now != 0.0f || mix_.to != 0.0f;
        // One whose values move during the song runs all the time, so that
        // its followers always know the sound.
        return anyMoves() || (shapes_ && mixed) || output_.now != 1.0f || output_.to != 1.0f ||
               clip_ || clipper_.sounds();
    }

    // What it remembers of a sound, the crossover's ringing while it splits
    // the lows off, and the clip's.
    [[nodiscard]] std::int64_t tailFrames() const noexcept override {
        return tail_ + (lows() ? crossoverTail(lowsAt_, rate_) : 0) + clipper_.tailFrames();
    }

    [[nodiscard]] std::int64_t latencyFrames() const noexcept override {
        return clipper_.latencyFrames();
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        if (lows()) {
            runLinked<true>(left, right);
            if (!lows()) {
                lowsState_ = {}; // faded out: it starts afresh when turned on again
            }
        } else {
            runLinked<false>(left, right);
        }
        clipper_.process(left, right);
        if (clip_) {
            // What the core's filters ring past full scale after a hard clip
            // (up to 6 dB on a start raised 24 dB) is held there: it never
            // goes beyond full scale.
            hold(left);
            hold(right);
        }
    }

    void clear() noexcept override {
        clearState();
        clipper_.reset();
    }

    void enter() noexcept override { clipper_.enter(); }

private:
    // The clip is not among it: turned on, it crosses in by itself.
    void clearState() noexcept {
        followers_ = {};
        sinceFlush_ = 0;
        lowsState_ = {};
    }

    static void hold(std::span<float> frames) noexcept {
        for (float& x : frames) {
            x = std::clamp(x, -1.0f, 1.0f);
        }
    }

    // Whether the lows are left alone, or fading in or out of it.
    [[nodiscard]] bool lows() const noexcept { return amount_.to > 0.0f || amount_.now > 0.0f; }

    // Takes the frequency the lows are left alone below, 0 for none, as the
    // utility takes the one it keeps them mono below (ADR-0386): its tan
    // glides, and turned on or off it fades in or out over kGlideFrames.
    void takeLows(double frequency, bool snap) noexcept {
        const bool on = frequency > 0.0;
        if (on) {
            lowsAt_ = std::clamp(frequency, kLowestCrossover, 0.45 * rate_);
        }
        const double g = std::tan(std::numbers::pi * lowsAt_ / rate_);
        if (snap || (on && !lows())) {
            // At its frequency at once, fading in from nothing.
            if (!lows()) {
                lowsState_ = {};
            }
            g_.retune(g, true);
        } else if (on) {
            g_.retune(g, false);
        }
        amount_.retune(on ? 1.0 : 0.0, snap);
        if (snap && !on) {
            lowsState_ = {};
        }
    }

    template <bool kLows>
    void runLinked(std::span<float> left, std::span<float> right) noexcept {
        if (right.empty()) {
            run<false, true, kLows>(left.data(), nullptr, left.size());
        } else if (link_ >= 1.0) {
            run<true, true, kLows>(left.data(), right.data(), left.size());
        } else {
            run<true, false, kLows>(left.data(), right.data(), left.size());
        }
    }

    // Runs it over `count` samples of `left` and `right` (null for mono),
    // its sides listening as one or each as it is mixed, with its state in
    // locals while it runs: MSVC, which has no type-based alias analysis,
    // would otherwise read every member again after each store to the frames.
    template <bool kStereo, bool kLinked, bool kLows>
    void run(float* left, float* right, std::size_t count) noexcept {
        const core::TransientSteps steps = steps_;
        const double link = link_;
        Glide attack = attack_;
        Glide sustain = sustain_;
        Glide output = output_;
        Glide mix = mix_;
        std::array<Followers, 2> followers = followers_;
        int sinceFlush = sinceFlush_;
        [[maybe_unused]] std::array<CrossoverState, 2> lowsState = lowsState_;
        [[maybe_unused]] Glide g = g_;
        [[maybe_unused]] Glide amount = amount_;
        [[maybe_unused]] Cut tuning = Cut::at(static_cast<double>(g.now));
        // The ratios that start the dead zone.
        const double up = std::pow(10.0, core::kTransientDeadDb / 10.0);
        const double down = 1.0 / up;

        // The gain in dB a signal of `power` gets: the followers move on, and
        // their ratio, in dB, past the dead zone, is how sharp a start (it
        // is above) or how fast a fall (below) the sound is.
        const auto shaping = [&](Followers& f, double power, double attackDb, double sustainDb) {
            core::advanceFollowers(f, steps, power);
            const double ratio =
                (f.fast + core::kTransientFloorPower) / (f.slow + core::kTransientFloorPower);
            if (ratio > up) {
                return core::transientAttackGainDb(kDbPerLog2Power * fastLog2(ratio), attackDb);
            }
            if (ratio < down) {
                return core::transientSustainGainDb(kDbPerLog2Power * fastLog2(ratio), sustainDb);
            }
            return 0.0;
        };
        // A side's share of its frame: the dry sound and the shaped, and the
        // output gain.
        const auto shareOf = [&](double gainDb, double mixed, double out) {
            if (gainDb == 0.0) {
                return static_cast<float>(out);
            }
            const double gain = fastExp2(gainDb * kLog2PerDb);
            return static_cast<float>(((1.0 - mixed) + (mixed * gain)) * out);
        };
        // A side's sample with its share: all of it, or, the lows left alone,
        // the band above it only, the two crossed as the amount fades.
        [[maybe_unused]] float lowsAmount = 0.0f;
        [[maybe_unused]] float outGain = 1.0f;
        const auto heard = [&]([[maybe_unused]] CrossoverState& state, float x, float share) {
            const float whole = x * share;
            if constexpr (!kLows) {
                return whole;
            } else {
                float below = 0.0f;
                float above = 0.0f;
                state.run(tuning, x, below, above);
                const float split = (below * outGain) + (above * share);
                return whole + (lowsAmount * (split - whole));
            }
        };

        for (std::size_t i = 0; i < count; ++i) {
            const double attackDb = static_cast<double>(attack.next());
            const double sustainDb = static_cast<double>(sustain.next());
            const double out = static_cast<double>(output.next());
            const double mixed = static_cast<double>(mix.next());
            if constexpr (kLows) {
                if (g.gliding()) {
                    tuning = Cut::at(static_cast<double>(g.next()));
                }
                lowsAmount = amount.next();
                outGain = static_cast<float>(out);
            }
            const float inLeft = left[i];
            const double powerLeft = static_cast<double>(inLeft) * static_cast<double>(inLeft);
            if constexpr (!kStereo) {
                const double db = shaping(followers[0], powerLeft, attackDb, sustainDb);
                left[i] = heard(lowsState[0], inLeft, shareOf(db, mixed, out));
            } else {
                const float inRight = right[i];
                const double powerRight =
                    static_cast<double>(inRight) * static_cast<double>(inRight);
                if constexpr (kLinked) {
                    const double db =
                        shaping(followers[0], std::max(powerLeft, powerRight), attackDb, sustainDb);
                    const float share = shareOf(db, mixed, out);
                    left[i] = heard(lowsState[0], inLeft, share);
                    right[i] = heard(lowsState[1], inRight, share);
                } else {
                    const double both = std::max(powerLeft, powerRight);
                    const double dbLeft =
                        shaping(followers[0], (link * both) + ((1.0 - link) * powerLeft), attackDb,
                                sustainDb);
                    const double dbRight =
                        shaping(followers[1], (link * both) + ((1.0 - link) * powerRight), attackDb,
                                sustainDb);
                    left[i] = heard(lowsState[0], inLeft, shareOf(dbLeft, mixed, out));
                    right[i] = heard(lowsState[1], inRight, shareOf(dbRight, mixed, out));
                }
            }
            if (++sinceFlush == kFlushEvery) {
                sinceFlush = 0;
                for (Followers& f : followers) {
                    f.fast = f.fast < kTinyPower ? 0.0 : f.fast;
                    f.slow = f.slow < kTinyPower ? 0.0 : f.slow;
                }
            }
        }
        if constexpr (kStereo && kLinked) {
            followers[1] = followers[0]; // both sides heard the same, for a link that drops
        }
        attack_ = attack;
        sustain_ = sustain;
        output_ = output;
        mix_ = mix;
        followers_ = followers;
        sinceFlush_ = sinceFlush;
        if constexpr (kLows) {
            lowsState_ = lowsState;
            g_ = g;
            amount_ = amount;
        }
    }

    static constexpr double kTinyPower = 1e-20;

    double rate_;
    bool primed_ = false;
    // As its values stand.
    core::TransientSteps steps_{};
    double link_ = 1.0;
    bool clip_ = false;
    bool shapes_ = false;
    std::int64_t tail_ = 0;
    Glide attack_{};
    Glide sustain_{};
    Glide output_{};
    Glide mix_{};
    // Its memory of the sound.
    std::array<Followers, 2> followers_{};
    int sinceFlush_ = 0;
    // The lows left alone: the frequency last turned on, its tan gliding, how
    // much of the split sound is taken (0 to 1) and each side's crossover.
    double lowsAt_ = kLowestCrossover;
    Glide g_{};
    Glide amount_{};
    std::array<CrossoverState, 2> lowsState_{};
    // The clip, the saturation core's (ADR-0412).
    Colour clipper_;
};

} // namespace

std::unique_ptr<EffectProcessor> makeTransientShaper(const core::Effect& effect,
                                                     double sampleRate) {
    return std::make_unique<TransientShaper>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
