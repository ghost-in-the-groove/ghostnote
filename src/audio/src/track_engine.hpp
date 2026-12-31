// SPDX-License-Identifier: AGPL-3.0-or-later
// The tracks that playback and the offline render play (ADR-0018, ADR-0019,
// ADR-0287): made once from a song and its sequence, each with its events in
// frames, its sound, its program in force and its level along its mix
// changes, and played block by block the same way by both.
#pragma once

#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/song.hpp>

#include "meter_taps.hpp"
#include "playback.hpp"
#include "track_rigs.hpp"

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

/// A strike before it is due (Sequence::dueAt()), held past that, or one that
/// starts before its note's time (TrackSound::leadOf()): a start of playback in
/// between strikes it there (EngineTrack::seat()).
struct AheadStrike {
    std::int64_t due = 0;    ///< the frame it is due at, or its note's when later
    std::int64_t latest = 0; ///< the last of those of the strikes up to this one
    std::size_t event = 0;   ///< its place in the track's events
    bool grace = false;      ///< of a flam: a start after it strikes only the drum it leads to
};

/// One track as playback and the offline render play it.
struct EngineTrack {
    /// Its place in the song, which its mix and its stem have, also after
    /// tracks with nothing to play; the song's track count for the metronome.
    std::size_t index = 0;
    bool metronome = false;
    std::shared_ptr<TrackSound> sound;
    std::vector<FrameEvent> events{};
    std::vector<AheadStrike> ahead{}; ///< in the order of its events
    std::size_t next = 0;             ///< the next event to dispatch
    /// Those of `ahead` still to strike where it was seated, up to `aheadEnd`;
    /// then the first at or after `next`.
    std::size_t aheadNext = 0;
    std::size_t aheadEnd = 0;
    std::int64_t seated = 0; ///< the frame it was seated at
    /// The song's frame where a loop or a range ends: a strike before it that is
    /// due there or later is not made.
    std::int64_t end = std::numeric_limits<std::int64_t>::max();
    /// The first event not played: at or after the end of a range, which
    /// lets every note go there (play()).
    std::size_t stop = std::numeric_limits<std::size_t>::max();
    /// The frames its events and its sound play ahead of the song: what its
    /// rig and chain are late by, as loaded, made up at its source
    /// (ADR-0410, section 8). 0 for most tracks.
    std::int64_t early = 0;
    ProgramChanges programs{};
    MixCurve curve{}; ///< how its volume and pan change (ADR-0191)
    /// The rigs its sound plays through (ADR-0410), null for none, then its
    /// effects before its fader (ADR-0340): each rig and the chain shared
    /// with the next load that keeps them, so that their tails ring on.
    std::shared_ptr<TrackRigs> rigs{};
    std::shared_ptr<EffectChain> chain{};
    /// How far apart its two sides are: 1 as they come, 0 both their sum
    /// (core::TrackMix::mono).
    float width = 1.0f;
    std::vector<float> buffer{}; ///< its frames of the block
    /// The right channel of a stereo track (ADR-0207): a stereo sound's, or
    /// a rig's that makes two sides; empty for mono.
    std::vector<float> right{};

    /// Points it at its first event at or after `frame`, its sound on the
    /// program in force there, as a seek does, and at the notes struck before
    /// it that are due there or later, which are struck at once.
    /// Returns that program, or nothing when its program never changes. A
    /// track that plays `early` strikes the events of its first `early` frames
    /// at once (play()).
    std::optional<int> seat(std::int64_t frame) noexcept;

    /// Its level at the song's `frame`, at `rate`, with its fader at `mix`
    /// and heard or not (`audible`), moved by its mix changes (ADR-0191),
    /// times `headroom`. The metronome's is fixed (kMetronomeLevel).
    [[nodiscard]] TrackLevel levelAt(std::int64_t frame, double rate, const core::TrackMix& mix,
                                     bool audible, float headroom) const noexcept;

    /// The gain of its send to bus `bus` (0 the reverb, 1 the delay) at the
    /// song's `frame`, standing at gain `standing` until its first change
    /// (ADR-0456).
    [[nodiscard]] float sendGainAt(std::size_t bus, std::int64_t frame, double rate,
                                   float standing) const noexcept {
        return curve.sendGainAt(bus, static_cast<double>(frame) / rate, standing);
    }

    /// Makes its buffers hold at least `frames`. It may allocate: for the
    /// offline render, whose blocks are as long as it is asked.
    void fit(std::size_t frames);

    /// Silences the first `frames` of its buffers.
    void clear(std::size_t frames) noexcept;

    /// Plays the song's frames from `from` into its buffers from `at`, for
    /// `count` frames, dispatching its events there and calling
    /// `dispatched(event)` for each, all `early` frames ahead: an event
    /// before them is dispatched at once. When `releaseAt` falls in them,
    /// every note is let go there, as a pause there does.
    template <typename Dispatched>
    void play(std::int64_t songFrom, std::size_t at, std::size_t count, Dispatched&& dispatched,
              std::int64_t songReleaseAt = -1) {
        const std::span<const FrameEvent> playable =
            std::span<const FrameEvent>(events).first(std::min(stop, events.size()));
        const std::int64_t from = songFrom + early;
        const std::int64_t releaseAt = songReleaseAt < 0 ? -1 : songReleaseAt + early;
        sound->position(from);
        const auto strike = [&](const FrameEvent& event) {
            tell(*sound, event, from);
            dispatched(event);
        };
        strikeAhead(strike);
        const auto dispatch = [&](const FrameEvent& event) {
            if (!nextIsPastEnd()) {
                strike(event);
            }
        };
        if (releaseAt < from || releaseAt >= from + static_cast<std::int64_t>(count)) {
            playTrack(*sound, playable, next, from, slice(buffer, at, count), soundRight(at, count),
                      dispatch);
            return;
        }
        const auto before = static_cast<std::size_t>(releaseAt - from);
        if (before > 0) {
            playTrack(*sound, playable, next, from, slice(buffer, at, before),
                      soundRight(at, before), dispatch);
        }
        sound->releaseAll();
        playTrack(*sound, playable, next, releaseAt, slice(buffer, at + before, count - before),
                  soundRight(at + before, count - before), dispatch);
    }

    /// Goes past its events before the song's frame `songEnd` (`early`
    /// frames ahead) without playing them, calling `followed(event)` for
    /// each: a track kept quiet follows what it would play (ADR-0222).
    template <typename Followed>
    void skip(std::int64_t songEnd, Followed&& followed) {
        const std::span<const FrameEvent> playable =
            std::span<const FrameEvent>(events).first(std::min(stop, events.size()));
        const std::int64_t before = songEnd + early;
        strikeAhead(followed);
        for (; next < playable.size() && playable[next].frame < before; ++next) {
            if (!nextIsPastEnd()) {
                followed(playable[next]);
            }
        }
    }

    /// Calls `with(event)` for the events, before where it was seated, of each
    /// note to strike there: its attack and what bends it from the start.
    template <typename With>
    void strikeAhead(With&& with) {
        for (; aheadNext < aheadEnd; ++aheadNext) {
            if (ahead[aheadNext].due < seated || ahead[aheadNext].grace) {
                continue;
            }
            const std::size_t attack = ahead[aheadNext].event;
            const NoteStrike note = events[attack].note;
            for (std::size_t at = attack; at < next; ++at) {
                if (isOf(events[at], note)) {
                    with(events[at]);
                }
            }
        }
    }

    /// Whether event `next` is a strike due at or after `end`.
    [[nodiscard]] bool nextIsPastEnd() noexcept {
        while (aheadNext < ahead.size() && ahead[aheadNext].event < next) {
            ++aheadNext;
        }
        // Nor ends a note for one past the end: it is held to the end.
        if (events[next].kind == EventKind::NoteOff && aheadOf(events[next]) > 0 &&
            events[next].frame + aheadOf(events[next]) >= end) {
            return true;
        }
        return aheadNext < ahead.size() && ahead[aheadNext].event == next &&
               ahead[aheadNext].due >= end;
    }

    /// Runs its sound for `count` frames from `at` with no event: what still
    /// rings.
    void run(std::size_t at, std::size_t count) noexcept;

    /// Runs its rigs (ADR-0410), then its effects, over the first `count`
    /// frames of its buffers, as they go to its fader (ADR-0340), where
    /// `pieces` say they are in the song (ADR-0342).
    void runEffects(std::size_t count, std::span<const SongPiece> pieces) noexcept {
        if (rigs) {
            rigs->process(slice(buffer, 0, count), slice(right, 0, count), pieces);
        }
        runChain(*chain, slice(buffer, 0, count), slice(right, 0, count), pieces);
    }

    /// Brings the two sides of the first `count` frames of its buffers together
    /// (`mono`) or leaves them apart, before its fader: over these frames when
    /// that changes, so that nothing clicks. Half their sum on each side is as
    /// loud as a mono sound (framesLevel()).
    void join(std::size_t count, bool mono) noexcept {
        const float to = mono ? 0.0f : 1.0f;
        const float from = std::exchange(width, to);
        if (right.empty() || (from == 1.0f && to == 1.0f)) {
            return;
        }
        for (std::size_t i = 0; i < count; ++i) {
            const float now =
                from + ((to - from) * static_cast<float>(i + 1) / static_cast<float>(count));
            const float middle = (buffer[i] + right[i]) / 2.0f;
            const float side = (buffer[i] - right[i]) / 2.0f * now;
            buffer[i] = middle + side;
            right[i] = middle - side;
        }
    }

    /// Whether its sound, its rig or its effects still sound.
    [[nodiscard]] bool ringing() const noexcept {
        return sound->activeVoices() > 0 || chain->awake() || (rigs && rigs->awake());
    }

    /// Forgets what its rig and its effects were running, as after a seek.
    void sleepEffects() noexcept {
        if (rigs) {
            rigs->sleep();
        }
        chain->sleep();
    }

    /// Whether its frames have two sides: its sound's, or a rig's.
    [[nodiscard]] bool stereo() const noexcept {
        return sound->stereo() || (rigs && rigs->stereo());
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

    // Where its sound renders its right channel: none for a mono sound, whose
    // frames a rig may widen later.
    std::span<float> soundRight(std::size_t at, std::size_t count) noexcept {
        return sound->stereo() ? slice(right, at, count) : std::span<float>();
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
    /// For an export (EffectChain::forExport()): the latencies made up are
    /// its effects' when they take the time to sound their best.
    bool exporting = false;
    /// Where the rigs' capture blocks get their captures (ADR-0410, section
    /// 9); none, and they pass the sound through.
    const CaptureSource* captures = nullptr;
    /// The size each automatic capture plays (chooseCaptureSizes()); none,
    /// and they play Light.
    const CaptureChoices* captureChoices = nullptr;
    /// The probe's gain into the rigs of the song's track `t`, of
    /// `instrument` playing `programs` (InputLevel::gain, ADR-0410 section
    /// 12), asked once for each track that plays a rig, off the audio
    /// thread; none, and 1.
    std::function<double(std::size_t t, const core::Instrument& instrument,
                         const std::vector<int>& programs)>
        inputGain{};
};

/// The sound of the song's track `t` of `instrument`, which plays `programs`
/// (programsOf(), the instrument's first). The player keeps the sounds that
/// stay the same; the offline render makes each anew.
using SoundOf = std::function<std::shared_ptr<TrackSound>(
    std::size_t t, const core::Instrument& instrument, const std::vector<int>& programs)>;

/// A track's rigs and chain kept from the song played before (ADR-0410):
/// the rigs kept, by identifier, those missing made anew; the chain, null
/// for one made anew.
struct KeptEffects {
    std::vector<PlayedRig> rigs{};
    std::shared_ptr<EffectChain> chain{};
    /// The rigs it played that a change of their structure makes anew: the
    /// new one of each identifier keeps the blocks the change left in place
    /// (Rig::keep()).
    std::vector<PlayedRig> donors{};
    /// The chain it played, when `chain` is made anew: the new one keeps
    /// the effects the change left in place (EffectChain::keep()).
    std::shared_ptr<const EffectChain> chainDonor{};
};

/// The rig and chain the player keeps for the song's track `t`, whose sound
/// is `sound` (KeptEffects); none when nothing is kept.
using KeepEffects = std::function<KeptEffects(std::size_t t, const TrackSound& sound)>;

/// The rig a track plays through (ADR-0410): its first; null for none. A track with one plays its
/// sound without the bank's drive (SoundBank::make()).
[[nodiscard]] const core::Rig* playedRig(const core::Track& track) noexcept;

/// The frames `track`'s rigs and chain at `sampleRate` are late by once
/// their values have settled, `exporting` or not (EffectChain::latencyOf()):
/// what it plays early (EngineTrack::early). Of the rigs it plays, the
/// latest counts, the others put in step with it (ADR-0432). Not real-time
/// safe.
[[nodiscard]] std::int64_t latencyOf(const core::Track& track, double sampleRate,
                                     bool exporting = false,
                                     const CaptureSource* captures = nullptr);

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
/// pan, its rig and its chain, and buffers for `options.blockFrames`. A track
/// with nothing to play gets no sound: it is left out, silent in the mix.
/// `soundOf` gives each other its sound, and `keep` the rig and chain kept
/// for it, made anew where it gives none; the metronome clicks on the
/// built-in drums. Not real-time safe.
[[nodiscard]] EngineTracks makeTracks(const core::Song& song, const Sequence& sequence,
                                      const EngineOptions& options, const SoundOf& soundOf,
                                      const KeepEffects& keep = {});

/// The soft limiter at the end of the master (ADR-0252) over a block of the
/// mix, in place, sample by sample (limit()).
void master(std::span<float> left, std::span<float> right) noexcept;

/// What stands at the end of the master when its chain ends in a limiter
/// (ADR-0348): a block of the mix held to full scale, in place, a sample
/// above it (a click on a limited mix) cut there.
void clip(std::span<float> left, std::span<float> right) noexcept;

/// The end of the mix, as playback and the offline render make it (ADR-0287,
/// ADR-0340): the reverb and delay buses the tracks send to, what comes back
/// from them, the master's chain, the clicks of the metronome and the
/// count-in (and whatever else goes past the master) delayed as that chain
/// delays the mix (ADR-0348), and the guard at
/// the very end (ADR-0252). A block opens (open()), the song's tracks add
/// themselves to the mix and to the buses they send to, and the block ends
/// (end()). A bus the song does not use (no effect on it and no track
/// sending to it) holds no frames, and a song with none of them costs
/// nothing.
class Buses {
public:
    Buses() = default;
    /// The buses and master chain of `song` at `rate`, their effects changing
    /// as `sequence` plays them (ADR-0342), each bus used with frames for
    /// blocks of `frames` (none: fit() makes them). Not real-time safe.
    ///
    /// Given `donor`, the buses a player played the song before with, which
    /// the audio thread may be running: each chain keeps the effects of the
    /// donor's chain at its place that a change left in place
    /// (EffectChain::keep()), and the master's chain the clicks on their way
    /// past it, so that their tails and the clicks go on once these are
    /// handed over (ADR-0340). Touches the donor only as EffectChain::keep()
    /// does; it shares the line of clicks, which only the audio thread runs,
    /// one of the two at a time.
    Buses(const core::Song& song, const Sequence& sequence, double rate, std::size_t frames,
          const Buses* donor = nullptr);

    /// Makes the buses used hold `frames`. It may allocate: for the offline
    /// render, whose blocks are as long as it is asked.
    void fit(std::size_t frames);

    /// Some frames of a block, left and right.
    struct Frames {
        std::span<float> left;
        std::span<float> right;
    };

    /// Where the tracks of a block send: the reverb bus's frames, then the
    /// delay bus's.
    using Sends = std::array<Frames, 2>;

    /// Opens a block of `n` frames, before the tracks are mixed: the first
    /// `n` frames of each bus that `sending` says a track sends to in it (the
    /// reverb's, the delay's), silenced, for the tracks to add what they
    /// send; none for a bus the song does not use or no track sends to. The
    /// frames are the block's own, so tracks may add to them side by side.
    [[nodiscard]] Sends open(std::size_t n, std::array<bool, 2> sending) noexcept;

    /// Ends the mix of the block that open() opened, in `left` and `right`
    /// (the song's tracks added), where `pieces` say it is in the song. In
    /// order: what each bus gives back, at unity; with `withMaster`, the
    /// master's chain; what goes past that chain, which `mixPast(Frames)`
    /// adds to the frames it is given, delayed as the chain delays the mix
    /// (the metronome's clicks, and any other sound the master must not
    /// colour, such as a recording); and, with `withMaster`, the soft limiter
    /// (master()), or after a limiter a guard at full scale (clip()), over
    /// all of it. Each bus's return and the mix after the master's chain,
    /// before what goes past it, go to `meters` when meters read them
    /// (ADR-0386).
    template <typename MixPast>
    void end(std::span<float> left, std::span<float> right, std::span<const SongPiece> pieces,
             bool withMaster, MixPast&& mixPast, MeterTaps::Block* meters = nullptr,
             float masterGainFrom = 1.0f, float masterGainTo = 1.0f) noexcept {
        finish(left, right, pieces, withMaster, meters, masterGainFrom, masterGainTo);
        const bool delayed = withMaster && delaysClicks();
        mixPast(delayed ? clickFrames(left.size()) : Frames{left, right});
        if (delayed) {
            addDelayedClicks(left, right);
        }
        if (!withMaster) {
            return;
        }
        if (master_.limits()) {
            clip(left, right);
        } else {
            master(left, right);
        }
    }

    /// Audio thread: the frames by which the master's chain delays the mix,
    /// as its values stand (EffectChain::latency()).
    [[nodiscard]] std::int64_t latency() const noexcept { return master_.latency(); }

    /// Whether a chain of theirs still sounds.
    [[nodiscard]] bool ringing() const noexcept;

    /// Forgets what their chains were running, as after a seek. What goes
    /// past the master's chain comes out as late as it does: a recording joins
    /// the frames before a jump to those after it itself (ADR-0384).
    void sleep() noexcept;

    /// Forgets what was on its way past the master's chain, once nothing
    /// sounds.
    void sleepClicks() noexcept;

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

    /// The chain of `bus`: its effects as the song held them when they were
    /// made, none for a bus the song did not use.
    [[nodiscard]] EffectChain& chain(core::Bus bus) noexcept {
        return bus == core::Bus::Master ? master_ : buses_[static_cast<std::size_t>(bus)].chain;
    }

private:
    struct Bus {
        EffectChain chain{};
        std::vector<float> left{};
        std::vector<float> right{};
        bool used = false;
        bool fed = false; // sent to in the block under way
    };

    // Runs each bus's chain over what was sent to it and adds what comes
    // back, at unity; then, with `masterChain`, the master's chain over the
    // whole; each bus's return and the master's mix to `meters`.
    void finish(std::span<float> left, std::span<float> right, std::span<const SongPiece> pieces,
                bool masterChain, MeterTaps::Block* meters, float masterGainFrom = 1.0f,
                float masterGainTo = 1.0f) noexcept;

    // Whether the clicks go through clickFrames() and addDelayedClicks(),
    // delayed as the master's chain delays the mix: when it holds an effect.
    [[nodiscard]] bool delaysClicks() const noexcept { return clickLine_ != nullptr; }

    // The first `n` frames to mix the clicks of a block into, silenced.
    [[nodiscard]] Frames clickFrames(std::size_t n) noexcept;

    // Adds the clicks of the block, delayed by latency() (as much as their
    // line holds), to the mix in `left` and `right`, so that they stay on
    // the beat the master's chain delays.
    void addDelayedClicks(std::span<float> left, std::span<float> right) noexcept;

    std::array<Bus, 2> buses_{}; // the reverb's, the delay's
    EffectChain master_{};
    // The line that delays the clicks (a power of two long, each side) and
    // where the next frame goes in it.
    struct ClickLine {
        std::array<std::vector<float>, 2> sides{};
        std::size_t at = 0;
    };
    // The clicks of a block, and their line, when the master has a chain;
    // empty and null otherwise. The line is shared with the buses made
    // later in their place (the donor's), so that the clicks on their way
    // go on across a load; only the buses the audio thread runs write it.
    std::array<std::vector<float>, 2> clicks_{};
    std::shared_ptr<ClickLine> clickLine_{};
};

/// Adds `track`'s frames where `pieces` say they are in the song (each
/// piece's `at` and `count` in the block) to the frames `to` of the block, at
/// the level `levelAt(frame)` gives: moving along its mix changes, or held at
/// a held piece's frame (mixAlong()). Playback and the offline render mix a
/// track along its changes so, and a frame's sum is the same however the
/// block is cut.
template <typename LevelAt>
void mixTrackAlong(const LevelAt& levelAt, const EngineTrack& track,
                   std::span<const SongPiece> pieces, Buses::Frames to) noexcept {
    for (const SongPiece& piece : pieces) {
        mixAlong(levelAt, track.frames(piece.at, piece.count),
                 track.rightFrames(piece.at, piece.count), piece.frame,
                 piece.held ? piece.frame : std::numeric_limits<std::int64_t>::max(),
                 to.left.subspan(piece.at, piece.count), to.right.subspan(piece.at, piece.count));
    }
}

} // namespace ghostnote::audio::detail
