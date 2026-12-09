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

// The time in frames, crossfading from `from` to `to` while `left` frames of
// `frames` are left, then to `pending` if it is above 0.
struct Fade {
    std::int32_t from = 1;
    std::int32_t to = 1;
    std::int32_t pending = 0;
    int left = 0;
    int frames = 1;

    // The weight of `to` this frame (1 when it stands there), `from` and `to`
    // read before it moves them; a crossfade ending starts the pending one.
    float step() noexcept {
        if (left == 0) {
            return 1.0f;
        }
        const float t = 1.0f - (static_cast<float>(left) / static_cast<float>(frames));
        if (--left == 0) {
            from = to;
            if (pending > 0) {
                to = pending;
                pending = 0;
                left = frames;
            }
        }
        // A smooth step: its slope 0 where it starts and where it ends.
        return t * t * (3.0f - (2.0f * t));
    }
};

// The low and the high cut in the loop, each side's state.
struct Cuts {
    Cut low{};
    Cut high{};
    bool lowOn = false;
    bool highOn = false;
    std::array<CutState, 4> state{}; // each side's low cut, then each side's high cut

    [[nodiscard]] float run(float x, std::size_t side) noexcept {
        if (lowOn) {
            x = state[side].high(low, x);
        }
        if (highOn) {
            x = state[2 + side].low(high, x);
        }
        return flush(x);
    }
};

// The sample of `line` (`length` frames) written `delay` frames (1 to
// `length`) before the next one goes at `at`.
[[nodiscard]] inline float read(const float* line, std::int32_t length, std::int32_t at,
                                std::int32_t delay) noexcept {
    std::int32_t i = at - delay;
    if (i < 0) {
        i += length;
    }
    return line[i];
}

// The echo of `line` this frame: at `to`, or between `from` and `to` by
// `weight` while a crossfade runs.
[[nodiscard]] inline float echo(const float* line, std::int32_t length, std::int32_t at,
                                std::int32_t from, std::int32_t to, float weight) noexcept {
    const float now = read(line, length, at, to);
    if (weight >= 1.0f) {
        return now;
    }
    const float was = read(line, length, at, from);
    return was + (weight * (now - was));
}

class Delay final : public EffectProcessor {
public:
    Delay(const core::Effect& effect, double sampleRate, double longestWhole)
        : EffectProcessor(effect), rate_(sampleRate) {
        fade_.frames = std::max(1, static_cast<int>(std::lround(kFadeSeconds * sampleRate)));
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
        cuts_.lowOn = values[DelP::kLowCut] > 0.0;
        if (cuts_.lowOn) {
            cuts_.low.tune(values[DelP::kLowCut], rate_);
        }
        cuts_.highOn = values[DelP::kHighCut] < kNoHighCut;
        if (cuts_.highOn) {
            cuts_.high.tune(values[DelP::kHighCut], rate_);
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
        cuts_.state = {};
        // The time where it goes.
        if (fade_.pending > 0) {
            fade_.to = fade_.pending;
        }
        fade_.from = fade_.to;
        fade_.pending = 0;
        fade_.left = 0;
        longest_ = fade_.to;
        retail();
    }

private:
    // The time in frames from the values and the tempo: crossfaded to from
    // where it stands, after the crossfade under way if one is, or, with
    // `snap`, there at once.
    void retime(bool snap) noexcept {
        const double seconds =
            std::min(syncWholes_ > 0.0 ? syncWholes_ * perWhole_ : timeMs_ / 1000.0, kMostSeconds);
        const auto frames = static_cast<std::int32_t>(
            std::clamp(std::llround(seconds * rate_), 1LL, static_cast<long long>(length_)));
        if (snap) {
            fade_.from = frames;
            fade_.to = frames;
            fade_.pending = 0;
            fade_.left = 0;
        } else if (fade_.left > 0) {
            // Taken once this crossfade ends; none if it ends there anyway.
            fade_.pending = frames == fade_.to ? 0 : frames;
        } else if (frames != fade_.to) {
            fade_.from = fade_.to;
            fade_.to = frames;
            fade_.left = fade_.frames;
        }
        longest_ = std::max({fade_.from, fade_.to, fade_.pending});
        retail();
    }

    // The tail from the values alone: echoes at the longest time they stood
    // at or moved to when last taken, until the feedback has taken them
    // kTailDb down, and the crossfade's frames. It changes only where values
    // are taken, on the grid, never where a crossfade ends, so that where the
    // chain falls asleep does not depend on how the frames are split.
    void retail() noexcept {
        const double feedback =
            std::max(static_cast<double>(feedback_.now), static_cast<double>(feedback_.to));
        double echoes = 1.0;
        if (feedback > 0.0) {
            echoes += std::ceil(kTailDb / (-20.0 * std::log10(feedback)));
        }
        tail_ =
            static_cast<std::int64_t>(echoes * static_cast<double>(longest_)) + fade_.frames + 1;
    }

    // Each run works on the members: kept in locals and written back at the
    // end of the run, as the compressor's state is, it measured no faster
    // (ADR-0346, section 5).
    void runMono(std::span<float> frames) noexcept {
        float* line = memory_.data();
        const std::int32_t length = length_;
        std::int32_t at = at_;
        Fade& fade = fade_;
        Cuts& cuts = cuts_;
        Glide& feedback = feedback_;
        Glide& mix = mix_;
        for (float& sample : frames) {
            const std::int32_t from = fade.from;
            const std::int32_t to = fade.to;
            const float weight = fade.step();
            const float wet = echo(line, length, at, from, to, weight);
            const float dry = sample;
            line[at] = cuts.run(dry + (feedback.next() * wet), 0);
            if (++at == length) {
                at = 0;
            }
            sample = dry + (mix.next() * (wet - dry));
        }
        // The width means nothing to one side, but glides on.
        for (std::size_t i = 0; i < frames.size() && width_.gliding(); ++i) {
            static_cast<void>(width_.next());
        }
        at_ = at;
    }

    template <bool PingPong>
    void runStereo(std::span<float> left, std::span<float> right) noexcept {
        float* lineLeft = memory_.data();
        const std::int32_t length = length_;
        float* lineRight = lineLeft + length;
        std::int32_t at = at_;
        Fade& fade = fade_;
        Cuts& cuts = cuts_;
        Glide& feedback = feedback_;
        Glide& width = width_;
        Glide& mix = mix_;
        const std::size_t n = left.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::int32_t from = fade.from;
            const std::int32_t to = fade.to;
            const float weight = fade.step();
            const float g = feedback.next();
            const float wetLeft = echo(lineLeft, length, at, from, to, weight);
            const float wetRight = echo(lineRight, length, at, from, to, weight);
            const float dryLeft = left[i];
            const float dryRight = right[i];
            if constexpr (PingPong) {
                // Both sides into the left, each echo then to the other side.
                lineLeft[at] = cuts.run((0.5f * (dryLeft + dryRight)) + (g * wetRight), 0);
                lineRight[at] = cuts.run(g * wetLeft, 1);
            } else {
                lineLeft[at] = cuts.run(dryLeft + (g * wetLeft), 0);
                lineRight[at] = cuts.run(dryRight + (g * wetRight), 1);
            }
            if (++at == length) {
                at = 0;
            }
            const float m = mix.next();
            const float mid = 0.5f * (wetLeft + wetRight);
            const float side = 0.5f * (wetLeft - wetRight) * width.next();
            left[i] = dryLeft + (m * (mid + side - dryLeft));
            right[i] = dryRight + (m * (mid - side - dryRight));
        }
        at_ = at;
    }

    double rate_;
    // Each side's line, length_ frames, one after the other, allocated once.
    std::vector<float> memory_;
    std::int32_t length_ = 0;
    std::int32_t at_ = 0; // where the next frame goes
    Fade fade_{};
    std::int32_t longest_ = 1; // the longest of the fade's times when last taken
    double timeMs_ = 0.0;
    double syncWholes_ = 0.0;
    double perWhole_ = kNoTempo;
    Glide feedback_{};
    Glide width_{};
    Glide mix_{};
    bool pingPong_ = false;
    Cuts cuts_{};
    std::int64_t tail_ = 0;
    bool primed_ = false;
};

} // namespace

std::unique_ptr<EffectProcessor> makeDelay(const core::Effect& effect, double sampleRate,
                                           double longestWhole) {
    return std::make_unique<Delay>(effect, sampleRate, longestWhole);
}

} // namespace ghostnote::audio::detail
