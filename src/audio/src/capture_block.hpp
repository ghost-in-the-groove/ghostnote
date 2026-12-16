// SPDX-License-Identifier: AGPL-3.0-or-later
// A rig's capture block as the audio thread runs it (ADR-0410, section 9):
// the capture its file holds, prepared on a worker, between an input gain and
// an output level that brings its loudness to the others'.
#pragma once

#include <ghostnote/audio/capture.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "effect_processor.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>

namespace ghostnote::audio::detail {

/// A capture block: passes the sound through until it holds a capture
/// (hold()), then runs it in mono, in pieces of at most its maxFrames().
/// Asleep without a reset: its tail is the capture's settle time, so its
/// chain sleeps only once the capture gives silence, and waking (clear())
/// settles it, which costs nothing then.
class CaptureBlock final : public EffectProcessor {
public:
    /// A block with `effect`'s values and no capture yet.
    CaptureBlock(const core::Effect& effect, double sampleRate);
    ~CaptureBlock() override;
    CaptureBlock(const CaptureBlock&) = delete;
    CaptureBlock& operator=(const CaptureBlock&) = delete;
    CaptureBlock(CaptureBlock&&) = delete;
    CaptureBlock& operator=(CaptureBlock&&) = delete;

    /// Before it runs (the worker that makes its rig): plays `capture`.
    void hold(std::unique_ptr<Capture> capture) noexcept;

    /// Any thread: the samples that reached it above full scale, after its
    /// input gain, since it was made.
    [[nodiscard]] std::uint64_t clips() const noexcept {
        return clips_.load(std::memory_order_relaxed);
    }

    /// Any thread: counts them from 0 again.
    void resetClips() noexcept { clips_.store(0, std::memory_order_relaxed); }

    /// The capture it plays, null for none.
    [[nodiscard]] const Capture* capture() const noexcept { return capture_.get(); }

protected:
    void take(std::span<const double> values, bool snap) noexcept override;
    [[nodiscard]] bool changes() const noexcept override { return capture_ != nullptr; }
    [[nodiscard]] std::int64_t tailFrames() const noexcept override;
    [[nodiscard]] std::int64_t latencyFrames() const noexcept override;
    void process(std::span<float> left, std::span<float> right) noexcept override;
    void clear() noexcept override;

private:
    // A gain that glides to where it goes over kGlideFrames frames.
    struct Gain {
        float now = 1.0f;
        float to = 1.0f;
        float step = 0.0f;
        int gliding = 0;
        void set(float gain, bool snap) noexcept;
        [[nodiscard]] float next() noexcept;
    };

    std::unique_ptr<Capture> capture_;
    float levelling_ = 1.0f; // brings its loudness to kCaptureLoudness
    double input_ = 0.0;     // dB, as taken
    double level_ = 0.0;     // dB, as taken
    Gain in_{};
    Gain out_{};
    std::atomic<std::uint64_t> clips_{0};
};

} // namespace ghostnote::audio::detail
