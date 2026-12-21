// SPDX-License-Identifier: AGPL-3.0-or-later
// The gate as the audio thread runs it (ADR-0427), in two modes.
//
// Keyed by the notes: the track's notes are known ahead of time
// (Sequence::scoreLane()), so the gate needs no detector for noise to fool and
// no lookahead to pay. Its gain is a pure function of the song's frame: up in
// a straight line over the attack so that it is all the way open at the
// frame the note starts, open until the note is let go and the hold has
// passed, then down in a straight line over the release, to the range. As it
// depends on the frame alone, it is the same however the frames are split
// into blocks, after a seek and across a loop, and a render gives what
// playback does. The frames it is given are those of the song `lead` frames
// on (a rig whose sound was made early to meet its latency, ADR-0410,
// section 8), which it reads the notes at.
//
// On a threshold: the detector listens through a band-pass filter tuned to the
// pick's attack (800 Hz to 5 kHz, 12 dB/oct Butterworth each side) so mains
// hum, low rumble and hiss do not falsely open the gate while the audio passes
// unfiltered; then a peak follower of the level (instant attack, 10 ms
// release), a Schmitt trigger (opens above the threshold, shuts below it less
// the hysteresis once the hold has run out) and a gain that goes to its target
// in a straight line at the attack and the release. It has no lookahead, so a
// sound is attenuated for the attack's first milliseconds.
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <utility>

namespace ghostnote::audio::detail {

namespace {

using GateP = core::GateParameter;

// The frame a note that is never let go ends at: far, with room to add to.
constexpr std::int64_t kForever = std::numeric_limits<std::int64_t>::max() / 4;
// The frames it works out the gain of at a time in notes mode.
constexpr std::size_t kBlock = 256;
// The threshold mode's follower lets go over this long.
constexpr double kFollowerSeconds = 0.010;
// The threshold mode's detector listens to the pick's attack band (12 dB/oct
// Butterworth each side), keeping hum, low rumble and hiss off the trigger
// while the audio path passes unfiltered.
constexpr double kTriggerHighPassHz = 800.0;
constexpr double kTriggerLowPassHz = 5000.0;

// One channel's state for the level-mode trigger band-pass filter.
struct TriggerFilter {
    CutState high{};
    CutState low{};

    [[nodiscard]] float process(const Cut& highPass, const Cut& lowPass, float x) noexcept {
        return low.low(lowPass, high.high(highPass, x));
    }

    void reset() noexcept {
        high = {};
        low = {};
    }
};

class Gate final : public EffectProcessor {
public:
    Gate(const core::Effect& effect, double rate) : EffectProcessor(effect), rate_(rate) {
        takeFirst();
        gain_ = floor_;
    }

    void keyTo(std::shared_ptr<const NoteSpans> spans, std::int64_t lead) override {
        spans_ = std::move(spans);
        lead_ = std::max<std::int64_t>(lead, 0);
        at_ = lead_;
    }

    /// How far it was shut at its deepest (ADR-0448).
    [[nodiscard]] float gainReduction() const noexcept override {
        return reduction_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] bool keyed() const noexcept override { return spans_ != nullptr; }

    void position(std::int64_t frame) noexcept override { at_ = frame + lead_; }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        static_cast<void>(snap);
        const bool level = values[GateP::kMode] == static_cast<double>(core::GateMode::Level);
        if (level != level_) {
            level_ = level;
            clear();
        }
        openAbove_ = std::pow(10.0, values[GateP::kThreshold] / 20.0);
        shutBelow_ = openAbove_ * std::pow(10.0, -values[GateP::kHysteresis] / 20.0);
        attack_ = std::max<std::int64_t>(1, frames(values[GateP::kAttack]));
        hold_ = frames(values[GateP::kHold]);
        release_ = std::max<std::int64_t>(1, frames(values[GateP::kRelease]));
        floor_ = static_cast<float>(std::pow(10.0, values[GateP::kRange] / 20.0));
        up_ = (1.0f - floor_) / static_cast<float>(attack_);
        down_ = (1.0f - floor_) / static_cast<float>(release_);
        follow_ = static_cast<float>(1.0 - std::exp(-1.0 / (kFollowerSeconds * rate_)));
        if (tunedRate_ != rate_) {
            triggerHigh_.tune(kTriggerHighPassHz, rate_);
            triggerLow_.tune(kTriggerLowPassHz, rate_);
            tunedRate_ = rate_;
        }
    }

    [[nodiscard]] bool changes() const noexcept override { return floor_ < 1.0f; }

    // Keyed by notes it keeps nothing of the sound; on a threshold, what the
    // trigger filter, the follower and the hold remember and the gain's way
    // down.
    [[nodiscard]] std::int64_t tailFrames() const noexcept override {
        if (!level_) {
            return 0;
        }
        return hold_ + release_ +
               static_cast<std::int64_t>(std::ceil(5.0 * kFollowerSeconds * rate_)) +
               crossoverTail(kTriggerHighPassHz, rate_);
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        least_ = 1.0f;
        if (level_) {
            runLevel(left, right);
        } else if (spans_ != nullptr) {
            runNotes(left, right);
        }
        reduction_.store(least_ < 1.0f ? -20.0f * std::log10(least_) : 0.0f,
                         std::memory_order_relaxed);
    }

    void clear() noexcept override {
        triggers_[0].reset();
        triggers_[1].reset();
        follower_ = 0.0f;
        open_ = false;
        holding_ = 0;
        gain_ = floor_;
    }

private:
    [[nodiscard]] std::int64_t frames(double milliseconds) const noexcept {
        return std::llround(milliseconds * 0.001 * rate_);
    }

    // The gain over the song's frames `from` to `from + count`, into `gains`;
    // false when it is 1 all over them, which `gains` then does not hold.
    bool fill(std::int64_t from, std::size_t count, float* gains) const noexcept {
        const NoteSpans& spans = *spans_;
        const std::int64_t to = from + static_cast<std::int64_t>(count);
        const std::int64_t reach = hold_ + release_;
        // The first note that still has something to give at `from`.
        auto note = std::ranges::lower_bound(
            spans, from, {}, [reach](const NoteSpan& span) { return span.off + reach; });
        if (note != spans.end() && note->on <= from && to <= note->off + hold_ + 1) {
            return false;
        }
        std::fill_n(gains, count, floor_);
        const float span = 1.0f - floor_;
        const auto raise = [&](std::int64_t first, std::int64_t last, auto&& shape) {
            for (std::int64_t s = std::max(first, from); s < std::min(last, to); ++s) {
                float& g = gains[s - from];
                g = std::max(g, shape(s));
            }
        };
        for (; note != spans.end() && note->on - attack_ < to; ++note) {
            const std::int64_t on = note->on;
            const std::int64_t end = note->off + hold_; // the last frame fully open
            // Up in a straight line, all the way open at the note's frame.
            raise(on - attack_, on, [&](std::int64_t s) {
                return floor_ + (span * static_cast<float>(s - (on - attack_)) * invAttack());
            });
            raise(on, end + 1, [](std::int64_t) { return 1.0f; });
            // Down in a straight line to the range.
            raise(end + 1, end + release_, [&](std::int64_t s) {
                return 1.0f - (span * static_cast<float>(s - end) * invRelease());
            });
        }
        return true;
    }

    [[nodiscard]] float invAttack() const noexcept { return 1.0f / static_cast<float>(attack_); }
    [[nodiscard]] float invRelease() const noexcept { return 1.0f / static_cast<float>(release_); }

    void runNotes(std::span<float> left, std::span<float> right) noexcept {
        const std::size_t n = left.size();
        const bool stereo = !right.empty();
        std::array<float, kBlock> gains;
        for (std::size_t done = 0; done < n; done += kBlock) {
            const std::size_t m = std::min(kBlock, n - done);
            if (fill(at_ + static_cast<std::int64_t>(done), m, gains.data())) {
                for (std::size_t i = 0; i < m; ++i) {
                    left[done + i] *= gains[i];
                    least_ = std::min(least_, gains[i]);
                }
                if (stereo) {
                    for (std::size_t i = 0; i < m; ++i) {
                        right[done + i] *= gains[i];
                    }
                }
            }
        }
        at_ += static_cast<std::int64_t>(n);
    }

    void runLevel(std::span<float> left, std::span<float> right) noexcept {
        const std::size_t n = left.size();
        const bool stereo = !right.empty();
        for (std::size_t i = 0; i < n; ++i) {
            float level = std::abs(triggers_[0].process(triggerHigh_, triggerLow_, left[i]));
            if (stereo) {
                level = std::max(
                    level, std::abs(triggers_[1].process(triggerHigh_, triggerLow_, right[i])));
            }
            follower_ += (level > follower_ ? 1.0f : follow_) * (level - follower_);
            follower_ = flush(follower_);
            if (!open_) {
                if (follower_ >= static_cast<float>(openAbove_)) {
                    open_ = true;
                    holding_ = hold_;
                }
            } else if (follower_ >= static_cast<float>(shutBelow_)) {
                holding_ = hold_;
            } else if (holding_ > 0) {
                --holding_;
            } else {
                open_ = false;
            }
            gain_ = open_ ? std::min(1.0f, gain_ + up_) : std::max(floor_, gain_ - down_);
            least_ = std::min(least_, gain_);
            left[i] *= gain_;
            if (stereo) {
                right[i] *= gain_;
            }
        }
    }

    double rate_;
    bool level_ = false; // on a threshold, not keyed by notes
    // Keyed by notes.
    std::shared_ptr<const NoteSpans> spans_{};
    std::int64_t lead_ = 0;
    std::int64_t at_ = 0; // the song's frame of the frames it runs next, plus lead_
    // As its values stand, in frames.
    std::int64_t attack_ = 1;
    std::int64_t hold_ = 0;
    std::int64_t release_ = 1;
    float floor_ = 0.0f;
    float up_ = 1.0f;
    float down_ = 1.0f;
    // On a threshold.
    double tunedRate_ = 0.0;
    Cut triggerHigh_{};
    Cut triggerLow_{};
    std::array<TriggerFilter, 2> triggers_{};
    double openAbove_ = 0.0;
    double shutBelow_ = 0.0;
    float follow_ = 0.0f;
    float follower_ = 0.0f;
    float gain_ = 0.0f;
    std::int64_t holding_ = 0;
    bool open_ = false;
    // The least its gain was over the block being run, and what that takes
    // off in dB, for the meters.
    float least_ = 1.0f;
    std::atomic<float> reduction_{0.0f};
};

} // namespace

std::shared_ptr<const NoteSpans> noteSpansOf(std::span<const MixPoint> lane, double rate) {
    auto spans = std::make_shared<NoteSpans>();
    bool open = false;
    for (const MixPoint& point : lane) {
        const std::int64_t frame = std::llround(point.time * rate);
        if (point.value > 0.0 && !open) {
            spans->push_back({.on = frame, .off = kForever});
            open = true;
        } else if (point.value <= 0.0 && open) {
            spans->back().off = frame;
            open = false;
        }
    }
    return spans;
}

bool sameNoteSpans(const NoteSpans& spans, std::span<const MixPoint> lane, double rate) noexcept {
    std::size_t at = 0;
    bool open = false;
    for (const MixPoint& point : lane) {
        const std::int64_t frame = std::llround(point.time * rate);
        if (point.value > 0.0 && !open) {
            if (at == spans.size() || spans[at].on != frame) {
                return false;
            }
            open = true;
        } else if (point.value <= 0.0 && open) {
            if (spans[at].off != frame) {
                return false;
            }
            ++at;
            open = false;
        }
    }
    if (open) {
        return at + 1 == spans.size() && spans[at].off == kForever;
    }
    return at == spans.size();
}

std::unique_ptr<EffectProcessor> makeGate(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Gate>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
