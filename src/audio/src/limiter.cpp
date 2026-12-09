// SPDX-License-Identifier: AGPL-3.0-or-later
// The limiter as the audio thread runs it (ADR-0348): a brickwall that looks
// 5 ms ahead. Each frame's peak (the samples', or the true peak between
// them) asks for the gain that brings it to the ceiling; the least asked for
// over the lookahead is held, lets go at the release (slower after limiting
// long, with auto release), and is smoothed by two moving averages whose
// lengths add up to the lookahead, so that the gain is down in time for every
// peak and the sound, delayed as long, never goes above the ceiling.
#include "effect_parts.hpp"
#include "effect_processor.hpp"
#include "true_peak.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

namespace {

using LimP = core::LimiterParameter;

// How long before a peak the gain starts to come down: the lookahead.
constexpr double kLookaheadSeconds = 0.005;
// With auto release, limiting that lasts brings down a second, slow gain,
// which charges this many times slower than the release and lets go this
// many times slower: after a hit the gain comes back at the release, after a
// long stretch of limiting it comes back gently (the compressor's two stages,
// ADR-0343).
constexpr double kSlowCharge = 4.0;
constexpr double kSlowRelease = 5.0;
// A point between two samples is made of the kTruePeakSpan samples around
// it, so every one of them is held under it: a frame's peak is the largest
// point of the kTruePeakSpan stretches between samples whose points it is
// part of, the last of which comes out of the interpolator this many frames
// after the frame itself.
constexpr std::size_t kDetectorFrames = kTruePeakFrames + (kTruePeakSpan / 2) - 1;
// A reduction this small is none: 1 minus it is 1 in a float.
constexpr float kNoReduction = 1e-9f;

// The lookahead in frames at `rate`: odd, so that its two moving averages
// are as long as each other.
[[nodiscard]] std::size_t windowFrames(double rate) noexcept {
    auto frames = static_cast<std::size_t>(std::lround(kLookaheadSeconds * rate));
    frames = std::max<std::size_t>(frames, 3);
    return frames % 2 == 0 ? frames + 1 : frames;
}

// A factor of `seconds`' time constant at `rate`, per frame.
[[nodiscard]] float pole(double seconds, double rate) noexcept {
    return static_cast<float>(std::exp(-1.0 / (seconds * rate)));
}

// The least of the last `window` values pushed: a queue of those that may
// still be the least, rising from its front, each with the count of the
// push that brought it.
class MovingMinimum {
public:
    explicit MovingMinimum(std::size_t window)
        : window_(static_cast<std::uint32_t>(window)),
          mask_(static_cast<std::uint32_t>(std::bit_ceil(window + 1) - 1)), values_(mask_ + 1),
          stamps_(mask_ + 1) {}

    // Pushes `value` as push number `stamp` (one more each time) and returns
    // the least of the last `window`.
    float push(float value, std::uint32_t stamp) noexcept {
        while (end_ != begin_ && values_[(end_ - 1) & mask_] >= value) {
            --end_;
        }
        values_[end_ & mask_] = value;
        stamps_[end_ & mask_] = stamp;
        ++end_;
        if (stamp - stamps_[begin_ & mask_] >= window_) {
            ++begin_;
        }
        return values_[begin_ & mask_];
    }

    void clear() noexcept {
        begin_ = 0;
        end_ = 0;
    }

private:
    std::uint32_t window_;
    std::uint32_t mask_;
    std::vector<float> values_;
    std::vector<std::uint32_t> stamps_;
    std::uint32_t begin_ = 0;
    std::uint32_t end_ = 0;
};

// The mean of the last `length` values pushed, summed again from them each
// time it has gone round, so that rounding never builds up and the mean
// depends on those values alone.
class MovingMean {
public:
    explicit MovingMean(std::size_t length)
        : values_(length, 1.0f), share_(1.0 / static_cast<double>(length)) {
        clear();
    }

    float push(float value) noexcept {
        sum_ += static_cast<double>(value) - static_cast<double>(values_[at_]);
        values_[at_] = value;
        if (++at_ == values_.size()) {
            at_ = 0;
            sum_ = 0.0;
            for (const float v : values_) {
                sum_ += static_cast<double>(v);
            }
        }
        return static_cast<float>(sum_ * share_);
    }

    // Back to a gain of 1 over its whole length.
    void clear() noexcept {
        std::ranges::fill(values_, 1.0f);
        sum_ = static_cast<double>(values_.size());
        at_ = 0;
    }

private:
    std::vector<float> values_;
    double share_;
    double sum_ = 0.0;
    std::size_t at_ = 0;
};

class Limiter final : public EffectProcessor {
public:
    Limiter(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate), window_(windowFrames(sampleRate)),
          latency_(static_cast<std::int64_t>(window_ - 1 + kDetectorFrames)),
          mask_(std::bit_ceil(static_cast<std::size_t>(latency_) + 1) - 1),
          line_{std::vector<float>(mask_ + 1), std::vector<float>(mask_ + 1)}, minimum_(window_),
          smooth_{MovingMean((window_ + 1) / 2), MovingMean((window_ + 1) / 2)} {
        takeFirst();
        primed_ = true;
    }

    [[nodiscard]] float gainReduction() const noexcept override {
        return reduction_.load(std::memory_order_relaxed);
    }

protected:
    void take(std::span<const double> values, bool snapping) noexcept override {
        const bool snap = snapping || !primed_;
        gain_.retune(std::pow(10.0, values[LimP::kGain] / 20.0), snap);
        ceiling_.retune(std::pow(10.0, values[LimP::kCeiling] / 20.0), snap);
        const double release = values[LimP::kRelease] / 1000.0;
        release_ = pole(release, rate_);
        slowCharge_ = pole(kSlowCharge * release, rate_);
        slowRelease_ = pole(kSlowRelease * release, rate_);
        auto_ = values[LimP::kAutoRelease] != 0.0;
        truePeak_ = values[LimP::kTruePeak] != 0.0;
    }

    // Whatever its settings, a peak above its ceiling is held there.
    [[nodiscard]] bool changes() const noexcept override { return true; }

    // Once its input is silent, what is still in its lookahead comes out;
    // its gain then has nothing to act on.
    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return latency_; }

    // The same whatever its values, so that a render can make up for it
    // (ADR-0348): the lookahead and the true peak's filter, run or not.
    [[nodiscard]] std::int64_t latencyFrames() const noexcept override { return latency_; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const std::size_t n = left.size();
        const bool stereo = !right.empty();
        // The state in locals for the run (ADR-0343: no aliasing analysis
        // to keep it in registers otherwise).
        float* const lineLeft = line_[0].data();
        float* const lineRight = line_[1].data();
        const std::size_t mask = mask_;
        const auto delay = static_cast<std::size_t>(latency_);
        std::size_t at = at_;
        std::uint32_t stamp = stamp_;
        float fast = fast_;
        float slow = slow_;
        float* const points = points_.data();
        std::size_t pointAt = pointAt_;
        const float release = release_;
        const float slowCharge = slowCharge_;
        const float slowRelease = slowRelease_;
        const bool automatic = auto_;
        const bool truePeak = truePeak_;
        float least = 1.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float gain = gain_.next();
            const float ceiling = ceiling_.next();
            const float l = left[i] * gain;
            const float r = stereo ? right[i] * gain : 0.0f;
            lineLeft[at] = l;
            lineRight[at] = r;
            history_[0].push(l);
            history_[1].push(r);
            // The peak of the frame kDetectorFrames back: its sample's, or,
            // with the true peak, the largest point it is part of.
            float peak = 0.0f;
            if (truePeak) {
                f4::F4 found = f4::magnitude(history_[0].points());
                if (stereo) {
                    found = f4::larger(found, f4::magnitude(history_[1].points()));
                }
                pointAt = (pointAt == 0 ? kTruePeakSpan : pointAt) - 1;
                points[pointAt] = f4::largest(found);
                points[pointAt + kTruePeakSpan] = points[pointAt];
                const float* const last = points + pointAt;
                peak = f4::largest(f4::larger(f4::larger(f4::loadu(last), f4::loadu(last + 4)),
                                              f4::loadu(last + 8)));
            } else {
                const std::size_t frame = (at - kDetectorFrames) & mask;
                peak = std::max(std::abs(lineLeft[frame]), std::abs(lineRight[frame]));
            }
            const float asked = peak > ceiling ? ceiling / peak : 1.0f;
            const float held = minimum_.push(asked, stamp++);
            // The release on what is taken off (1 minus the gain), which
            // falls to nothing, where a gain rising to 1 would stop a step
            // short of it in a float.
            const float needed = 1.0f - held;
            fast = std::max(needed, fast * release);
            float most = fast;
            if (automatic) {
                slow = needed > slow ? needed + ((slow - needed) * slowCharge) : slow * slowRelease;
                most = std::max(fast, slow);
            }
            const float wanted = most < kNoReduction ? 1.0f : std::min(held, 1.0f - most);
            const float applied = smooth_[1].push(smooth_[0].push(wanted));
            least = std::min(least, applied);
            const std::size_t out = (at - delay) & mask;
            // A tiny sound under a deep reduction would turn denormal.
            left[i] = flush(lineLeft[out] * applied);
            if (stereo) {
                right[i] = flush(lineRight[out] * applied);
            }
            at = (at + 1) & mask;
        }
        at_ = at;
        stamp_ = stamp;
        fast_ = fast < kNoReduction ? 0.0f : fast;
        slow_ = automatic && slow >= kNoReduction ? slow : 0.0f;
        pointAt_ = pointAt;
        reduction_.store(least < 1.0f ? -20.0f * std::log10(least) : 0.0f,
                         std::memory_order_relaxed);
    }

    void clear() noexcept override {
        std::ranges::fill(line_[0], 0.0f);
        std::ranges::fill(line_[1], 0.0f);
        history_[0].clear();
        history_[1].clear();
        minimum_.clear();
        smooth_[0].clear();
        smooth_[1].clear();
        at_ = 0;
        stamp_ = 0;
        fast_ = 0.0f;
        slow_ = 0.0f;
        points_.fill(0.0f);
        pointAt_ = 0;
        reduction_.store(0.0f, std::memory_order_relaxed);
    }

private:
    double rate_;
    std::size_t window_;
    std::int64_t latency_;
    std::size_t mask_;
    // Each side's sound, delayed by the latency.
    std::array<std::vector<float>, 2> line_;
    std::array<TruePeakHistory, 2> history_{};
    MovingMinimum minimum_;
    std::array<MovingMean, 2> smooth_;
    Glide gain_{};
    Glide ceiling_{};
    float release_ = 0.0f;
    float slowCharge_ = 0.0f;
    float slowRelease_ = 0.0f;
    bool auto_ = true;
    bool truePeak_ = true;
    bool primed_ = false;
    // Audio thread only, but for the reduction.
    std::size_t at_ = 0;
    std::uint32_t stamp_ = 0;
    float fast_ = 0.0f; // what the release takes off
    float slow_ = 0.0f; // what the slow stage takes off, with auto release
    // The largest point of each of the last kTruePeakSpan stretches between
    // samples, newest first, held twice over.
    std::array<float, 2 * kTruePeakSpan> points_{};
    std::size_t pointAt_ = 0;
    std::atomic<float> reduction_{0.0f};
};

} // namespace

std::unique_ptr<EffectProcessor> makeLimiter(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Limiter>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
