// SPDX-License-Identifier: AGPL-3.0-or-later
// The delay as the audio thread runs it (ADR-0346): echoes at a time in ms or
// in note values from the tempo map, each the feedback's share of the last,
// through a low and a high cut in the loop, each side its own or bouncing
// from one side to the other; a new time crossfaded from the old one, never
// glided, so that the echoes keep their pitch.
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

namespace {

using DelP = core::DelayParameter;
using core::DelayMode;

// The longest time in ms (the parameter's top) and the longest any time
// reaches, in note values too.
constexpr double kMostMs = 2000.0;
constexpr double kMostSeconds = 4.0;
// A new time is crossfaded in over this long.
constexpr double kFadeSeconds = 0.02;
// The tail runs until the echoes have fallen this far below the first.
constexpr double kTailDb = 100.0;
// The top of the high cut: there, none.
constexpr double kNoHighCut = 20000.0;

// The weight of the new time after `t` (0 to 1) of a crossfade: a smooth
// step, so that its slope is 0 where it starts and where it ends.
[[nodiscard]] inline float smoothStep(float t) noexcept {
    return t * t * (3.0f - (2.0f * t));
}

class Delay final : public EffectProcessor {
public:
    Delay(const core::Effect& effect, double sampleRate, double longestWhole)
        : EffectProcessor(effect), rate_(sampleRate),
          fadeFrames_(std::max(1, static_cast<int>(std::lround(kFadeSeconds * sampleRate)))) {
        // Room for the longest time in ms, or a whole note at the slowest
        // tempo of the song, whichever is longer, up to kMostSeconds.
        const double seconds = std::min(std::max(kMostMs / 1000.0, longestWhole), kMostSeconds);
        length_ = static_cast<std::int32_t>(std::ceil(seconds * sampleRate)) + 1;
        memory_.assign(2 * static_cast<std::size_t>(length_), 0.0f);
        takeFirst();
        primed_ = true;
    }

    [[nodiscard]] bool followsTempo() const noexcept override { return true; }

    void tempo(double secondsPerWhole, bool snap) noexcept override {
        perWhole_ = secondsPerWhole;
        if (syncWholes_ > 0.0) {
            retime(snap);
        }
    }

protected:
    void take(std::span<const double> values, bool snapping) noexcept override {
        const bool snap = snapping || !primed_;
        timeMs_ = values[DelP::kTime];
        syncWholes_ = syncWholes(values[DelP::kTimeNote]);
        retime(snap);
        feedback_.retune(values[DelP::kFeedback] / 100.0, snap);
        pingPong_ = static_cast<DelayMode>(values[DelP::kMode]) == DelayMode::PingPong;
        lowCutOn_ = values[DelP::kLowCut] > 0.0;
        if (lowCutOn_) {
            lowCut_.tune(values[DelP::kLowCut], rate_);
        }
        highCutOn_ = values[DelP::kHighCut] < kNoHighCut;
        if (highCutOn_) {
            highCut_.tune(values[DelP::kHighCut], rate_);
        }
        width_.retune(values[DelP::kWidth] / 100.0, snap);
        mix_.retune(values[DelP::kMix] / 100.0, snap);
        retail();
    }

    [[nodiscard]] bool changes() const noexcept override {
        return mix_.left > 0 || mix_.now > 0.0f;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return tail_; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        if (right.empty()) {
            runMono(left);
        } else if (pingPong_) {
            runStereo<true>(left, right);
        } else {
            runStereo<false>(left, right);
        }
    }

    void clear() noexcept override {
        std::ranges::fill(memory_, 0.0f);
        at_ = 0;
        cuts_ = {};
        // The time where it goes.
        if (pending_ > 0) {
            to_ = pending_;
        }
        from_ = to_;
        pending_ = 0;
        fadeLeft_ = 0;
        retail();
    }

private:
    // The time in frames from the values and the tempo: crossfaded to from
    // where it stands, after the crossfade under way if one is, or, with
    // `snap`, there at once.
    void retime(bool snap) noexcept {
        const double seconds = std::min(
            syncWholes_ > 0.0 ? syncWholes_ * perWhole_ : timeMs_ / 1000.0, kMostSeconds);
        const auto frames = static_cast<std::int32_t>(
            std::clamp(std::llround(seconds * rate_), 1LL, static_cast<long long>(length_)));
        if (snap) {
            from_ = frames;
            to_ = frames;
            pending_ = 0;
            fadeLeft_ = 0;
        } else if (fadeLeft_ > 0) {
            // Taken once this crossfade ends; none if it ends there anyway.
            pending_ = frames == to_ ? 0 : frames;
        } else if (frames != to_) {
            from_ = to_;
            to_ = frames;
            fadeLeft_ = fadeFrames_;
        }
        retail();
    }

    // The tail from the values alone: echoes at the longest time they stand
    // at or move to, until the feedback has taken them kTailDb down, and the
    // crossfade's frames.
    void retail() noexcept {
        const double feedback =
            std::max(static_cast<double>(feedback_.now), static_cast<double>(feedback_.to));
        double echoes = 1.0;
        if (feedback > 0.0) {
            echoes += std::ceil(kTailDb / (-20.0 * std::log10(feedback)));
        }
        const std::int32_t longest = std::max({from_, to_, pending_});
        tail_ = static_cast<std::int64_t>(echoes * static_cast<double>(longest)) + fadeFrames_ + 1;
    }

    // The crossfade's weight of the new time this frame, its end starting
    // the time taken while it ran.
    float fadeStep() noexcept {
        if (fadeLeft_ == 0) {
            return 1.0f;
        }
        const float t = 1.0f - (static_cast<float>(fadeLeft_) / static_cast<float>(fadeFrames_));
        if (--fadeLeft_ == 0) {
            from_ = to_;
            if (pending_ > 0) {
                to_ = pending_;
                pending_ = 0;
                fadeLeft_ = fadeFrames_;
            }
        }
        return smoothStep(t);
    }

    // The sample of `line` written `delay` frames (1 to length_) before the
    // next one goes at `at`.
    [[nodiscard]] float read(const float* line, std::int32_t at,
                             std::int32_t delay) const noexcept {
        std::int32_t i = at - delay;
        if (i < 0) {
            i += length_;
        }
        return line[i];
    }

    // The echo of `line` this frame: at the time, or between the old and the
    // new time while a crossfade runs, `from` and `to` as they stood before
    // fadeStep() moved them.
    [[nodiscard]] float echo(const float* line, std::int32_t at, std::int32_t from, std::int32_t to,
                             float weight) const noexcept {
        const float now = read(line, at, to);
        if (weight >= 1.0f) {
            return now;
        }
        const float was = read(line, at, from);
        return was + (weight * (now - was));
    }

    // The loop's cuts on `x`, side `side`.
    [[nodiscard]] float cut(float x, std::size_t side) noexcept {
        if (lowCutOn_) {
            x = cuts_[side].high(lowCut_, x);
        }
        if (highCutOn_) {
            x = cuts_[2 + side].low(highCut_, x);
        }
        return flush(x);
    }

    void runMono(std::span<float> frames) noexcept {
        float* line = memory_.data();
        std::int32_t at = at_;
        for (float& sample : frames) {
            const std::int32_t from = from_;
            const std::int32_t to = to_;
            const float weight = fadeStep();
            const float feedback = feedback_.next();
            const float mix = mix_.next();
            static_cast<void>(width_.next());
            const float wet = echo(line, at, from, to, weight);
            const float dry = sample;
            line[at] = cut(dry + (feedback * wet), 0);
            if (++at == length_) {
                at = 0;
            }
            sample = dry + (mix * (wet - dry));
        }
        at_ = at;
    }

    template <bool PingPong>
    void runStereo(std::span<float> left, std::span<float> right) noexcept {
        float* lineLeft = memory_.data();
        float* lineRight = lineLeft + length_;
        std::int32_t at = at_;
        const std::size_t n = left.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::int32_t from = from_;
            const std::int32_t to = to_;
            const float weight = fadeStep();
            const float feedback = feedback_.next();
            const float width = width_.next();
            const float mix = mix_.next();
            const float wetLeft = echo(lineLeft, at, from, to, weight);
            const float wetRight = echo(lineRight, at, from, to, weight);
            const float dryLeft = left[i];
            const float dryRight = right[i];
            if constexpr (PingPong) {
                // Both sides into the left, each echo then to the other side.
                lineLeft[at] = cut((0.5f * (dryLeft + dryRight)) + (feedback * wetRight), 0);
                lineRight[at] = cut(feedback * wetLeft, 1);
            } else {
                lineLeft[at] = cut(dryLeft + (feedback * wetLeft), 0);
                lineRight[at] = cut(dryRight + (feedback * wetRight), 1);
            }
            if (++at == length_) {
                at = 0;
            }
            const float mid = 0.5f * (wetLeft + wetRight);
            const float side = 0.5f * (wetLeft - wetRight) * width;
            left[i] = dryLeft + (mix * (mid + side - dryLeft));
            right[i] = dryRight + (mix * (mid - side - dryRight));
        }
        at_ = at;
    }

    double rate_;
    int fadeFrames_;
    // Each side's line, length_ frames, one after the other, allocated once.
    std::vector<float> memory_;
    std::int32_t length_ = 0;
    std::int32_t at_ = 0; // where the next frame goes
    // The time in frames: crossfading from `from_` to `to_` while fadeLeft_
    // is above 0, then to `pending_` if it is.
    std::int32_t from_ = 1;
    std::int32_t to_ = 1;
    std::int32_t pending_ = 0;
    int fadeLeft_ = 0;
    double timeMs_ = 0.0;
    double syncWholes_ = 0.0;
    double perWhole_ = kNoTempo;
    Glide feedback_{};
    Glide width_{};
    Glide mix_{};
    bool pingPong_ = false;
    bool lowCutOn_ = false;
    bool highCutOn_ = false;
    Cut lowCut_{};
    Cut highCut_{};
    std::array<CutState, 4> cuts_{}; // each side's low cut, then each side's high cut
    std::int64_t tail_ = 0;
    bool primed_ = false;
};

} // namespace

std::unique_ptr<EffectProcessor> makeDelay(const core::Effect& effect, double sampleRate,
                                           double longestWhole) {
    return std::make_unique<Delay>(effect, sampleRate, longestWhole);
}

} // namespace ghostnote::audio::detail
