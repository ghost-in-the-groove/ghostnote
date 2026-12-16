// SPDX-License-Identifier: AGPL-3.0-or-later
// What a rig costs the audio thread (ADR-0410, section 12; ADR-0212): each
// kind of block timed once on this machine, kept in a store, summed for a
// rig and a song, and used to choose the size an automatic capture plays.
// Everything here runs off the audio thread.
#pragma once

#include <ghostnote/audio/capture.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::audio {

/// The frames of a block the costs are timed and predicted for: what a
/// typical device gives.
inline constexpr std::size_t kCostBlockFrames = 128;

/// The share of one core the song's rigs may take at most, so that a
/// capture's automatic quality plays the larger size only where the sum
/// stays under it (ADR-0410, section 12). Half a core: the audio thread also
/// runs the synthesizer, the mix, the buses and the device's own callback,
/// and a block's time on a machine that is doing other things reaches twice
/// its median.
inline constexpr double kRigBudget = 0.5;

/// Where timings are kept: the share of one core a kind of block takes at a
/// rate and a block size, by key (costKey()). The app keeps them with its
/// settings; headless runs keep them in memory or a file.
class CostStore {
public:
    virtual ~CostStore() = default;

    /// The share of a core (1.0 is all of it) kept for `key`, or none.
    [[nodiscard]] virtual std::optional<double> get(std::string_view key) const = 0;
    /// Keeps `share` for `key`, in place of what it held.
    virtual void put(std::string_view key, double share) = 0;
};

/// A store in memory, which reads and writes the text a file keeps: one line
/// for each key, its share and the key, separated by a space; lines that do
/// not read are skipped.
class MemoryCostStore final : public CostStore {
public:
    [[nodiscard]] std::optional<double> get(std::string_view key) const override;
    void put(std::string_view key, double share) override;

    [[nodiscard]] const std::map<std::string, double, std::less<>>& entries() const noexcept {
        return entries_;
    }
    [[nodiscard]] std::string text() const;
    /// Takes the entries `text` holds, over those held.
    void read(std::string_view text);

private:
    std::map<std::string, double, std::less<>> entries_;
};

/// The share of one core `block` takes at `sampleRate` over blocks of
/// kCostBlockFrames, timed now on the calling thread (the shortest of three
/// runs over a quarter of a second of a guitar-like sound); a capture at
/// `size`, played from `captures`. None when it cannot be played (a capture
/// with no source, or one the source refuses). Not real-time safe. Looks at
/// `stop`, when given, every few blocks and gives up, returning none, once it
/// is set: a run that takes a quarter of a second of sound stops within a
/// millisecond of it.
[[nodiscard]] std::optional<double> measureBlock(const core::RigBlock& block, double sampleRate,
                                                 const CaptureSource* captures = nullptr,
                                                 CaptureSize size = CaptureSize::Light,
                                                 const std::atomic<bool>* stop = nullptr);

/// What decides how much a block costs, as a key: its kind and what changes
/// its cost (a capture's file and size, a cabinet's response length in
/// buckets of 4096 frames, an amp's voicing, a compressor's oversampling), at
/// `sampleRate` and kCostBlockFrames. Only the blocks that cost enough to be
/// worth keeping have one: a capture, a cabinet, an amp, a reverb, a rotary
/// speaker, a multiband and an oversampled compressor, each at 0.2 % of a
/// core or more;
/// every other kind is at most 0.14 % and counts as nothing. Empty for those,
/// for a split, a mix, a block with no file to play and a bypassed block.
[[nodiscard]] std::string costKey(const core::RigBlock& block, double sampleRate,
                                  CaptureSize size = CaptureSize::Light);

/// The predicted cost of one block.
struct BlockCost {
    core::RigBlockId block = 0;
    std::string key;
    /// A share of one core, none when `key` is not in the store (0 for a
    /// block with no key).
    std::optional<double> share{};
};

/// The predicted cost of a rig at `sampleRate`: each block's and their sum.
struct RigCost {
    std::vector<BlockCost> blocks;
    /// The sum of what is known.
    double share = 0.0;
    /// Blocks whose key the store does not hold.
    std::size_t unmeasured = 0;
};

/// `rig`'s predicted cost; its captures at `sizes` (one per block, Light
/// where none is given), as RigLanes::sizes holds them.
[[nodiscard]] RigCost predictedCost(const core::Rig& rig, double sampleRate, const CostStore& store,
                                    std::span<const CaptureSize> sizes = {});

/// Times the blocks of `rig` whose cost `store` does not hold, by running
/// each for about a quarter of a second of a guitar-like sound (the best of
/// three runs, as a busy machine only ever adds time), and puts the results
/// in it. A capture is timed at both sizes. Runs on the calling thread: call
/// it off the audio thread, while the machine is idle. Returns the keys
/// timed.
std::vector<std::string> probeCosts(CostStore& store, const core::Rig& rig, double sampleRate,
                                    const CaptureSource* captures);

/// Why a capture plays the size it does.
enum class CaptureWhy : std::uint8_t {
    Chosen,     ///< its quality says (Light or Full)
    Exporting,  ///< automatic, in a render to a file: no budget, Full
    Unmeasured, ///< automatic, and its cost is not measured: Light
    Fits,       ///< automatic: Full, the song within the budget
    OverBudget, ///< automatic: Light, because Full would pass the budget
};

[[nodiscard]] std::string_view nameOf(CaptureWhy why) noexcept;

/// The size one capture block plays.
struct CaptureChoice {
    std::size_t track = 0;
    /// The rig it is in, by identifier.
    core::RigId rig = 0;
    /// Its place in that rig, and its identifier.
    std::size_t place = 0;
    core::RigBlockId block = 0;
    CaptureSize size = CaptureSize::Light;
    CaptureWhy why = CaptureWhy::Chosen;
    /// What it is predicted to cost at that size, none if not measured.
    std::optional<double> share{};
};

/// The sizes chosen for a song's captures.
struct CaptureChoices {
    std::vector<CaptureChoice> choices;
    /// The size of each block of each rig a track plays (RigLanes::sizes),
    /// by track, then by the rig's place in the track (empty for a rig it
    /// does not play).
    std::vector<std::vector<std::vector<CaptureSize>>> sizes;
    /// The predicted cost of the rigs the song plays at once, as chosen: of
    /// a track's, its two dearest, the rig in force and the one before it
    /// ringing on after a change (ADR-0432).
    double share = 0.0;
    double budget = 0.0;
    /// Blocks of the song's rigs the store holds nothing for.
    std::size_t unmeasured = 0;
    /// Whether `share` is within `budget`. False when even the smallest
    /// choices are over: the song will not fit.
    bool fits = true;

    /// The sizes of the rig at place `rig` of track `track`, none when the
    /// track does not play it.
    [[nodiscard]] std::span<const CaptureSize> of(std::size_t track,
                                                  std::size_t rig) const noexcept {
        return track < sizes.size() && rig < sizes[track].size()
                   ? std::span<const CaptureSize>(sizes[track][rig])
                   : std::span<const CaptureSize>();
    }
};

/// Chooses the size every capture block of the rigs `song`'s tracks play
/// (core::usedRigs()) plays (ADR-0410, section 12): where the quality is
/// Light or Full, that; where it is automatic, Full in a render to a file
/// (`exporting`), Light where `store` holds no cost for the capture, and
/// otherwise the largest size, capture by capture in track, rig and block
/// order, that keeps the song's rigs that sound at once (CaptureChoices::
/// share) within `budget` while the captures still to come play Light.
/// Decided when the song is prepared, never on the audio thread. `store` may
/// be null: nothing is measured.
[[nodiscard]] CaptureChoices chooseCaptureSizes(const core::Song& song, double sampleRate,
                                                const CostStore* store, double budget,
                                                bool exporting);

} // namespace ghostnote::audio
