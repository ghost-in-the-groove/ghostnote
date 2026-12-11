// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's rigs as playback and the offline render run them (ADR-0410,
// section 5; ADR-0432): the rig in force, and at a change of rig the one
// before it ringing on over silence until its tail has ended, each fed the
// track's sound through a lane of its own and put in step with the latest
// of them, their outputs summed.
#pragma once

#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

/// Where frames of a block are in the song: `count` frames from `at` in the
/// block, the song's from `frame` on, or all `held` at `frame` (counting in,
/// paused, past the end).
struct SongPiece {
    std::size_t at = 0;
    std::size_t count = 0;
    std::int64_t frame = 0;
    bool held = false;
};

/// Runs `rig` over a track's frames as runChain() runs a chain: as the
/// song's frames `pieces` say when a block follows the tempo or the score,
/// at once otherwise.
void runRig(Rig& rig, std::span<float> left, std::span<float> right,
            std::span<const SongPiece> pieces) noexcept;

/// The frames over which a track's sound moves from one rig's input to the
/// next one's at a change of rig.
inline constexpr std::int64_t kRigFadeFrames = 64;

/// A rig's share of its track's sound as it changes (Sequence::rigLanes()),
/// in frames: each change moves it in a straight line over kRigFadeFrames,
/// so that two rigs' shares add up to the whole sound all along.
struct RigShare {
    float start = 0.0f;                 ///< its share before the first change
    std::vector<std::int64_t> frames{}; ///< where its share starts to change
    std::vector<float> values{};        ///< the share it goes to there

    /// The share of `points` (a RigLane's) at `rate`, its changes made
    /// `early` frames before their time; `start` before any.
    [[nodiscard]] static RigShare of(std::span<const MixPoint> points, float start, double rate,
                                     std::int64_t early);
    /// Its share at `frame`.
    [[nodiscard]] float at(std::int64_t frame) const noexcept;
    /// Whether it is the same over `count` frames from `frame`, and which.
    [[nodiscard]] bool steady(std::int64_t frame, std::size_t count, float& share) const noexcept;

    friend bool operator==(const RigShare&, const RigShare&) = default;
};

/// One rig a track plays, by its identifier: shared with the next load that
/// keeps it, so that its tail rings on.
struct PlayedRig {
    core::RigId id = 0;
    std::shared_ptr<Rig> rig{};
    /// The frames it is late by as loaded (Rig::latencyOf()): the rigs of a
    /// track are put in step with the latest.
    std::int64_t latency = 0;
};

/// A track's rigs as the audio thread runs them. A track that plays one rig
/// runs it in place, as before rig changes; one that changes rig feeds each
/// rig its lane's share of the sound, runs those fed or still ringing, and
/// sums them. A rig neither fed nor ringing sleeps: it costs its memory
/// only. The lanes are worked out by the sequencer (Sequence::rigLanes());
/// the audio thread learns nothing new.
class TrackRigs {
public:
    /// `rigs`: those the track plays (core::usedRigs()), the first from the
    /// start; `lanes`: the sequence's lanes into them, none when it plays
    /// the first alone; `early`: the frames its sound is made ahead of the
    /// song (EngineTrack::early), which a lane's changes move by; `rate`: its
    /// frames a second; `stereoIn`: its sound has two sides; buffers for
    /// `frames` a block. Not real-time safe.
    TrackRigs(std::vector<PlayedRig> rigs, std::span<const RigLane> lanes, std::int64_t early,
              double rate, bool stereoIn, std::size_t frames);

    /// Whether its frames have two sides: its sound's, or a rig's.
    [[nodiscard]] bool stereo() const noexcept { return stereo_; }

    /// The rigs it plays, in the order of the track's rigs.
    [[nodiscard]] std::span<const PlayedRig> rigs() const noexcept { return played_; }

    /// Whether it ran more than one rig: the track changes rig.
    [[nodiscard]] bool changes() const noexcept { return !single_; }

    /// Makes its buffers hold at least `frames`. It may allocate: for the
    /// offline render, whose blocks are as long as it is asked.
    void fit(std::size_t frames);

    /// Audio thread: runs its rigs over a track's frames in place: `left`,
    /// and `right` when the track is stereo (empty otherwise), where
    /// `pieces` say they are in the song.
    void process(std::span<float> left, std::span<float> right,
                 std::span<const SongPiece> pieces) noexcept;

    /// Whether a rig still has a tail to run.
    [[nodiscard]] bool awake() const noexcept;

    /// Audio thread: forgets what its rigs were running, as after a seek or
    /// a loop: playback goes on from the rig in force there, reset.
    void sleep() noexcept;

    /// Control thread, before it runs: its rigs are to be exported.
    void forExport() noexcept;

    /// Any thread: the samples that clipped at the inputs of its rigs, and
    /// at their captures, summed (Rig::inputClips()). Each rig counts on
    /// the share of the sound it was given, after its own gain: across a
    /// change, what clips is what reaches a block above full scale, never
    /// the sum of two rigs' inputs, which no block sees.
    [[nodiscard]] std::uint64_t inputClips() const noexcept;
    [[nodiscard]] std::uint64_t captureClips() const noexcept;

    /// How many of its rigs ran in the block before: the others slept.
    [[nodiscard]] std::size_t running() const noexcept { return running_; }

    /// Whether it plays the rigs `track` plays now, by identifier and in
    /// order, each holding the same kinds (Rig::fits()), so that update()
    /// takes their values. Never allocates.
    [[nodiscard]] bool fits(const core::Track& track) const noexcept;

    /// Control thread: hands each of its rigs the values of `track`'s rig of
    /// that identifier, when fits().
    void update(const core::Track& track) noexcept;

    /// The rigs `track` plays (core::usedRigs()) whose identifiers and order
    /// are those of `played`, without allocating.
    [[nodiscard]] static bool sameRigs(const core::Track& track,
                                       std::span<const PlayedRig> played) noexcept;

private:
    // A rig as it runs: its lane in frames, the delay that puts it in step
    // with the latest of the track's rigs and the frames of sound still in
    // that delay.
    struct Slot {
        RigShare share; // in the track's frames
        std::int64_t delay = 0;
        std::vector<float> lineLeft;
        std::vector<float> lineRight;
        std::size_t lineAt = 0;
        std::int64_t held = 0;
    };

    // Whether it takes any of the sound in `pieces`.
    [[nodiscard]] static bool fed(const Slot& slot, std::span<const SongPiece> pieces) noexcept;
    // Its output through its delay, in place.
    static void delay(Slot& slot, std::span<float> left, std::span<float> right) noexcept;

    std::vector<PlayedRig> played_;
    std::vector<Slot> slots_;
    std::vector<float> inLeft_;
    std::vector<float> inRight_;
    std::vector<float> sumLeft_;
    std::vector<float> sumRight_;
    std::size_t running_ = 0;
    bool single_ = true;
    bool stereoIn_ = false;
    bool stereo_ = false;
};

} // namespace ghostnote::audio::detail
