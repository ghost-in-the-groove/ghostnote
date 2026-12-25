// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects as the audio thread runs it (ADR-0340).
#pragma once

#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::audio {

namespace detail {
class Cabinet;
class CaptureBlock;
class EffectProcessor;

/// A stretch of the song, in frames, in which a note of a track sounds
/// (ADR-0427): from the frame its first note starts to the frame the last of
/// those that overlap is let go.
struct NoteSpan {
    std::int64_t on = 0;
    std::int64_t off = 0;

    friend bool operator==(const NoteSpan&, const NoteSpan&) = default;
};
using NoteSpans = std::vector<NoteSpan>;

/// The spans the notes lane `lane` (Sequence::scoreLane()) makes at `rate`,
/// ordered and apart; a note still sounding at the end of the lane ends at
/// the largest frame.
[[nodiscard]] std::shared_ptr<const NoteSpans> noteSpansOf(std::span<const MixPoint> lane,
                                                           double rate);

/// Whether `spans` are those `lane` makes at `rate` (noteSpansOf()), without
/// making them.
[[nodiscard]] bool sameNoteSpans(const NoteSpans& spans, std::span<const MixPoint> lane,
                                 double rate) noexcept;
} // namespace detail

/// Where a chain's latency stood over the frames of a block (ADR-0412): from
/// frame `from` of the block on, `frames` frames.
struct LatencyStep {
    std::size_t from = 0;
    std::int64_t frames = 0;
};

/// Where a chain copies the frames around one of its effects for a meter
/// (ADR-0424): before effect `effect` (its place in the chain) runs over them,
/// or after. The chain writes each frame of the blocks it runs, in order,
/// from `frames` on, into `left` and `right` (the left frames there too for a
/// mono sound), as long as they have room; frames it runs no effect over (it
/// sleeps, nothing in it changes the sound) are copied as they came. Taps go
/// in a list through `next`, owned by whoever hooks them (EffectChain::tap()).
struct EffectTap {
    std::size_t effect = 0;
    bool after = false;
    std::span<float> left;
    std::span<float> right;
    std::size_t frames = 0;
    EffectTap* next = nullptr;
};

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
///
/// Its effects' parameters may change during the song (ADR-0342): the chain
/// then runs on the song's frames, taking those values on a grid of
/// kGlideFrames frames counted from the start of the song, each block of the
/// grid gliding to the value at its end; asleep, after a jump in the song's
/// frames or held at one, it stands at them at once. That too depends on the
/// frames alone.
///
/// An effect that times something in note values (a reverb's pre-delay,
/// ADR-0345; a delay's time, ADR-0346) follows the song's tempo the same way:
/// on the same grid, the tempo at the end of each grid block; 120 quarter
/// notes a minute when the chain was given no tempo.
class EffectChain {
public:
    /// A chain with no effect: process() leaves the frames as they are.
    EffectChain() noexcept;
    /// The effects of `effects`, in order, at `sampleRate`, their parameters
    /// changing during the song along `lanes` (Sequence::effectLanes()); a
    /// lane of a parameter none of `effects` changes, or to a value it does
    /// not allow, is left out. What they time in note values follows `tempi`
    /// (Sequence::tempi()), kept only when one of them does; a delay holds
    /// room for a whole note at its slowest tempo. `effects` must
    /// be a chain core::checkEffects() accepts. Not real-time safe.
    EffectChain(std::span<const core::Effect> effects, double sampleRate,
                std::span<const EffectLane> lanes = {}, std::span<const TempoPoint> tempi = {});
    ~EffectChain();
    EffectChain(EffectChain&&) noexcept;
    EffectChain& operator=(EffectChain&&) noexcept;
    EffectChain(const EffectChain&) = delete;
    EffectChain& operator=(const EffectChain&) = delete;

    /// Whether it has no effect at all.
    [[nodiscard]] bool empty() const noexcept { return effects_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return effects_.size(); }

    /// Whether its effects' parameters change during the song, or one
    /// follows the tempo, so that it runs on the song's frames (process()
    /// with a frame).
    [[nodiscard]] bool moves() const noexcept {
        return !lanes_.empty() || !tempi_.empty() || keyed_;
    }

    /// Control thread, before it runs: its effect `effect` (a gate) opens
    /// with the notes in `spans` (ADR-0427). The sound it is given at the
    /// song's frame F is that of the song's frame F + `lead`, a sound made
    /// early (EngineTrack::early). With no spans it leaves the sound as it
    /// is. Nothing for an effect that is not keyed by notes.
    void keyTo(std::size_t effect, std::shared_ptr<const detail::NoteSpans> spans,
               std::int64_t lead);

    /// Control thread, before it runs: parameter `parameter` of its effect
    /// `effect` follows `lane`, a lane from 0 to 1 over the song
    /// (Sequence::scoreLane()): its value is `low` at 0 and `high` at 1, in a
    /// straight line between (ADR-0427). The frames it is given are those of
    /// the song `lead` frames on. It takes its values on the grid of
    /// kGlideFrames frames, as a change during the song does. No lane
    /// before the first point stands at 0.
    void follow(std::size_t effect, std::size_t parameter, std::span<const MixPoint> lane,
                std::int64_t lead, double low, double high);

    /// Control thread, before it runs: parameter `parameter` of its effect
    /// `effect`, or its bypass (kBypassLane), moves along `points` (ordered by
    /// time, in the parameter's units; the bypass is 1 while off), a block
    /// of a rig's motion (Sequence::rigMotion(), ADR-0410 section 2). The
    /// frames it is given are those of the song `lead` frames on. It takes its
    /// values on the grid of kGlideFrames frames, as a change during the song
    /// does; a bypass that flips crossfades over 64 frames counted from the
    /// flip. Before the first point it stands where it was set.
    void lane(std::size_t effect, std::size_t parameter, std::span<const MixPoint> points,
              std::int64_t lead);

    /// Whether it holds `effects`' kinds in the same order, with the same
    /// changes during the song, so that update() takes their values.
    [[nodiscard]] bool fits(std::span<const core::Effect> effects) const noexcept;

    /// Control thread: hands every value and bypass flag of `effects` to the
    /// audio thread, which takes them at its next block. Returns false, handing
    /// nothing over, when the chain does not fit `effects` (fits()): the
    /// caller makes a new chain then. Never waits for the audio thread.
    bool update(std::span<const core::Effect> effects) noexcept;

    /// The kind of its effect `effect`, which it holds.
    [[nodiscard]] core::EffectKind kind(std::size_t effect) const noexcept;

    /// The thread that prepares the song, before this chain runs: its effect
    /// `effect` becomes effect `from` of `donor`, an older chain the audio
    /// thread may be running, so that the sound it holds rings on once this
    /// chain is handed over (ADR-0410, section 4). Taken only when both
    /// chains run at the same rate and both effects are of the same kind,
    /// made of the same (a delay's room for the tempo), and move alike (the
    /// same parameters along lanes, the bypass along one or not); none keyed
    /// by notes. The audio thread, running this chain first, takes from the
    /// effects kept whether the chain they ran in was asleep. Returns false,
    /// changing nothing, when it cannot take it. Allocates nothing, and
    /// touches only its own members and the effect's count of owners: the
    /// effect's values are handed over by set() as usual.
    bool keep(std::size_t effect, const EffectChain& donor, std::size_t from);

    /// As above for each of its effects, `effects` being those it was made
    /// of: each takes the effect of `donor` with its identifier (ADR-0415),
    /// none for one not yet numbered, and is handed its values in `effects`
    /// (set()). Returns how many it took.
    std::size_t keep(const EffectChain& donor, std::span<const core::Effect> effects);

    /// Audio thread: adds the nanoseconds each of its effects takes to run
    /// from now on to `spent` (one an effect, in order), until it is given
    /// an empty span (Rig::measure()). Its time is taken only then.
    void timeInto(std::span<std::uint64_t> spent) noexcept {
        spent_ = spent.empty() ? nullptr : spent.data();
    }

    /// Control thread, before it runs: each sample an effect that changes the
    /// sound gives above full scale is added to its count in `counts` (one an
    /// effect, in order, which outlives the chain): a rig's clips by block
    /// (ADR-0448). A chain given none counts nothing.
    void countOver(std::span<const std::shared_ptr<std::atomic<std::uint64_t>>> counts) noexcept {
        over_ = counts.empty() ? nullptr : counts.data();
    }

    /// Audio thread: raises `deepest` (one an effect, in order) to the most
    /// each effect takes off each of its bands as it runs from now on, in dB,
    /// until it is given an empty span: what a rig's meter reads (ADR-0448).
    void reductionsInto(std::span<BandReductions> deepest) noexcept {
        deepest_ = deepest.empty() ? nullptr : deepest.data();
    }

    /// Its effect `effect` when it is a cabinet (core::EffectKind::Cabinet),
    /// for the thread that offers it its response (detail::Cabinet::offer());
    /// null for any other kind.
    [[nodiscard]] detail::Cabinet* cabinet(std::size_t effect) noexcept;

    /// Its effect `effect` when it is a capture (core::EffectKind::Capture),
    /// for the thread that makes its rig to hand it its capture
    /// (detail::CaptureBlock::hold()); null for any other kind.
    [[nodiscard]] detail::CaptureBlock* capture(std::size_t effect) noexcept;
    /// As capture(), to read from any thread.
    [[nodiscard]] const detail::CaptureBlock* captureOf(std::size_t effect) const noexcept;

    /// Control thread: hands the values and bypass flag of `value`, of the
    /// kind of its effect `effect` (kind()), to that effect, as update()
    /// does for all of them.
    void set(std::size_t effect, const core::Effect& value) noexcept;

    /// Control thread: hands `value` of parameter `parameter` (its place in
    /// core::effectParameters()) of its effect `effect` to the audio thread,
    /// which takes it at its next block as it takes update()'s values, the
    /// other values and the bypass flag as they were: a knob being dragged,
    /// heard (ADR-0413). Nothing for an effect or a parameter it lacks. An
    /// atomic store: never allocates or waits.
    void setValue(std::size_t effect, std::size_t parameter, double value) noexcept;

    /// Control thread: parameter `parameter` of its effect `effect` is held
    /// at `value` by a hand from its next block on, over update()'s values and
    /// over the lanes it moves along, until it is let go with none: then it
    /// glides to where they have it (a rig's knob being dragged, ADR-0441).
    /// Never in the song, so an offline render never hears it. An atomic
    /// store: never allocates or waits. Nothing for an effect or a parameter
    /// it lacks.
    void hold(std::size_t effect, std::size_t parameter, std::optional<double> value) noexcept;

    /// Control thread: part `part` of its effect `effect` heard alone from
    /// its next block on (an equaliser's band, ADR-0424), the rest of the
    /// chain as it is; none with EffectChain::kNoSolo. Never in the song, so
    /// an offline render never hears it. An atomic store: never allocates or
    /// waits. Nothing for an effect it lacks.
    void solo(std::size_t effect, std::size_t part) noexcept;
    static constexpr std::size_t kNoSolo = SIZE_MAX;

    /// Audio thread: the blocks it runs from now on are copied into `tap`
    /// too (EffectTap), until untap(); a tap of an effect it lacks gets the
    /// frames after its last. The taps are the caller's and must outlive
    /// untap().
    void tap(EffectTap* tap) noexcept {
        tap->next = taps_;
        taps_ = tap;
    }
    /// Audio thread: copies into no tap any more.
    void untap() noexcept { taps_ = nullptr; }

    /// Any thread, the audio thread running it or not: whether a chain made
    /// of `effects` along `lanes` and `tempi`, as the constructor makes it,
    /// would be this one at other values, so that this one may be kept in
    /// its place, its tail ringing on (ADR-0410): it fits() them, with the
    /// same lanes and, when an effect follows the tempo, the same tempi.
    [[nodiscard]] bool carries(std::span<const core::Effect> effects,
                               std::span<const EffectLane> lanes,
                               std::span<const TempoPoint> tempi) const noexcept;

    /// Audio thread: runs the chain over `left` and, for stereo frames,
    /// `right` (empty for mono frames, of the same size otherwise), in place.
    void process(std::span<float> left, std::span<float> right) noexcept;

    /// Audio thread: as above, the frames being the song's from `frame` on,
    /// or, `held`, all at `frame` (paused, counting in, past the end): the
    /// values its effects' changes give there (ADR-0342).
    void process(std::span<float> left, std::span<float> right, std::int64_t frame,
                 bool held) noexcept;

    /// Audio thread: forgets what it was running, as after a seek: the next
    /// sound it gets wakes it from a reset state. Called too where it is not
    /// run for want of any sound: it knows of silence only by what it is given.
    void sleep() noexcept;

    /// Audio thread, or any thread while it does not run: the frames by
    /// which its output lags its input, summed over the effects that run as
    /// their values stand (a compressor's lookahead or oversampling,
    /// ADR-0343; a saturation's oversampling, to the nearest frame,
    /// ADR-0344; a limiter's lookahead, ADR-0348). The render makes up for
    /// the master's (ADR-0348).
    [[nodiscard]] std::int64_t latency() const noexcept;

    /// Any thread: the frames a chain of `effects` at `sampleRate` would be
    /// late by once its values have settled, as latency() gives them,
    /// `exporting` (forExport()) or not; their changes during the song left
    /// out. A track makes this much up at its source (ADR-0410, section 8).
    /// Makes a processor of each kind that may delay the sound: not
    /// real-time safe.
    [[nodiscard]] static std::int64_t latencyOf(std::span<const core::Effect> effects,
                                                double sampleRate, bool exporting = false);

    /// Control thread, before it runs: it is to note where its latency
    /// changes within each block (latencySteps()), so that what goes past it
    /// can be delayed as it delays the sound frame by frame, the same however
    /// the frames are split (ADR-0412).
    void followLatency();

    /// Audio thread, before the pieces of a block run: they start at
    /// `start`, the block's first left frame, from which latencySteps()
    /// counts; the steps before are forgotten.
    void startBlock(const float* start) noexcept;

    /// Audio thread, after a block ran: its latency from where each of its
    /// pieces took its values on (on the grid of its changes), the first
    /// from frame 0; empty when it does not follow its latency or nothing
    /// ran.
    [[nodiscard]] std::span<const LatencyStep> latencySteps() const noexcept;

    /// Audio thread, after a block ran: whether the last effect that runs is
    /// a limiter, so that what comes out stays under its ceiling (ADR-0348).
    [[nodiscard]] bool limits() const noexcept;

    /// Any thread: the most effect `effect` took off the sound in the last
    /// block it ran, in dB, for the meters (ADR-0343): 0 for an effect that
    /// takes nothing off, or for none. Never waits for the audio thread.
    [[nodiscard]] float gainReduction(std::size_t effect) const noexcept;

    /// Any thread: how many bands effect `effect` compresses each on its own
    /// (multiband dynamics, ADR-0389): 1 for another kind, 0 for none.
    [[nodiscard]] std::size_t bands(std::size_t effect) const noexcept;

    /// Any thread: the most effect `effect` took off its band `band` in the
    /// last block it ran, in dB; for a kind without bands, gainReduction()
    /// as band 0.
    [[nodiscard]] float bandReduction(std::size_t effect, std::size_t band) const noexcept;

    /// Control thread, before it runs: its effects are to be exported, each
    /// taking the time to sound its best (a saturation at 4x, ADR-0344).
    void forExport() noexcept;

    /// Whether it has a tail still to run, so that its output may not be
    /// silent though its input is.
    [[nodiscard]] bool awake() const noexcept;

private:
    // Whether a chain of `effects` keeps `lane`: one of a parameter an
    // effect changes, to values it allows.
    static bool keeps(std::span<const core::Effect> effects, const EffectLane& lane) noexcept;
    // Runs the chain over the frames as its values stand, copying them into
    // its taps.
    void run(std::span<float> left, std::span<float> right) noexcept;
    // The same without the taps.
    void runEffects(std::span<float> left, std::span<float> right) noexcept;
    // Copies frames `at` to `at + count` of `left` and `right` into the taps
    // of effect `effect` before (`after` false) or after it ran.
    void copyToTaps(std::size_t effect, bool after, std::span<const float> left,
                    std::span<const float> right, std::size_t at, std::size_t count) noexcept;
    // Once effect `effect` ran over `left` and `right`: counts what it gave
    // above full scale, and raises the most it took off, where they are kept.
    void noteRun(std::size_t effect, std::span<const float> left,
                 std::span<const float> right) noexcept;
    // Notes its latency from `left`'s first frame on, when it follows it.
    void noteLatency(const float* left) noexcept;
    // Gives each effect that changes during the song its values at the
    // song's `frame`, gliding to them or, with `snap`, at once.
    void takeLanes(std::int64_t frame, bool snap) noexcept;
    // Gives each effect that follows the tempo the tempo at the song's
    // `frame`, gliding to it or, with `snap`, at once.
    void takeTempo(std::int64_t frame, bool snap) noexcept;
    // Audio thread, as it first runs after keep(): asleep if every effect it
    // holds rested in the chain it last ran in, else awake, its silence
    // counted anew.
    void takeAdopted() noexcept;
    // Audio thread: asleep or not, its effects told so (rest()).
    void settle(bool asleep) noexcept;

    // Shared with an older chain when kept across a change of structure
    // (keep()); only the threads that make and free chains copy or drop them.
    std::vector<std::shared_ptr<detail::EffectProcessor>> effects_;
    // How its effects change during the song, by effect then parameter, and
    // the changes they come from (fits()); empty when none changes.
    std::vector<EffectLane> lanes_;
    // The lanes are those a rig's blocks follow (follow()), which the rig
    // compares itself.
    bool followed_ = false;
    // An effect is keyed by notes: it is told where it is in the song
    // (keyTo()).
    bool keyed_ = false;
    // The song's frame of the first frame being run, when the chain was
    // given one (framed_); held at one frame, the frames run since it was
    // (heldFrames_) go on from it for what is keyed by notes, which the
    // song's end does not hold still.
    std::int64_t pieceFrame_ = 0;
    std::int64_t heldAt_ = 0;
    std::int64_t heldFrames_ = 0;
    bool framed_ = false;
    std::vector<std::vector<core::EffectChange>> changes_;
    // The song's tempo, when an effect follows it; empty otherwise.
    std::vector<TempoPoint> tempi_;
    double rate_ = 0.0;
    std::int64_t next_ = -1; // the song's frame after the last it ran, or -1
    std::int64_t quiet_ = 0; // silent frames at the end of the input so far
    bool asleep_ = true;
    // It holds effects of an older chain (keep()), whose sleep it takes when
    // it first runs (takeAdopted()).
    bool adopted_ = false;
    // Where each effect's time is added while its rig is measured; null
    // otherwise (timeInto()).
    std::uint64_t* spent_ = nullptr;
    // Where the samples each effect gives above full scale are counted, in a
    // rig; null otherwise (countOver()).
    const std::shared_ptr<std::atomic<std::uint64_t>>* over_ = nullptr;
    // Where the most each effect takes off is kept while a meter reads it;
    // null otherwise (reductionsInto()).
    BandReductions* deepest_ = nullptr;
    // Asleep for having nothing to compute, the last frame that went through
    // not silent: what a lane moves is glided to, not jumped to, and an effect
    // turned on enters a sound (EffectProcessor::enter()).
    bool passing_ = false;
    // Where its latency changed in the block running (followLatency()).
    std::vector<LatencyStep> steps_;
    const float* blockStart_ = nullptr;
    // Where it copies the frames for the meters (tap()); none mostly.
    EffectTap* taps_ = nullptr;
};

} // namespace ghostnote::audio
