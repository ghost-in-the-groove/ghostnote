// SPDX-License-Identifier: AGPL-3.0-or-later
// The tracks that playback and the offline render play (ADR-0018, ADR-0019,
// ADR-0287): made once from a song and its sequence, each with its events in
// frames, its sound, its program in force and its level along its mix
// changes, and played block by block the same way by both.
#pragma once

#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/song.hpp>

#include "meter_taps.hpp"
#include "playback.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::audio::detail {

/// The program in force along a track whose program changes (ADR-0208).
class ProgramChanges {
public:
    ProgramChanges() = default;
    /// A track that starts on `first`, its instrument's program, and changes
    /// at `points` (Sequence::mixPoints(track, MixParameter::Program)), each
    /// at frame round(t x rate), as its events are.
    ProgramChanges(int first, std::span<const MixPoint> points, double rate);

    /// Whether the program never changes.
    [[nodiscard]] bool empty() const noexcept { return frames_.empty(); }

    /// The program in force just before `frame`: a change at `frame` is
    /// dispatched with the events there, after the releases and before the
    /// attacks (eventsByTrack()).
    [[nodiscard]] int before(std::int64_t frame) const noexcept;

private:
    std::vector<std::int64_t> frames_;
    std::vector<int> programs_;
    int first_ = 0;
};

/// Where frames of a block are in the song: `count` frames from `at` in the
/// block, the song's from `frame` on, or all `held` at `frame` (counting in,
/// paused, past the end).
struct SongPiece {
    std::size_t at = 0;
    std::size_t count = 0;
    std::int64_t frame = 0;
    bool held = false;
};

/// The pieces of a block of `count` frames from the song's `frame`, those at
/// or after `holdAt` held there: one or two, written to `pieces`. Returns how
/// many.
[[nodiscard]] std::size_t piecesOf(std::int64_t frame, std::size_t count, std::int64_t holdAt,
                                   std::span<SongPiece, 2> pieces) noexcept;

/// Runs `chain` over `left` and `right` (empty for mono): as the song's
/// frames `pieces` say when its effects change during the song (ADR-0342),
/// at once otherwise.
void runChain(EffectChain& chain, std::span<float> left, std::span<float> right,
              std::span<const SongPiece> pieces) noexcept;

/// One track as playback and the offline render play it.
struct EngineTrack {
    /// Its place in the song, which its mix and its stem have, also after
    /// tracks with nothing to play; the song's track count for the metronome.
    std::size_t index = 0;
    bool metronome = false;
    std::shared_ptr<TrackSound> sound;
    std::vector<FrameEvent> events{};
    std::size_t next = 0; ///< the next event to dispatch
    /// The first event not played: at or after the end of a range, which
    /// lets every note go there (play()).
    std::size_t stop = std::numeric_limits<std::size_t>::max();
    ProgramChanges programs{};
    MixCurve curve{};            ///< how its volume and pan change (ADR-0191)
    EffectChain chain{};         ///< its effects, before its fader (ADR-0340)
    std::vector<float> buffer{}; ///< its frames of the block
    std::vector<float> right{};  ///< a stereo sound's right channel (ADR-0207), empty for mono

    /// Points it at its first event at or after `frame`, its sound on the
    /// program in force there, as a seek does. Returns that program, or
    /// nothing when its program never changes.
    std::optional<int> seat(std::int64_t frame) noexcept;

    /// Its level at the song's `frame`, at `rate`, with its fader at `mix`
    /// and heard or not (`audible`), moved by its mix changes (ADR-0191),
    /// times `headroom`. The metronome's is fixed (kMetronomeLevel).
    [[nodiscard]] TrackLevel levelAt(std::int64_t frame, double rate, const core::TrackMix& mix,
                                     bool audible, float headroom) const noexcept;

    /// Makes its buffers hold at least `frames`. It may allocate: for the
    /// offline render, whose blocks are as long as it is asked.
    void fit(std::size_t frames);

    /// Silences the first `frames` of its buffers.
    void clear(std::size_t frames) noexcept;

    /// Plays the song's frames from `from` into its buffers from `at`, for
    /// `count` frames, dispatching its events there and calling
    /// `dispatched(event)` for each. When `releaseAt` falls in them, every
    /// note is let go there, as a pause there does.
    template <typename Dispatched>
    void play(std::int64_t from, std::size_t at, std::size_t count, Dispatched&& dispatched,
              std::int64_t releaseAt = -1) {
        const std::span<const FrameEvent> playable =
            std::span<const FrameEvent>(events).first(std::min(stop, events.size()));
        const std::int64_t end = from + static_cast<std::int64_t>(count);
        if (releaseAt < from || releaseAt >= end) {
            playTrack(*sound, playable, next, from, slice(buffer, at, count),
                      slice(right, at, count), dispatched);
            return;
        }
        const auto before = static_cast<std::size_t>(releaseAt - from);
        if (before > 0) {
            playTrack(*sound, playable, next, from, slice(buffer, at, before),
                      slice(right, at, before), dispatched);
        }
        sound->releaseAll();
        playTrack(*sound, playable, next, releaseAt, slice(buffer, at + before, count - before),
                  slice(right, at + before, count - before), dispatched);
    }

    /// Goes past its events before the song's frame `end` without playing
    /// them, calling `followed(event)` for each: a track kept quiet follows
    /// what it would play (ADR-0222).
    template <typename Followed>
    void skip(std::int64_t end, Followed&& followed) {
        const std::span<const FrameEvent> playable =
            std::span<const FrameEvent>(events).first(std::min(stop, events.size()));
        for (; next < playable.size() && playable[next].frame < end; ++next) {
            followed(playable[next]);
        }
    }

    /// Runs its sound for `count` frames from `at` with no event: what still
    /// rings.
    void run(std::size_t at, std::size_t count) noexcept;

    /// Runs its effects over the first `count` frames of its buffers, as
    /// they go to its fader (ADR-0340), where `pieces` say they are in the
    /// song (ADR-0342).
    void runEffects(std::size_t count, std::span<const SongPiece> pieces) noexcept {
        runChain(chain, slice(buffer, 0, count), slice(right, 0, count), pieces);
    }

    /// Whether its sound or its effects still sound.
    [[nodiscard]] bool ringing() const noexcept {
        return sound->activeVoices() > 0 || chain.awake();
    }

    /// Its frames of the block: `count` from `at`, and those of the right
    /// channel, none for a mono sound.
    [[nodiscard]] std::span<const float> frames(std::size_t at, std::size_t count) const noexcept {
        return std::span<const float>(buffer).subspan(at, count);
    }
    [[nodiscard]] std::span<const float> rightFrames(std::size_t at,
                                                     std::size_t count) const noexcept {
        return right.empty() ? std::span<const float>()
                             : std::span<const float>(right).subspan(at, count);
    }

private:
    static std::span<float> slice(std::vector<float>& frames, std::size_t at,
                                  std::size_t count) noexcept {
        return frames.empty() ? std::span<float>() : std::span<float>(frames).subspan(at, count);
    }
};

/// How the tracks of a song are made.
struct EngineOptions {
    double sampleRate = kDefaultSampleRate;
    /// The frames of a block their buffers hold; none, to fit each block as
    /// it comes (EngineTrack::fit()).
    std::size_t blockFrames = 0;
    /// Only this track (a stem, ADR-0253): the others get no events and no
    /// sound. The metronome's is Sequence::metronomeTrack().
    std::optional<std::size_t> only{};
};

/// The sound of the song's track `t` of `instrument`, which plays `programs`
/// (programsOf(), the instrument's first). The player keeps the sounds that
/// stay the same; the offline render makes each anew.
using SoundOf = std::function<std::shared_ptr<TrackSound>(
    std::size_t t, const core::Instrument& instrument, const std::vector<int>& programs)>;

/// The tracks of a song as a sequence plays them.
struct EngineTracks {
    /// The song's tracks with something to play, in order, then the
    /// metronome's when it clicks.
    std::vector<EngineTrack> tracks{};
    /// Room for every track to play at once (headroom()), whichever play.
    float headroom = 1.0f;
    /// The frame where the song ends.
    std::int64_t endFrame = 0;
};

/// Makes the tracks of `song` as `sequence` plays them, at the start of the
/// song: their events in frames, each on its program, its curve of volume and
/// pan, and buffers for `options.blockFrames`. A track with nothing to play
/// gets no sound: it is left out, silent in the mix. `soundOf` gives each
/// other its sound; the metronome clicks on the built-in drums. Not
/// real-time safe.
[[nodiscard]] EngineTracks makeTracks(const core::Song& song, const Sequence& sequence,
                                      const EngineOptions& options, const SoundOf& soundOf);

/// The soft limiter at the end of the master (ADR-0252) over a block of the
/// mix, in place, sample by sample (limit()).
void master(std::span<float> left, std::span<float> right) noexcept;

/// What stands at the end of the master when its chain ends in a limiter
/// (ADR-0348): a block of the mix held to full scale, in place, a sample
/// above it (a click on a limited mix) cut there.
void clip(std::span<float> left, std::span<float> right) noexcept;

/// The reverb and delay buses that the tracks send to and the master's chain
/// (ADR-0340), as playback and the offline render run them. A bus the song
/// does not use (no effect on it and no track sending to it) holds no
/// frames, and a song with none of them costs nothing.
class Buses {
public:
    Buses() = default;
    /// The buses and master chain of `song` at `rate`, their effects changing
    /// as `sequence` plays them (ADR-0342), each bus used with frames for
    /// blocks of `frames` (none: fit() makes them). Not real-time safe.
    Buses(const core::Song& song, const Sequence& sequence, double rate, std::size_t frames);

    /// Whether `bus` (the reverb's or the delay's) holds frames.
    [[nodiscard]] bool used(core::Bus bus) const noexcept;

    /// Makes the buses used hold `frames`. It may allocate: for the offline
    /// render, whose blocks are as long as it is asked.
    void fit(std::size_t frames);

    /// The frames of a bus for a block.
    struct Frames {
        std::span<float> left;
        std::span<float> right;
    };

    /// The first `n` frames of `bus`, which must be used, to add what the
    /// tracks send to it: silenced at the first call of a block.
    [[nodiscard]] Frames feed(core::Bus bus, std::size_t n) noexcept;

    /// Ends the mix of a block of `left` and `right`, where `pieces` say it is
    /// in the song: runs each bus's chain over what was sent to it and adds
    /// what comes back, at unity; then, with `masterChain`, runs the master's
    /// chain over the whole. Each bus's return and the mix after the master's
    /// chain go to `meters`, when meters read them (ADR-0386).
    void finish(std::span<float> left, std::span<float> right, std::span<const SongPiece> pieces,
                bool masterChain = true, MeterTaps::Block* meters = nullptr) noexcept;

    /// Audio thread: the frames by which the master's chain delays the mix,
    /// as its values stand (EffectChain::latency()).
    [[nodiscard]] std::int64_t latency() const noexcept { return master_.latency(); }

    /// Audio thread, after finish(): whether the master's chain ends in a
    /// limiter (EffectChain::limits()), so that clip() stands at the end of
    /// the master instead of the soft limiter (ADR-0348).
    [[nodiscard]] bool limited() const noexcept { return master_.limits(); }

    /// Whether the clicks of the metronome and the count-in go through
    /// clicks() and addClicks(), delayed as the master's chain delays the mix:
    /// when it holds an effect (ADR-0348).
    [[nodiscard]] bool delaysClicks() const noexcept { return !clickLine_[0].empty(); }

    /// The first `n` frames to mix the clicks of a block into, silenced;
    /// only when delaysClicks().
    [[nodiscard]] Frames clicks(std::size_t n) noexcept;

    /// Adds the clicks of the block, delayed by latency() (as much as their
    /// line holds), to the mix in `left` and `right`, so that they stay on
    /// the beat the master's chain delays.
    void addClicks(std::span<float> left, std::span<float> right) noexcept;

    /// Whether a chain of theirs still sounds.
    [[nodiscard]] bool ringing() const noexcept;

    /// Forgets what their chains were running, as after a seek.
    void sleep() noexcept;

    /// Control thread, before they run: their chains are to be exported
    /// (EffectChain::forExport()).
    void forExport() noexcept;

    /// Whether update() takes the effects and sends of `song`: its chains hold
    /// the same kinds in the same order, and no track sends to a bus that
    /// holds no frames.
    [[nodiscard]] bool fits(const core::Song& song) const noexcept;

    /// Control thread: hands the values of `song`'s bus and master chains to
    /// the audio thread (EffectChain::update()), when fits().
    void update(const core::Song& song) noexcept;

private:
    struct Bus {
        EffectChain chain{};
        std::vector<float> left{};
        std::vector<float> right{};
        bool used = false;
        bool fed = false; // sent to in the block under way
    };

    std::array<Bus, 2> buses_{}; // the reverb's, the delay's
    EffectChain master_{};
    // The clicks of a block, and the line that delays them (a power of two
    // long), when the master has a chain; empty otherwise.
    std::array<std::vector<float>, 2> clicks_{};
    std::array<std::vector<float>, 2> clickLine_{};
    std::size_t clickAt_ = 0;
};

} // namespace ghostnote::audio::detail
