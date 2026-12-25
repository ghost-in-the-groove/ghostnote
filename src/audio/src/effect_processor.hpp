// SPDX-License-Identifier: AGPL-3.0-or-later
// One mixing effect as the audio thread runs it (ADR-0340): its values handed
// over through atomics, its bypass crossfaded, and what each kind computes.
#pragma once

#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

/// Frames over which a value that moves glides to where it goes, a step each
/// frame: about 5 ms, the grid on which mix changes move (ADR-0191) and on
/// which an effect's changes during the song take their values (ADR-0342).
inline constexpr int kGlideFrames = 256;

/// The seconds a whole note lasts where a chain was given no tempo: 120
/// quarter notes a minute.
inline constexpr double kNoTempo = 2.0;

/// The longest a whole note lasts along `tempi` (at its slowest tempo), or
/// kNoTempo when there is no tempo.
[[nodiscard]] double longestWhole(std::span<const TempoPoint> tempi) noexcept;

/// One effect of a chain. The control thread writes its values with set();
/// the audio thread takes them in prepare() and runs it with run().
class EffectProcessor {
public:
    /// Frames over which a bypass that flips while playing crossfades.
    static constexpr std::size_t kCrossfadeFrames = 64;

    /// An effect `effect` describes; its values and bypass taken at once.
    explicit EffectProcessor(const core::Effect& effect);
    virtual ~EffectProcessor() = default;
    EffectProcessor(const EffectProcessor&) = delete;
    EffectProcessor& operator=(const EffectProcessor&) = delete;
    EffectProcessor(EffectProcessor&&) = delete;
    EffectProcessor& operator=(EffectProcessor&&) = delete;

    [[nodiscard]] core::EffectKind kind() const noexcept { return kind_; }

    /// The identifier of the effect it was made of in its chain (ADR-0415).
    [[nodiscard]] core::EffectId id() const noexcept { return id_; }

    /// Any thread, once made: whether it moves as `other` does: of the same
    /// kind, the same parameters taking their values from move(), its bypass
    /// from moveBypass() or not, so that a chain made for `other` may run it
    /// in its place (EffectChain::keep()).
    [[nodiscard]] bool movesAs(const EffectProcessor& other) const noexcept {
        return kind_ == other.kind_ && bypassMoves_ == other.bypassMoves_ &&
               std::ranges::equal(moving_, other.moving_);
    }

    /// Any thread, once made: whether it was made of what `other`, of its
    /// kind, was made of beyond its values (a delay's room for the tempo),
    /// so that a chain made for `other` may run it in its place
    /// (EffectChain::keep()).
    [[nodiscard]] virtual bool madeAs(const EffectProcessor& other) const noexcept {
        static_cast<void>(other);
        return true;
    }

    /// Audio thread: whether the chain it last ran in is asleep, so that the
    /// sound it holds is stale, to be reset when it wakes; true until it
    /// first runs (EffectChain::keep()).
    [[nodiscard]] bool resting() const noexcept { return resting_; }
    /// Audio thread: its chain falls asleep, or wakes.
    void rest(bool resting) noexcept { resting_ = resting; }

    /// Control thread: hands `effect`'s values and bypass flag over, to be
    /// taken by the next prepare(). `effect` is of this kind.
    void set(const core::Effect& effect) noexcept;

    /// Control thread: hands `value` of its parameter `parameter` over, the
    /// others and the bypass flag as they were, to be taken by the next
    /// prepare(), as set() does (ADR-0413). Nothing for a parameter its kind
    /// lacks. Never allocates or waits.
    void setValue(std::size_t parameter, double value) noexcept;

    /// Control thread: its parameter `parameter` is held at `value` by a hand
    /// from its next block on (a rig's knob being dragged, ADR-0441), or let
    /// go with none. Held, it wins over what set() hands over and over what
    /// moves it during the song (move()); let go, it glides to whichever of
    /// the two it has: at its next block, or for one that moves at the next
    /// step of the grid. One atomic each, which says both whether it is held
    /// and where, so the audio thread never reads half of a hold; two
    /// parameters held together may be taken one block apart. Nothing for a
    /// parameter its kind lacks. Never allocates or waits.
    void hold(std::size_t parameter, std::optional<double> value) noexcept;

    /// No part of it heard alone (solo()).
    static constexpr std::size_t kNoSolo = SIZE_MAX;

    /// Control thread: part `part` of it heard alone from its next block on
    /// (an equaliser's band while its node is held, ADR-0424), or none with
    /// kNoSolo; for a kind without parts, nothing. Never in the song, so an
    /// offline render never hears it. Never allocates or waits.
    void solo(std::size_t part) noexcept;

    /// Audio thread, at the start of a block: takes the values set since the
    /// last block, if any.
    void prepare() noexcept;

    /// Audio thread: whether running it changes the sound: not bypassed (or
    /// crossfading to or from bypassed) and not at settings that leave the
    /// sound as it is.
    [[nodiscard]] bool active() const noexcept;

    /// Audio thread: the frames it may still sound for once its input is
    /// silent, as its values stand; none while bypassed.
    [[nodiscard]] std::int64_t tail() const noexcept;

    /// Audio thread: the frames by which it delays the sound (a lookahead,
    /// an oversampling filter), as its values stand; none when it does not
    /// run.
    [[nodiscard]] std::int64_t latency() const noexcept { return active() ? latencyFrames() : 0; }

    /// Any thread: the most it took off the sound in the last block it ran,
    /// in dB (ADR-0343); 0 for a kind that takes nothing off.
    [[nodiscard]] virtual float gainReduction() const noexcept { return 0.0f; }

    /// Any thread: how many bands it compresses each on its own, for the
    /// meters (ADR-0389): 1 for a kind without bands.
    [[nodiscard]] virtual std::size_t bands() const noexcept { return 1; }

    /// Any thread: the most it took off band `band` in the last block it
    /// ran, in dB; for a kind without bands, gainReduction() as band 0.
    [[nodiscard]] virtual float bandReduction(std::size_t band) const noexcept {
        return band == 0 ? gainReduction() : 0.0f;
    }

    /// Control thread, before it runs: it is to be exported, taking the time
    /// to sound its best (a saturation raises its rate four times, ADR-0344).
    virtual void forExport() noexcept {}

    /// Whether its kind times something in note values from the tempo where
    /// the song is (a reverb's pre-delay, ADR-0345), so that its chain hands
    /// it the tempo (tempo()).
    [[nodiscard]] virtual bool followsTempo() const noexcept { return false; }

    /// Audio thread: the song is at `secondsPerWhole` seconds a whole note
    /// from now on; what it times in note values glides there or, with
    /// `snap`, stands there at once.
    virtual void tempo(double secondsPerWhole, bool snap) noexcept {
        static_cast<void>(secondsPerWhole);
        static_cast<void>(snap);
    }

    /// Audio thread: runs it over `left` and `right` (empty for mono) in place.
    void run(std::span<float> left, std::span<float> right) noexcept;

    /// Audio thread: its chain ran frames past it, as it is not active(): the
    /// sound it holds is from before them.
    void pass() noexcept { passed_ = true; }

    /// Audio thread: forgets the sound it holds (a filter's memory, a
    /// reverb's tail), as after silence. Its values stay where they stand
    /// and glide on, and a bypass that flipped crossfades. With `passing`,
    /// the sound it now runs over came through as it is up to here, its chain
    /// asleep with nothing to compute (enter()).
    void reset(bool passing) noexcept;

    /// Control thread, before it runs: it opens with the notes in `spans`
    /// (EffectChain::keyTo()), the sound it is given being that of the song
    /// `lead` frames on. A kind that is not keyed by notes ignores it.
    virtual void keyTo(std::shared_ptr<const NoteSpans> spans, std::int64_t lead) {
        static_cast<void>(spans);
        static_cast<void>(lead);
    }

    /// Whether it is keyed by notes, so that its chain tells it where it is
    /// in the song (position()).
    [[nodiscard]] virtual bool keyed() const noexcept { return false; }

    /// Audio thread, before run(): the frames it runs next are the song's
    /// from `frame` on (past the song's end, the frames of its tail).
    virtual void position(std::int64_t frame) noexcept { static_cast<void>(frame); }

    /// Control thread, before the chain runs: parameter `parameter` changes
    /// during the song (ADR-0342). Its value then comes from move(); what
    /// set() hands over for it is its value before its first change (base()).
    void moves(std::size_t parameter);

    /// Audio thread: the value of `parameter` before its first change during
    /// the song, as last taken.
    [[nodiscard]] double base(std::size_t parameter) const noexcept;

    /// Control thread, before the chain runs: its bypass flag changes during
    /// the song (ADR-0410, section 2), so that it comes from moveBypass() and
    /// what set() hands over for it is its value before the first change
    /// (bypassBase()).
    void movesBypass() noexcept { bypassMoves_ = true; }

    /// Audio thread: the bypass flag before its first change during the song.
    [[nodiscard]] bool bypassBase() const noexcept {
        return bypassed_.load(std::memory_order_relaxed);
    }

    /// Audio thread: its bypass is to be `off` (one that movesBypass()): the
    /// flip crossfades over kCrossfadeFrames frames counted from it, however
    /// the frames are split into blocks, or with `snap` is made at once.
    void moveBypass(bool off, bool snap) noexcept;

    /// Audio thread: parameter `parameter` (one that moves()) is to be
    /// `value`; taken by the next retake(). Nothing while a hand holds it
    /// (hold()): read here too, so that one let go moves again at once.
    void move(std::size_t parameter, double value) noexcept {
        if (gripped_ && !std::isnan(held_[parameter].load(std::memory_order_acquire))) {
            return;
        }
        taken_[parameter] = value;
    }

    /// Audio thread: takes the values move() gave, gliding to them over
    /// kGlideFrames frames, or at once with `snap`.
    void retake(bool snap) noexcept { take(taken_, snap); }

protected:
    /// Audio thread: the values of its parameters, in order, to glide to
    /// over kGlideFrames frames; with `snap`, to stand at at once.
    virtual void take(std::span<const double> values, bool snap) noexcept = 0;
    /// Audio thread: whether, as its values stand and glide, it changes the
    /// sound.
    [[nodiscard]] virtual bool changes() const noexcept = 0;
    /// Audio thread: its tail in frames, as its values stand.
    [[nodiscard]] virtual std::int64_t tailFrames() const noexcept = 0;
    /// Audio thread: runs it over the frames, in place.
    virtual void process(std::span<float> left, std::span<float> right) noexcept = 0;
    /// Audio thread: forgets the sound it holds, not its values.
    virtual void clear() noexcept = 0;
    /// Audio thread, before process(): it is heard again after frames that
    /// passed it by (pass()). A kind that would still give the sound from
    /// before them (a delay line, a tail) forgets it here.
    virtual void resume() noexcept {}
    /// Audio thread, after clear(): the sound passed it by up to the frame it
    /// runs next. A kind that crosses from the frames as they came to its own,
    /// late ones starts from the former; without this it stands where its
    /// values put it, as out of silence.
    virtual void enter() noexcept {}
    /// Audio thread: the frames by which it delays the sound, as its values
    /// stand; none for most kinds.
    [[nodiscard]] virtual std::int64_t latencyFrames() const noexcept { return 0; }
    /// Audio thread: part `part` is to be heard alone, or none (kNoSolo),
    /// gliding there; a kind without parts ignores it.
    virtual void takeSolo(std::size_t part) noexcept { static_cast<void>(part); }

    /// For a kind's constructor: takes the values it was made with.
    void takeFirst() noexcept { take(taken_, true); }

    /// Whether any of its parameters moves during the song (moves()).
    [[nodiscard]] bool anyMoves() const noexcept { return !moving_.empty(); }

private:
    // Runs it over `left` and `right` while its bypass flips, crossfading
    // from what it was to what it is over the first kCrossfadeFrames frames.
    void crossfade(std::span<float> left, std::span<float> right) noexcept;

    core::EffectKind kind_;
    core::EffectId id_; // in the padding after the kind
    // Written by the control thread, read by the audio thread when `version_`
    // has moved since it last looked.
    std::unique_ptr<std::atomic<double>[]> values_;
    std::atomic<bool> bypassed_;
    std::atomic<std::uint32_t> version_{0};
    std::atomic<std::size_t> solo_{kNoSolo};
    // Where a hand holds each parameter (hold()): not a number for none.
    std::unique_ptr<std::atomic<double>[]> held_;
    // Audio thread only.
    std::vector<double> taken_;
    // The values set() handed over, for the parameters that move during the
    // song, which take theirs from move(); both empty when none moves.
    std::vector<double> base_;
    std::vector<std::uint8_t> moving_;
    std::uint32_t seen_ = 0;
    std::size_t soloTaken_ = kNoSolo;
    bool gripped_ = false;     // a hand held a parameter, as last taken
    bool ran_ = false;         // prepare() was called before
    bool off_;                 // bypassed, as last taken
    bool bypassMoves_ = false; // its bypass comes from moveBypass()
    bool resting_ = true;      // its chain is asleep (rest())
    bool passed_ = false;      // frames passed it by since it last ran (pass())
    bool fading_ = false;      // its bypass flipped: the next runs crossfade ...
    std::size_t faded_ = 0;    // ... the frames of the fade run so far
    std::array<float, kCrossfadeFrames> dryLeft_{};
    std::array<float, kCrossfadeFrames> dryRight_{};
};

static_assert(std::atomic<double>::is_always_lock_free);
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

/// A processor of `effect`'s kind at `sampleRate`, with its values, for a
/// song whose tempo goes along `tempi` (Sequence::tempi()).
[[nodiscard]] std::unique_ptr<EffectProcessor>
makeProcessor(const core::Effect& effect, double sampleRate, std::span<const TempoPoint> tempi);

/// An equaliser (ADR-0341) of `effect`'s values at `sampleRate`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeEqualizer(const core::Effect& effect,
                                                             double sampleRate);

/// A compressor (ADR-0343) of `effect`'s values at `sampleRate`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeCompressor(const core::Effect& effect,
                                                              double sampleRate);

/// A saturation (ADR-0344) of `effect`'s values at `sampleRate`, raising the
/// rate four times while `exporting`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeSaturation(const core::Effect& effect,
                                                              double sampleRate, bool exporting);

/// A drive pedal (ADR-0411): an overdrive, a distortion or a fuzz, by
/// `effect`'s kind, run as a saturation core; 4x while `exporting`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeDrivePedal(const core::Effect& effect,
                                                              double sampleRate, bool exporting);

/// A guitar amp (ADR-0416) of `effect`'s values at `sampleRate`, raising the
/// rate four times (eight while `exporting`).
[[nodiscard]] std::unique_ptr<EffectProcessor> makeAmp(const core::Effect& effect,
                                                       double sampleRate, bool exporting);

/// A chorus, flanger, phaser or tremolo (ADR-0426), by `effect`'s kind.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeModulation(const core::Effect& effect,
                                                              double sampleRate);

/// A rotary speaker (ADR-0428) of `effect`'s values at `sampleRate`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeRotary(const core::Effect& effect,
                                                          double sampleRate);

/// A wah (ADR-0431) of `effect`'s values at `sampleRate`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeWah(const core::Effect& effect,
                                                       double sampleRate);

/// A volume pedal (ADR-0430) of `effect`'s values at `sampleRate`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeVolume(const core::Effect& effect,
                                                          double sampleRate);

/// A block a rig makes at its source (core::madeAtSource()), of `effect`'s
/// values: an octaver or a whammy pedal, whose layers the track's sound plays
/// (LayeredSound, ADR-0410, section 7). In the rig it passes the sound
/// through as it comes.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeSourceBlock(const core::Effect& effect);

/// A reverb (ADR-0345) of `effect`'s values at `sampleRate`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeReverb(const core::Effect& effect,
                                                          double sampleRate);

/// A delay (ADR-0346) of `effect`'s values at `sampleRate`, with room for a
/// whole note of `longestWhole` seconds (longestWhole()).
[[nodiscard]] std::unique_ptr<EffectProcessor> makeDelay(const core::Effect& effect,
                                                         double sampleRate, double longestWhole);

/// A transient shaper (ADR-0349) of `effect`'s values at `sampleRate`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeTransientShaper(const core::Effect& effect,
                                                                   double sampleRate);
/// A limiter (ADR-0348) of `effect`'s values at `sampleRate`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeLimiter(const core::Effect& effect,
                                                           double sampleRate);
/// A gate (ADR-0427) of `effect`'s values at `sampleRate`: keyed by notes
/// (EffectProcessor::keyTo()) or by a threshold on the level.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeGate(const core::Effect& effect,
                                                        double sampleRate);
/// Multiband dynamics (ADR-0389) of `effect`'s values at `sampleRate`.
[[nodiscard]] std::unique_ptr<EffectProcessor> makeMultiband(const core::Effect& effect,
                                                             double sampleRate);

/// The index of the last frame of `left` or `right` that is not silent (not
/// exactly 0), or none.
[[nodiscard]] std::optional<std::size_t> lastSound(std::span<const float> left,
                                                   std::span<const float> right) noexcept;

/// The index of the first frame of `left` or `right` that is not silent, or
/// none.
[[nodiscard]] std::optional<std::size_t> firstSound(std::span<const float> left,
                                                    std::span<const float> right) noexcept;

/// The index of the first frame from `from` on that is silent on both sides
/// (`right` empty: on `left`), or `left.size()`; looked for four frames at a
/// time.
[[nodiscard]] std::size_t nextSilent(std::span<const float> left, std::span<const float> right,
                                     std::size_t from) noexcept;

/// How many of `side`'s samples are above full scale, either way; looked for
/// four at a time, since there are mostly none.
[[nodiscard]] std::uint64_t overFullScale(std::span<const float> side) noexcept;

} // namespace ghostnote::audio::detail
