// SPDX-License-Identifier: AGPL-3.0-or-later
// The guitar cabinet (ADR-0410, section 10): one or two impulse responses,
// prepared on a worker into one response, kept once by its files and rate,
// and convolved in a rig's block.
#pragma once

#include <ghostnote/audio/slot_handover.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "convolution.hpp"
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::audio::detail {

/// The longest a cabinet's response rings once trimmed, in seconds.
inline constexpr double kMaxCabinetSeconds = 0.5;

/// Where a response's ringing is no longer heard: the energy left after it,
/// and the level before its first sound, relative to the whole (-60 dB).
inline constexpr double kCabinetUnheard = 1e-6;

/// Where `response`'s first sound is: its first sample within -60 dB of its
/// peak; its size when it is silent.
[[nodiscard]] std::size_t heardStart(std::span<const float> response) noexcept;

/// The frames of `response` after which less than kCabinetUnheard of its
/// energy is left, counted from 0.
[[nodiscard]] std::size_t heardEnd(std::span<const float> response) noexcept;

/// The gain that brings `response` at `sampleRate` to unity by its
/// A-weighted energy: the mean of its power over sixth-octave bands from
/// 63 Hz to 8 kHz (or the Nyquist frequency), each band weighted as the ear
/// weighs it, made 1. Two cabinets so levelled sound about as loud, whatever
/// their microphones and recordings. 1 for a silent response.
[[nodiscard]] double weightedGain(std::span<const float> response, double sampleRate);

/// The one response a cabinet's `files` (one or two impulse responses, WAV
/// at any rate, length and number of channels) make at `sampleRate`, those
/// missing (core::Asset::missing()) left out as if they were not there: each
/// read and its channels averaged; the silence before the first sound of
/// either trimmed from both (so that two microphones keep their timing), and
/// each one's unheard tail, at most kMaxCabinetSeconds; each resampled to
/// `sampleRate` (resample()), levelled (weightedGain()), and the two summed,
/// `blend` (0 to 100 %) of the second, and the sum levelled. A convolution
/// is linear, so one response sounds as both would at half the cost. An
/// error when a file is not a WAV that holds sound. Not real-time safe.
[[nodiscard]] std::expected<std::vector<float>, std::string>
cabinetSamples(std::span<const core::AssetRef> files, double blend, double sampleRate);

/// cabinetSamples() in partitions, kept once by its files' hashes, blend and
/// rate while any cabinet plays it, so that tracks with the same cabinet
/// share it (ADR-0410, section 10). Any thread; prepared outside the lock,
/// so two threads asking for the same new response may each prepare it.
[[nodiscard]] std::expected<std::shared_ptr<const ConvolutionResponse>, std::string>
cabinetResponse(std::span<const core::AssetRef> files, double blend, double sampleRate);

/// A cabinet block (EffectKind::Cabinet): its response convolved over a
/// track's frames in mono (two sides are summed and given back on both), at
/// its level. Without a response it passes the sound through as it is.
///
/// A new response comes from one writer thread at a time (a worker) through
/// offer(), which makes its convolution there and hands it to the audio
/// thread through ADR-0403's slots; the audio thread crossfades from the
/// old to the new over kCrossfadeFrames frames, both running only then, and
/// gives the old one back to be freed by the writer at its next offer().
class Cabinet final : public EffectProcessor {
public:
    /// A cabinet with `effect`'s level and no response yet.
    Cabinet(const core::Effect& effect, double sampleRate);
    ~Cabinet() override;
    Cabinet(const Cabinet&) = delete;
    Cabinet& operator=(const Cabinet&) = delete;
    Cabinet(Cabinet&&) = delete;
    Cabinet& operator=(Cabinet&&) = delete;

    /// Writer (one thread at a time): `response` from now on, null to pass
    /// the sound through; nothing when it is the one last offered. Allocates
    /// its convolution, and frees those the audio thread gave back.
    void offer(std::shared_ptr<const ConvolutionResponse> response);

    /// Writer: the response last offered.
    [[nodiscard]] const std::shared_ptr<const ConvolutionResponse>& offered() const noexcept {
        return offered_;
    }

    /// Audio thread: whether it convolves (or crossfades) rather than
    /// passing the sound through.
    [[nodiscard]] bool convolves() const noexcept { return current_ != nullptr || fading_; }

protected:
    void take(std::span<const double> values, bool snap) noexcept override;
    // A response offered and not yet taken counts, so that the next block
    // runs it and takes it (pickUp()).
    [[nodiscard]] bool changes() const noexcept override {
        return convolves() || previous_ != nullptr ||
               published_.load(std::memory_order_acquire) != seen_;
    }
    // The offered response's too: the chain asks before the block that takes it.
    [[nodiscard]] std::int64_t tailFrames() const noexcept override;
    void process(std::span<float> left, std::span<float> right) noexcept override;
    void clear() noexcept override;

private:
    // What the slots hold: a response's convolution ready to run, or none
    // for the sound passed through.
    struct Handed {
        std::unique_ptr<Convolution> convolution;
    };
    static constexpr std::size_t kRetired = 2;
    static constexpr std::size_t kChunk = 256;

    // Audio thread: takes a newer response than the one it runs, when no
    // crossfade runs and a place is free to give the old one back.
    void pickUp() noexcept;
    // Audio thread: gives `convolution` back to the writer to free, or keeps
    // it as previous_ until a place is free.
    void retire(std::unique_ptr<Convolution> convolution) noexcept;

    SlotHandover<Handed> slots_;
    std::array<std::atomic<Convolution*>, kRetired> retired_{};
    // The generation last published, for changes().
    std::atomic<std::uint64_t> published_{0};
    // The tail of the response last offered, for tailFrames().
    std::atomic<std::int64_t> offeredTail_{0};
    // Writer only.
    std::shared_ptr<const ConvolutionResponse> offered_;
    std::uint64_t generation_ = 0;
    // Audio thread only.
    std::uint64_t seen_ = 0;
    std::unique_ptr<Convolution> current_;
    std::unique_ptr<Convolution> previous_;
    bool fading_ = false;
    std::size_t faded_ = 0;
    Glide level_{.now = 1.0f, .to = 1.0f};
};

} // namespace ghostnote::audio::detail
