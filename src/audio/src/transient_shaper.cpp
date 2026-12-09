// SPDX-License-Identifier: AGPL-3.0-or-later
// The transient shaper as the audio thread runs it (ADR-0349): the attack and
// the sustain of each sound raised or lowered, from the difference of a fast
// and a slow follower of its level. The difference is a ratio, so what it does
// is the same at any level, and it needs no threshold. No lookahead and no
// latency: the gain follows the sound sample by sample, and it is applied to
// that same sample.
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace ghostnote::audio::detail {

namespace {

using TsP = core::TransientShaperParameter;

// dB per unit of log2 of a power, and of a level, and their inverses.
constexpr double kDbPerLog2Power = 3.010299956639812;
constexpr double kLog2PerDb = 1.0 / 6.020599913279624;
// The seconds, at a speed of 100 %, of the three followers: the sound's power
// smoothed (the fast follower), which the slow follower chases up and lets go
// of down. The fast one is slow enough that a low note's waves do not move
// it much (a rectified wave of 41 Hz moves it by under 1 dB), the slow one
// stays up long enough after a hit that what falls away from it is a tail.
constexpr double kFastSeconds = 0.015;
constexpr double kChaseSeconds = 0.025;
constexpr double kLetGoSeconds = 0.300;
// Followers that sit within this many dB of each other move nothing: a steady
// sound, and the waves of a low note, keep their level.
constexpr double kDeadDb = 0.8;
// Past the dead zone, the dB at which the attack, and the sustain, are
// all the way in: the shaping grows with how sharp the start or how fast the
// fall is, up to what was asked.
constexpr double kAttackRangeDb = 5.0;
constexpr double kSustainRangeDb = 2.5;
// A power added to both followers before their ratio: silence is not a start
// (-120 dBFS).
constexpr double kFloorPower = 1e-12;
// The tail, in times the slow follower's: what it remembers of a sound has
// then fallen by 17 dB, and a start after it is a start.
constexpr double kTailTimes = 4.0;
// Samples between two flushes of the followers, counted from the last reset,
// so that the render and playback flush at the same frames.
constexpr int kFlushEvery = 64;
// What the soft limit leaves alone, and the room it bends into (the master's
// soft knee, which this is the same as).
constexpr float kKnee = 0.75f;
constexpr float kRoom = 1.0f - kKnee;

// A one-pole's step for a time constant of `seconds` at `rate`.
double stepOf(double seconds, double rate) noexcept {
    return 1.0 - std::exp(-1.0 / (seconds * rate));
}

// A sample bent smoothly toward full scale beyond a knee.
float softLimit(float sample) noexcept {
    const float magnitude = std::abs(sample);
    if (magnitude <= kKnee) {
        return sample;
    }
    return std::copysign(kKnee + (kRoom * std::tanh((magnitude - kKnee) / kRoom)), sample);
}

// What the detector remembers of one signal.
struct Followers {
    double fast = 0.0;
    double slow = 0.0;
};

class TransientShaper final : public EffectProcessor {
public:
    TransientShaper(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate) {
        takeFirst();
        primed_ = true;
    }

protected:
    void take(std::span<const double> values, bool snapping) noexcept override {
        const bool snap = snapping || !primed_;
        const bool was = changes();
        const double speed = values[TsP::kSpeed] / 100.0;
        fast_ = stepOf(kFastSeconds / speed, rate_);
        chase_ = stepOf(kChaseSeconds / speed, rate_);
        letGo_ = stepOf(kLetGoSeconds / speed, rate_);
        link_ = values[TsP::kLink] / 100.0;
        clip_ = values[TsP::kClip] != 0.0;
        attack_.retune(values[TsP::kAttack], snap);
        sustain_.retune(values[TsP::kSustain], snap);
        output_.retune(std::pow(10.0, values[TsP::kOutput] / 20.0), snap);
        mix_.retune(values[TsP::kMix] / 100.0, snap);
        shapes_ = attack_.now != 0.0f || attack_.to != 0.0f || sustain_.now != 0.0f ||
                  sustain_.to != 0.0f;
        // What it remembers of a sound, only if it shapes: the values alone.
        tail_ =
            shapes_ || anyMoves()
                ? static_cast<std::int64_t>(std::ceil(kTailTimes * kLetGoSeconds / speed * rate_))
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
               clip_;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return tail_; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        if (right.empty()) {
            run<false, true>(left.data(), nullptr, left.size());
        } else if (link_ >= 1.0) {
            run<true, true>(left.data(), right.data(), left.size());
        } else {
            run<true, false>(left.data(), right.data(), left.size());
        }
    }

    void clear() noexcept override { clearState(); }

private:
    void clearState() noexcept {
        followers_ = {};
        sinceFlush_ = 0;
    }

    // Runs it over `count` samples of `left` and `right` (null for mono),
    // its sides listening as one or each as it is mixed, with its state in
    // locals while it runs: MSVC, which has no type-based alias analysis,
    // would otherwise read every member again after each store to the frames.
    template <bool kStereo, bool kLinked>
    void run(float* left, float* right, std::size_t count) noexcept {
        const double fast = fast_;
        const double chase = chase_;
        const double letGo = letGo_;
        const double link = link_;
        const bool clip = clip_;
        Glide attack = attack_;
        Glide sustain = sustain_;
        Glide output = output_;
        Glide mix = mix_;
        std::array<Followers, 2> followers = followers_;
        int sinceFlush = sinceFlush_;
        // The ratios that start the dead zone.
        const double up = std::pow(10.0, kDeadDb / 10.0);
        const double down = 1.0 / up;

        // The gain in dB a signal of `power` gets: the followers move on, and
        // their ratio, in dB, past the dead zone, is how sharp a start (it
        // is above) or how fast a fall (below) the sound is.
        const auto shaping = [&](Followers& f, double power, double attackDb, double sustainDb) {
            f.fast += fast * (power - f.fast);
            f.slow += (f.fast > f.slow ? chase : letGo) * (f.fast - f.slow);
            const double ratio = (f.fast + kFloorPower) / (f.slow + kFloorPower);
            if (ratio > up) {
                const double over = (kDbPerLog2Power * fastLog2(ratio)) - kDeadDb;
                return attackDb * std::min(over / kAttackRangeDb, 1.0);
            }
            if (ratio < down) {
                const double under = (-kDbPerLog2Power * fastLog2(ratio)) - kDeadDb;
                return sustainDb * std::min(under / kSustainRangeDb, 1.0);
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
        const auto bent = [&](float sample) {
            return clip ? softLimit(sample) : sample;
        };

        for (std::size_t i = 0; i < count; ++i) {
            const double attackDb = static_cast<double>(attack.next());
            const double sustainDb = static_cast<double>(sustain.next());
            const double out = static_cast<double>(output.next());
            const double mixed = static_cast<double>(mix.next());
            const float inLeft = left[i];
            const double powerLeft = static_cast<double>(inLeft) * static_cast<double>(inLeft);
            if constexpr (!kStereo) {
                const double db = shaping(followers[0], powerLeft, attackDb, sustainDb);
                left[i] = bent(inLeft * shareOf(db, mixed, out));
            } else {
                const float inRight = right[i];
                const double powerRight =
                    static_cast<double>(inRight) * static_cast<double>(inRight);
                if constexpr (kLinked) {
                    const double db =
                        shaping(followers[0], std::max(powerLeft, powerRight), attackDb, sustainDb);
                    const float share = shareOf(db, mixed, out);
                    left[i] = bent(inLeft * share);
                    right[i] = bent(inRight * share);
                } else {
                    const double both = std::max(powerLeft, powerRight);
                    const double dbLeft =
                        shaping(followers[0], (link * both) + ((1.0 - link) * powerLeft), attackDb,
                                sustainDb);
                    const double dbRight =
                        shaping(followers[1], (link * both) + ((1.0 - link) * powerRight), attackDb,
                                sustainDb);
                    left[i] = bent(inLeft * shareOf(dbLeft, mixed, out));
                    right[i] = bent(inRight * shareOf(dbRight, mixed, out));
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
        attack_ = attack;
        sustain_ = sustain;
        output_ = output;
        mix_ = mix;
        followers_ = followers;
        sinceFlush_ = sinceFlush;
    }

    static constexpr double kTinyPower = 1e-20;

    double rate_;
    bool primed_ = false;
    // As its values stand.
    double fast_ = 0.0;
    double chase_ = 0.0;
    double letGo_ = 0.0;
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
};

} // namespace

std::unique_ptr<EffectProcessor> makeTransientShaper(const core::Effect& effect,
                                                     double sampleRate) {
    return std::make_unique<TransientShaper>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
