// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the audio thread copies what the meters read (ADR-0386): a ring for
// each meter, filled only while one reads it.
#pragma once

#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sample_ring.hpp>

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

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
///
/// A point inside a chain (ADR-0424) is fed by the chain itself: at the start
/// of the block the tap is hooked onto the chain that holds its effect
/// (EffectChain::tap()), which copies the frames around the effect into the
/// tap's own buffers as it runs; the block's end writes them to the ring. One
/// inside a rig (ADR-0448) is fed by the rig the same way (Rig::tap()).
class MeterTaps {
public:
    /// Taps for a player at `sampleRate` whose blocks hold at most
    /// `maxBlockFrames`: each ring holds about 170 ms, and at least two
    /// blocks. Allocates no ring yet.
    MeterTaps(double sampleRate, std::size_t maxBlockFrames);

    /// Where a tap's point inside a chain is in the song playing: its
    /// chain, and its effects' identifiers in order; none for a chain the
    /// song does not have.
    struct ChainFound {
        EffectChain* chain = nullptr;
        std::span<const core::EffectId> ids;
    };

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
        // back), how many bands each has and how many effects. At a rig's
        // output, its blocks' and their identifiers: one is put in its place
        // after the reduction of the block there before is put back to 0, so
        // that a reader that finds it the same before and after it takes the
        // reduction has that block's.
        std::array<std::array<std::atomic<float>, kMeteredBands>, kMeteredEffects> reduction{};
        std::array<std::atomic<std::size_t>, kMeteredEffects> bands{};
        std::atomic<std::size_t> effects{0};
        std::array<std::atomic<core::RigBlockId>, kMeteredEffects> blocks{};
        std::uint32_t generation = 0; // the meter's that holds the tap
        // A point inside a chain or a rig: the effect's identifier, or the
        // rig's and the block's, written by the meter before its `want`; the
        // frames the chain or the rig copies, made by the first such meter (a
        // block's worth each side) and kept.
        std::atomic<core::EffectId> effect{0};
        std::atomic<core::RigId> rig{0};
        std::atomic<core::RigBlockId> block{0};
        std::vector<float> insideLeft;
        std::vector<float> insideRight;
        // Audio thread only: `serving` as it stands, its point, the effect
        // and where in its chain, and the chain or the rig hooked for the
        // block.
        std::uint64_t served = 0;
        std::uint64_t point = 0;
        MeterPoint inside{};
        EffectTap link{};
        EffectChain* hooked = nullptr;
        Rig* hookedRig = nullptr;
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

        /// Hooks the taps of points inside a chain onto their chains for the
        /// block: `find(place)` gives the chain at a core::ChainPlace in the
        /// song playing (ChainFound), in which each finds its effect by its
        /// identifier; and those inside a rig onto their rigs, which
        /// `findRig(track, id)` gives, null for one that track does not play.
        /// Before the chains and the rigs run.
        template <typename Find, typename FindRig>
        void hook(Find&& find, FindRig&& findRig) noexcept {
            for (std::uint32_t rest = inside_; rest != 0; rest &= rest - 1) {
                const auto t = static_cast<std::size_t>(std::countr_zero(rest));
                Tap& tap = *taps_->taps_[t];
                if (tap.inside.insideRig()) {
                    hookOnRig(tap, findRig(tap.inside.track, tap.inside.rig));
                    continue;
                }
                const ChainFound found = find(tap.inside.place());
                hookOn(tap, found);
            }
        }

        /// Ends a block of `frames`: silence for every point read and not
        /// fed (a track that played nothing, a bus asleep, a player idle);
        /// for a point inside a chain or a rig, what it copied, then silence.
        void end(std::size_t frames) noexcept;

    private:
        friend class MeterTaps;
        void feed(MeterPoint point, std::span<const float> left, std::span<const float> right,
                  const EffectChain& chain) noexcept;

        // Hooks `tap` onto the chain `found` holding its effect, if any.
        static void hookOn(Tap& tap, const ChainFound& found) noexcept;
        // Hooks `tap` onto `rig`, if it holds its block.
        static void hookOnRig(Tap& tap, Rig* rig) noexcept;
        // Hands the meter what the blocks of the rig `tap` is hooked on took
        // off during the block, at the rig's output.
        static void takeReductions(Tap& tap) noexcept;

        MeterTaps* taps_ = nullptr;
        std::uint32_t reading_ = 0; // a bit for each tap read this block
        std::uint32_t fed_ = 0;     // and for each fed
        std::uint32_t inside_ = 0;  // and for each of a point inside a chain or a rig
    };

    /// Audio thread, at the start of a block: which taps meters read.
    [[nodiscard]] Block begin() noexcept;

private:
    double rate_;
    std::size_t capacity_;
    std::size_t blockFrames_;
    std::atomic<std::uint32_t> reading_{0}; // a bit for each tap a meter holds
    std::array<std::atomic<bool>, kMeterTaps> claimed_{};
    // Made by the meter that first takes them, before their bit is set;
    // never freed before the player.
    std::array<std::unique_ptr<Tap>, kMeterTaps> taps_{};
};

static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<float>::is_always_lock_free);
static_assert(std::atomic<core::EffectId>::is_always_lock_free);

} // namespace ghostnote::audio::detail
