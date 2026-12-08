// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects as the audio thread runs it (ADR-0340).
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ghostnote::audio {

namespace detail {
class EffectProcessor;
}

/// The effects of one chain of a song (a track's, a bus's or the master's,
/// ADR-0340), made into processors that run over blocks of frames in place.
///
/// Two threads use a chain. The control thread (or a worker preparing a song)
/// makes it, which allocates, and hands it new values with update(); the
/// audio thread calls process(), sleep() and awake(), which never allocate,
/// lock, wait or throw. Values reach the audio thread through atomics: each
/// effect takes them at the start of the next block that runs it.
///
/// Nothing is computed that does not change the sound: a bypassed effect, or
/// one at settings that leave the sound as it is, is skipped, and the chain
/// falls asleep once its input has been silent for longer than its tail. It
/// sleeps and wakes on the samples alone, so its output does not depend on
/// how the frames are split into blocks: playback and the offline render give
/// the same samples.
class EffectChain {
public:
    /// A chain with no effect: process() leaves the frames as they are.
    EffectChain() noexcept;
    /// The effects of `effects`, in order, at `sampleRate`. `effects` must be
    /// a chain core::checkEffects() accepts. Not real-time safe.
    EffectChain(std::span<const core::Effect> effects, double sampleRate);
    ~EffectChain();
    EffectChain(EffectChain&&) noexcept;
    EffectChain& operator=(EffectChain&&) noexcept;
    EffectChain(const EffectChain&) = delete;
    EffectChain& operator=(const EffectChain&) = delete;

    /// Whether it has no effect at all.
    [[nodiscard]] bool empty() const noexcept { return effects_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return effects_.size(); }

    /// Whether it holds `effects`' kinds in the same order, so that update()
    /// takes their values.
    [[nodiscard]] bool fits(std::span<const core::Effect> effects) const noexcept;

    /// Control thread: hands every value and bypass flag of `effects` to the
    /// audio thread, which takes them at its next block. Returns false, handing
    /// nothing over, when the chain does not fit `effects` (fits()): the
    /// caller makes a new chain then. Never waits for the audio thread.
    bool update(std::span<const core::Effect> effects) noexcept;

    /// Audio thread: runs the chain over `left` and, for stereo frames,
    /// `right` (empty for mono frames, of the same size otherwise), in place.
    void process(std::span<float> left, std::span<float> right) noexcept;

    /// Audio thread: forgets what it was running, as after a seek: the next
    /// sound it gets wakes it from a reset state.
    void sleep() noexcept;

    /// Audio thread, or any thread while it does not run: the frames by
    /// which its output lags its input, summed over the effects that run as
    /// their values stand (a compressor's lookahead or oversampling,
    /// ADR-0343). Nothing makes up for it yet.
    [[nodiscard]] std::int64_t latency() const noexcept;

    /// Any thread: the most effect `effect` took off the sound in the last
    /// block it ran, in dB, for the meters (ADR-0343): 0 for an effect that
    /// takes nothing off, or for none. Never waits for the audio thread.
    [[nodiscard]] float gainReduction(std::size_t effect) const noexcept;

    /// Whether it has a tail still to run, so that its output may not be
    /// silent though its input is.
    [[nodiscard]] bool awake() const noexcept { return !asleep_; }

private:
    std::vector<std::unique_ptr<detail::EffectProcessor>> effects_;
    std::int64_t quiet_ = 0; // silent frames at the end of the input so far
    bool asleep_ = true;
};

} // namespace ghostnote::audio
