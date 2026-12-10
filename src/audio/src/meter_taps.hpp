// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the audio thread copies what the meters read (ADR-0386): a ring for
// each meter, filled only while one reads it.
#pragma once

#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/sample_ring.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace ghostnote::audio::detail {

/// The most meters reading one player at once.
inline constexpr std::size_t kMeterTaps = 16;

/// The taps of one player: up to kMeterTaps meters, each reading one point
/// through a ring of its own that the audio thread alone fills and the
/// meter alone empties.
///
/// A tap is made, its ring with it, the first time a meter takes it, on the
/// control thread, and kept for the player's life: a later meter reuses it,
/// so that nothing is freed while the audio thread may still write to it. A
/// mask holds a bit for each tap a meter reads; with none, the audio thread
/// pays one atomic load a block. A meter asks for its point through the
/// tap's `want`, which carries a generation, and the audio thread answers in
/// `serving`, saying in `since` where in the ring that meter's frames begin:
/// whatever the tap held for the meter before it is skipped, even frames the
/// audio thread was still writing when the meter changed hands.
class MeterTaps {
public:
    /// Taps for a player at `sampleRate` whose blocks hold at most
    /// `maxBlockFrames`: each ring holds about 170 ms, and at least two
    /// blocks. Allocates no ring yet.
    MeterTaps(double sampleRate, std::size_t maxBlockFrames);

    /// Control thread: a meter of `point` on a free tap, or none when
    /// kMeterTaps meters read already. Allocates the tap's ring the first
    /// time.
    [[nodiscard]] static std::optional<Meter> meter(const std::shared_ptr<MeterTaps>& taps,
                                                    MeterPoint point);

    /// The frames a tap's ring holds.
    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }

    struct Tap {
        explicit Tap(std::size_t frames) : ring(2 * frames) {}

        SampleRing ring; // interleaved stereo frames
        // The meter's point and generation (key()), 0 for none: written by
        // the meter, read by the audio thread.
        std::atomic<std::uint64_t> want{0};
        // The `want` the audio thread copies frames for, and where in the
        // ring (its written() count) they begin: written by the audio thread.
        std::atomic<std::uint64_t> serving{0};
        std::atomic<std::size_t> since{0};
        // The deepest gain reduction of each band of each effect of the
        // point's chain since the meter last read it
        // (EffectChain::bandReduction(), the reader taking it and putting 0
        // back), how many bands each has and how many effects.
        std::array<std::array<std::atomic<float>, kMeteredBands>, kMeteredEffects> reduction{};
        std::array<std::atomic<std::size_t>, kMeteredEffects> bands{};
        std::atomic<std::size_t> effects{0};
        std::uint32_t generation = 0; // the meter's that holds the tap
        // Audio thread only: `serving` as it stands, and its point.
        std::uint64_t served = 0;
        std::uint64_t point = 0;
    };

    /// What a tap's `want` says: `point` asked for by its `generation`th
    /// meter. Never 0.
    [[nodiscard]] static std::uint64_t key(MeterPoint point, std::uint32_t generation) noexcept;
    /// The point of a tap's `want` (`key()`), without its generation.
    [[nodiscard]] static std::uint64_t pointOf(std::uint64_t key) noexcept {
        return key & 0xFF'FFFF'FFFFULL;
    }

    [[nodiscard]] Tap& tap(std::size_t t) noexcept { return *taps_[t]; }

    /// Meter: lets tap `t` go; the audio thread stops copying into it at its
    /// next block.
    void release(std::size_t t) noexcept;

    /// The audio thread's view of the taps for one block: which points are
    /// read, each copied when its frames are ready and the rest given
    /// silence at the end, so that every meter gets every frame of the
    /// block, in order.
    class Block {
    public:
        /// Whether any meter reads: false, nothing else costs anything.
        [[nodiscard]] bool active() const noexcept { return reading_ != 0; }

        /// The frames of track `index` after its chain, before its fader:
        /// `right` empty for a mono sound, heard on both sides.
        void track(std::size_t index, std::span<const float> left, std::span<const float> right,
                   const EffectChain& chain) noexcept {
            if (reading_ != 0) {
                feed(MeterPoint::ofTrack(index), left, right, chain);
            }
        }

        /// What `bus` returns into the mix, after its chain.
        void bus(core::Bus bus, std::span<const float> left, std::span<const float> right,
                 const EffectChain& chain) noexcept {
            if (reading_ != 0) {
                feed(MeterPoint::ofBus(bus), left, right, chain);
            }
        }

        /// The mix after the master's chain.
        void master(std::span<const float> left, std::span<const float> right,
                    const EffectChain& chain) noexcept {
            if (reading_ != 0) {
                feed(MeterPoint::master(), left, right, chain);
            }
        }

        /// Ends a block of `frames`: silence for every point read and not
        /// fed (a track that played nothing, a bus asleep, a player idle).
        void end(std::size_t frames) noexcept;

    private:
        friend class MeterTaps;
        void feed(MeterPoint point, std::span<const float> left, std::span<const float> right,
                  const EffectChain& chain) noexcept;

        MeterTaps* taps_ = nullptr;
        std::uint32_t reading_ = 0; // a bit for each tap read this block
        std::uint32_t fed_ = 0;     // and for each fed
    };

    /// Audio thread, at the start of a block: which taps meters read.
    [[nodiscard]] Block begin() noexcept;

private:
    double rate_;
    std::size_t capacity_;
    std::atomic<std::uint32_t> reading_{0}; // a bit for each tap a meter holds
    std::array<std::atomic<bool>, kMeterTaps> claimed_{};
    // Made by the meter that first takes them, before their bit is set;
    // never freed before the player.
    std::array<std::unique_ptr<Tap>, kMeterTaps> taps_{};
};

static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<float>::is_always_lock_free);

} // namespace ghostnote::audio::detail
