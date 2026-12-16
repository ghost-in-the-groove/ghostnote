// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's rig as the audio thread runs it (ADR-0410, section 4): its blocks
// in a row, in place in the track's frames, mono until a block that makes two
// sides.
#pragma once

#include <ghostnote/audio/capture.hpp>
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/rig_knob.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::audio {

/// What a block of a kind does to the width of the frames it gets
/// (ADR-0410, section 4): fixed by kind, never by a value, so that a knob
/// never changes the rig's structure.
enum class KindWidth : std::uint8_t {
    Either,   ///< runs at the width it gets
    TwoSides, ///< makes two sides of one: from it on, the rig is stereo
    Mono,     ///< runs in mono: two sides reaching it are summed first
};

/// The width of `kind`'s blocks: a delay and a reverb make two sides; the
/// drives run in mono (and gates, the amp, captures and cabinets will).
[[nodiscard]] KindWidth kindWidth(core::EffectKind kind) noexcept;

class Rig;

/// What one block of a rig took to run while the rig was measured
/// (Rig::measure(), ADR-0410 section 12).
struct MeasuredBlock {
    core::RigBlockId id = 0;
    core::EffectKind kind = core::EffectKind::Utility;
    double seconds = 0.0; ///< the time it took to run
    double share = 0.0;   ///< that time over the frames' own: 0.01 is 1 % of a core
};

/// What a rig's blocks took while it was measured, since it was last read.
struct MeasuredRig {
    std::uint64_t frames = 0;            ///< the frames it ran over
    std::vector<MeasuredBlock> blocks{}; ///< each block's, in the rig's order
    std::uint64_t dropped = 0;           ///< readings lost: not read for too long
};

/// What one block of a rig clipped since it was made or reset
/// (Player::resetRigClips(), ADR-0448).
struct BlockClips {
    core::RigBlockId block = 0;
    /// The samples it gave above full scale. None for a block that leaves the
    /// sound as it is (bypassed, at neutral settings, with no file), which
    /// passes on what another made, nor for a split.
    std::uint64_t over = 0;
    /// For a capture, the samples that reached it above full scale after its
    /// own input: past what it was captured with.
    std::uint64_t captured = 0;

    friend bool operator==(const BlockClips&, const BlockClips&) = default;
};

/// What a rig a track plays clipped (ADR-0410, section 12): samples above
/// full scale.
struct RigClips {
    std::size_t track = 0; ///< the song's track
    core::RigId rig = 0;
    std::uint64_t input = 0;          ///< at its input, after the probe's gain and the trim
    std::vector<BlockClips> blocks{}; ///< each block's, in the rig's order

    /// The sum of its blocks' BlockClips::captured.
    [[nodiscard]] std::uint64_t captured() const noexcept;
    /// The sum of its blocks' BlockClips::over.
    [[nodiscard]] std::uint64_t over() const noexcept;

    friend bool operator==(const RigClips&, const RigClips&) = default;
};

/// What a rig reads from the score (ADR-0427): the notes lane of its track,
/// and how early its sound is made (EngineTrack::early), which a gate or a
/// parameter that follows the notes reads them by.
struct RigLanes {
    /// The track's notes lane (Sequence::scoreLane()); none: a gate keyed by
    /// notes leaves the sound as it is, and a parameter that follows it
    /// stays at the value it was set to.
    std::optional<std::span<const MixPoint>> notes{};
    /// The track's wah lane (ADR-0429); none: a parameter that follows it
    /// stays at the value it was set to.
    std::optional<std::span<const MixPoint>> wah{};
    /// The track's whammy bar lane (ADR-0410, section 7); none: a parameter
    /// that follows it stays at the value it was set to.
    std::optional<std::span<const MixPoint>> whammyBar{};
    /// How the rig's blocks move as the song is played (Sequence::rigMotion(),
    /// ADR-0410 section 2): macros, snapshots and the changes of its blocks'
    /// parameters, worked out into lanes; none for a rig that stands still.
    std::span<const RigMotionLane> motion{};
    /// The frames by which the track's sound is made ahead of the song.
    std::int64_t early = 0;
    /// The size each block's capture plays when its quality is automatic,
    /// one per block (chooseCaptureSizes(), ADR-0410 section 12); a block
    /// past the end, or with none given, plays Light.
    std::span<const CaptureSize> sizes{};

    /// The lane of `source`.
    [[nodiscard]] const std::optional<std::span<const MixPoint>>&
    of(core::LaneSource source) const noexcept {
        switch (source) {
        case core::LaneSource::Wah:
            return wah;
        case core::LaneSource::WhammyBar:
            return whammyBar;
        case core::LaneSource::Notes:
            break;
        }
        return notes;
    }
};

/// What happens to the width at a block of a rig (ADR-0410, section 4), as
/// the board shows it.
struct BlockWidth {
    bool twoSidesIn = false;  ///< two sides reach it, its inputs gathered
    bool summed = false;      ///< two sides summed before it: it runs in mono
    bool widened = false;     ///< mono made two sides before it
    bool twoSidesOut = false; ///< what it gives has two sides
};

/// The width at each block of `rig`, which must pass core::checkRig(), over
/// a sound in stereo or not (`stereoIn`), its kinds' widths by `widthOf`
/// (kindWidth() by default). Where several outputs meet, the input has two
/// sides if one of them has; a mix gives two sides. Not real-time safe.
[[nodiscard]] std::vector<BlockWidth>
rigWidths(const core::Rig& rig, bool stereoIn,
          KindWidth (*widthOf)(core::EffectKind) noexcept = kindWidth);

class Rig {
public:
    /// The width of a kind's blocks (kindWidth(), or another for tests).
    using WidthOf = KindWidth (*)(core::EffectKind) noexcept;

    /// A rig with no block: process() leaves the frames as they are.
    Rig() noexcept;
    /// The blocks of `rig`, which must pass core::checkRig(), at
    /// `sampleRate`, over a sound in stereo or not (`stereoIn`), what they
    /// time in note values following `tempi` (Sequence::tempi()), to be
    /// exported or not (forExport()), reading the score as `lanes` give it.
    /// Its capture blocks play what `captures` prepares of their files
    /// (ADR-0410, section 9), there and then; without a source they pass the
    /// sound through (problems()). Not real-time safe.
    Rig(const core::Rig& rig, double sampleRate, bool stereoIn,
        std::span<const TempoPoint> tempi = {}, WidthOf widthOf = kindWidth, bool exporting = false,
        const CaptureSource* captures = nullptr, const RigLanes& lanes = {});
    ~Rig();
    Rig(Rig&&) noexcept;
    Rig& operator=(Rig&&) noexcept;
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    /// Whether its output has two sides: its sound's, or a block's that
    /// makes them. Its track is then a stereo track (ADR-0207).
    [[nodiscard]] bool stereo() const noexcept { return stereoOut_; }

    /// Whether its sound comes in with two sides.
    [[nodiscard]] bool stereoIn() const noexcept { return stereoIn_; }

    /// Whether a block follows the tempo, so that it runs on the song's
    /// frames (process() with a frame).
    [[nodiscard]] bool moves() const noexcept { return moves_; }

    /// Whether it holds `rig`'s blocks' kinds in the same order, with the
    /// same cables, its cabinets the responses `rig`'s files and blends make
    /// and its captures `rig`'s files at their sizes, so that update() takes
    /// their values.
    [[nodiscard]] bool fits(const core::Rig& rig) const noexcept;

    /// Control thread: hands every block's values and bypass flag of `rig`,
    /// and its trim, to the audio thread, which takes them at its next block.
    /// Returns false, handing nothing over, when it does not fit `rig`.
    bool update(const core::Rig& rig) noexcept;

    /// Whether a block's parameter `parameter` is one of its values, which
    /// hold() may move while it plays: not one it is made of (a cabinet's
    /// blend, a capture's quality, what decides which parameters a wah
    /// reads from the score) nor one of a block made at its source, which
    /// the track's sound plays.
    [[nodiscard]] static bool holdable(core::EffectKind kind, std::size_t parameter) noexcept;

    /// Control thread: parameter `parameter` of the block whose identifier
    /// is `block` is held at `value` by a hand from the audio thread's next
    /// block on, over what update() hands it and over the lane a macro, a
    /// snapshot, a change of its own or the score moves it along, until it is
    /// let go with none (EffectProcessor::hold()). The hold belongs to the
    /// block: it goes with it into a rig that keeps it (keep()). Returns
    /// false, holding nothing, for a block it lacks, a parameter that is not
    /// holdable() or a value its kind does not allow. Never allocates or
    /// waits.
    bool hold(core::RigBlockId block, std::size_t parameter, std::optional<double> value) noexcept;

    /// Control thread: its trim is held at `trimDb` in place of its own
    /// (setInputLevel()), gliding there over the next block, or let go with
    /// none. Never allocates or waits.
    void holdTrim(std::optional<double> trimDb) noexcept;

    /// Any thread: whether a rig made of `rig` over the same width of sound
    /// and `tempi` would be this one at other values, so that this one may
    /// be kept in its place (EffectChain::carries()): its cabinets then take
    /// their responses from offerResponses(). A capture's file or size that
    /// changed is a change of structure: it does not carry it.
    [[nodiscard]] bool carries(const core::Rig& rig, bool stereoIn,
                               std::span<const TempoPoint> tempi, const RigLanes& lanes = {}) const;

    /// The thread that prepares the song (a worker), one at a time: hands
    /// each cabinet of `rig` (which it carries()) the response its files and
    /// blend make, where they changed: prepared there and kept once for every
    /// track (detail::cabinetResponse()), crossfaded in by the audio thread
    /// (ADR-0410, section 10). A cabinet with no file, or one whose files
    /// make no response, passes the sound through. Not real-time safe.
    void offerResponses(const core::Rig& rig);

    /// The thread that prepares the song, one at a time, before this rig
    /// runs: where a change of structure made it in place of `donor` (a rig
    /// of the same identifier made of the same track's blocks, which the
    /// audio thread may be running), the blocks of `rig` (the one it was
    /// made of) that the change left in place keep the sound they hold
    /// (ADR-0410, section 4): each block of `donor` with the same identifier
    /// and kind runs here in place of the one made, wherever it moved to,
    /// and takes `rig`'s values as update() hands them. A block keyed by
    /// the notes, a capture of another file or size, a cabinet of other
    /// responses, or a delay made for a slower tempo is made anew. Returns
    /// how many blocks it kept. Never touches what the audio thread runs
    /// but through atomics, and allocates nothing the audio thread frees.
    std::size_t keep(const Rig& donor, const core::Rig& rig);

    /// Audio thread: runs the rig over a track's frames in place: `left`,
    /// and `right` when the sound or the rig is stereo (empty otherwise, of
    /// the same size as `left` then).
    void process(std::span<float> left, std::span<float> right) noexcept;

    /// Audio thread: as above, the frames being the song's from `frame` on,
    /// or, `held`, all at `frame` (EffectChain::process()).
    void process(std::span<float> left, std::span<float> right, std::int64_t frame,
                 bool held) noexcept;

    /// Audio thread: forgets what it was running, as after a seek.
    void sleep() noexcept;

    /// Whether a block has a tail still to run.
    [[nodiscard]] bool awake() const noexcept;

    /// Audio thread, or any thread while it does not run: the frames by
    /// which its output lags its input along its longest path, as its
    /// blocks' values stand (EffectChain::latency()).
    [[nodiscard]] std::int64_t latency() const noexcept;

    /// The frames each block was late by when it was made, which its paths
    /// are put in step by; empty for a rig in a row, which needs none.
    [[nodiscard]] std::span<const std::int64_t> blockLatencies() const noexcept {
        return latencies_;
    }

    /// The frames a rig of `rig`'s blocks is late by along its longest
    /// path, each block late by `latencies` (one a block, in order).
    [[nodiscard]] static std::int64_t pathLatency(const core::Rig& rig,
                                                  std::span<const std::int64_t> latencies);

    /// Any thread: the frames a rig of `rig`'s blocks would be late by once
    /// its values have settled, along its longest path
    /// (EffectChain::latencyOf()), its captures' counted from `captures`
    /// without reading their files (CaptureSource::latencyAt()). Not
    /// real-time safe.
    [[nodiscard]] static std::int64_t latencyOf(const core::Rig& rig, double sampleRate,
                                                bool exporting = false,
                                                const CaptureSource* captures = nullptr);

    /// What it could not play as its blocks ask, one line each, said when it
    /// was made: a capture block with no source of captures, or whose file
    /// is not a capture it can play. Such a block passes the sound through.
    [[nodiscard]] const std::vector<std::string>& problems() const noexcept { return problems_; }

    /// Any thread: the level into the rig (ADR-0410, section 12). `probeGain`
    /// is the linear gain that brings its sound to the reference level
    /// (InputLevels), `trimDb` the player's own (core::Rig::trim); the
    /// two multiply. A change glides over the next block, unless `now`: a rig
    /// that has not run yet stands at it from its first frame.
    void setInputLevel(double probeGain, double trimDb, bool now = false) noexcept;

    /// Any thread: the linear gain into the rig as set.
    [[nodiscard]] double inputGain() const noexcept {
        return static_cast<double>(gainTo_.value.load(std::memory_order_relaxed));
    }

    /// Any thread: the samples that reached the rig's input above full scale,
    /// after its input gain, and those that reached a capture block (block
    /// `block` of the rig; 0 for any other kind) above full scale after its
    /// own input, since it was made or reset. The audio thread counts them
    /// with atomics, as the meters are kept (ADR-0386).
    [[nodiscard]] std::uint64_t inputClips() const noexcept {
        return over_.empty() ? 0 : over_.back()->load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t captureClips(std::size_t block) const noexcept;
    /// The sum of captureClips() over its blocks.
    [[nodiscard]] std::uint64_t captureClips() const noexcept;
    /// Any thread: the samples block `block` of the rig gave above full scale
    /// (BlockClips::over). A rig made anew in place of one (keep()) goes on
    /// counting for the blocks both hold, so that what clipped before an edit
    /// stays told after it.
    [[nodiscard]] std::uint64_t overClips(std::size_t block) const noexcept {
        return block < blocks_ ? over_[block]->load(std::memory_order_relaxed) : 0;
    }
    /// Any thread: all of them, as those of rig `rig` of track `track`.
    /// Allocates.
    [[nodiscard]] RigClips clips(std::size_t track, core::RigId rig) const;
    /// Any thread: counts from 0 again: the block whose identifier is `only`,
    /// the rig's input for 0, or with none its input and every block. What
    /// the audio thread counts meanwhile is never lost: it is counted before
    /// or after.
    void resetClips(std::optional<core::RigBlockId> only = std::nullopt) noexcept;

    /// Any thread: the player's trim as set (setInputLevel()), in dB.
    [[nodiscard]] double trim() const noexcept {
        return trim_.value.load(std::memory_order_relaxed);
    }

    /// The identifiers of its blocks, in order.
    [[nodiscard]] std::span<const core::RigBlockId> blockIds() const noexcept { return ids_; }

    /// Audio thread: the frames it runs from now on are copied into `tap` too
    /// (EffectTap, its `effect` filled in here), until untap(), for a meter
    /// (ADR-0448): those before or after (`tap.after`) the block whose
    /// identifier is `block`, on whichever path it is, or, for 0, the rig's
    /// input once its gain is applied, or its output. Frames are copied at the
    /// width they have there, mono ones to both sides. Before a mix, its
    /// inputs together as a bypassed one would mix them; after a split, its
    /// first output. A tap of the output also has the most each block takes
    /// off kept (reductions()). Returns false, taking nothing, for a block it
    /// lacks. The taps are the caller's and must outlive untap().
    bool tap(EffectTap& tap, core::RigBlockId block) noexcept;
    /// Audio thread: copies into no tap any more.
    void untap() noexcept;
    /// Audio thread: the most each block took off since its output was last
    /// tapped, in dB, band by band; 0 for a block that reduces nothing.
    [[nodiscard]] std::span<const BandReductions> reductions() const noexcept { return deepest_; }
    /// How many bands block `block` has (EffectChain::bands()).
    [[nodiscard]] std::size_t bands(std::size_t block) const noexcept;

    /// Control thread, before it runs: its blocks are to be exported
    /// (EffectChain::forExport()).
    void forExport() noexcept;

    /// How many chains its blocks run in: blocks in a row of one width run
    /// as one.
    [[nodiscard]] std::size_t sections() const noexcept;

    /// How many buffers it made for its paths: none for a rig in a row.
    [[nodiscard]] std::size_t buffers() const noexcept { return buffers_.size() / (2 * kChunk); }

    /// How many delay lines put its paths in step.
    [[nodiscard]] std::size_t delayLines() const noexcept { return lines_.size(); }

    /// Control thread: each block's time is taken on the audio thread while
    /// it runs, or no longer (ADR-0410, section 12): while the rig is on
    /// screen, for its blocks' share of the processor. Off, the audio thread
    /// pays one relaxed atomic load a block it runs; on, two clock readings a
    /// block it runs. The first call that turns it on makes the ring the
    /// readings go through, as the meters' (ADR-0386), of room for
    /// `readings` of them (about 3 s by default; an offline render, read
    /// once at its end, asks for the whole song).
    void measure(bool on, std::size_t readings = kCostReadings);
    /// The readings a measured rig's ring holds by default.
    static constexpr std::size_t kCostReadings = 64;
    /// The frames a reading covers at least, at `sampleRate`: about 50 ms.
    [[nodiscard]] static std::uint64_t costFrames(double sampleRate) noexcept {
        return static_cast<std::uint64_t>(sampleRate / 20.0);
    }
    /// Any thread: whether its blocks are timed.
    [[nodiscard]] bool measuring() const noexcept {
        return measuring_.value.load(std::memory_order_relaxed);
    }
    /// One reading thread: what the audio thread measured since the last
    /// call, in readings of about 50 ms of frames each: nothing before the
    /// first reading. Allocates.
    [[nodiscard]] MeasuredRig takeCosts();
    /// The same, added to `costs` (made empty first when it is not of this
    /// rig's blocks), its shares worked out over all it holds.
    void takeCosts(MeasuredRig& costs);

private:
    // What happens to the frames before a step runs.
    enum class Turn : std::uint8_t { None, Widen, Sum };
    // What a step does: runs blocks in a row as a chain, splits, or mixes.
    enum class Op : std::uint8_t { Chain, Split, Mix };
    // The frames a rig with paths runs at a time, in buffers of this size.
    static constexpr std::size_t kChunk = 256;
    static constexpr std::size_t kNoLine = static_cast<std::size_t>(-1);
    static constexpr std::size_t kMixInputs = 4;

    // An output that feeds an input of a step: in buffer `buffer`, of two
    // sides or not, through delay line `line` (kNoLine for none) to meet the
    // others in step; `source` names it (sourceKey()).
    struct Feed {
        std::size_t source = 0;
        std::size_t line = kNoLine;
        std::uint8_t port = 0;
        std::uint8_t buffer = 0;
        bool wide = false;
    };
    // A delay line: `frames` long, mono or two sides.
    struct Line {
        std::vector<float> left;
        std::vector<float> right;
        std::size_t at = 0;
        std::int64_t held = 0; // frames of sound still inside it
    };
    // The values of a split or a mix as the control thread hands them over.
    struct Router;
    struct Step {
        Op op = Op::Chain;
        Turn turn = Turn::None;
        std::size_t first = 0;   // its first block
        std::size_t count = 0;   // its blocks: a chain's, else one
        std::vector<Feed> feeds; // its inputs; empty: it runs on `buffer` as it is
        // Where each input is gathered (a mix's four; the first for others);
        // the first used holds its output.
        std::array<std::uint8_t, kMixInputs> into{};
        std::array<bool, kMixInputs> intoWide{};
        std::uint8_t used = 0;   // a mix's inputs that are fed, a bit each
        std::uint8_t buffer = 0; // where it gives its first output
        std::uint8_t second = 0; // a split's second output, if `split2`
        bool split2 = false;
        bool wide = false; // what it runs at, its turn made
        EffectChain chain{};
        // Shared with a later rig that keeps the block (keep()).
        std::shared_ptr<Router> router{};
    };

    // Runs the plan over frames whose buffer 0 is `left` and `right`.
    template <typename Run>
    void runPlan(std::span<float> left, std::span<float> right, Run&& run) noexcept;
    // Runs it a chunk at a time, `run(chain, left, right, offset)`.
    template <typename Run>
    void runChunks(std::span<float> left, std::span<float> right, Run&& run) noexcept;
    // The same, its blocks timed or not as runChunks() set it.
    template <typename Run>
    void runTimed(std::span<float> left, std::span<float> right, Run&& run) noexcept;
    // Copies `n` frames from around a split or a mix into its taps.
    void copyAround(const Step& step, bool after, std::size_t n) noexcept;
    // Copies the rig's input or its output into its taps.
    void copyWhole(bool after, std::span<const float> left, std::span<const float> right) noexcept;
    // Applies the input gain, counting what clips (audio thread).
    void takeInput(std::span<float> left, std::span<float> right) noexcept;
    // The left and right of buffer `b` for `n` frames.
    [[nodiscard]] std::span<float> leftOf(std::uint8_t b, std::size_t n) noexcept;
    [[nodiscard]] std::span<float> rightOf(std::uint8_t b, std::size_t n) noexcept;
    // Gathers step `step`'s feeds into input `port`'s buffer.
    void gather(Step& step, std::uint8_t port, std::size_t n) noexcept;
    void runSplit(Step& step, std::size_t n) noexcept;
    void runMix(Step& step, std::size_t n) noexcept;
    // Audio thread: starts timing the blocks of a process() call; ends it,
    // the frames counted and a reading handed over once there are enough.
    void startTiming() noexcept;
    void endTiming(std::size_t frames) noexcept;

    std::vector<Step> steps_;
    std::size_t blocks_ = 0;
    std::vector<core::EffectKind> kinds_;
    std::vector<core::RigBlockId> ids_;
    // The longest a whole note lasts in the tempi it was made for, which a
    // delay's room is made for (keep()).
    double whole_ = 0.0;
    std::vector<std::vector<core::RigCable>> cables_; // as written
    // What it reads from the score (ADR-0427), when a block does: the
    // parameters each block follows, the notes lane and the earliness they
    // were made for, and the notes as spans, for the gates.
    std::vector<std::vector<core::RigFollow>> follows_;
    bool scored_ = false;
    std::int64_t early_ = 0;
    std::vector<RigMotionLane> motion_; // as given: carries() compares them
    // Each lane: whether a block reads it, whether it was given, and, when a
    // parameter follows it, the points it followed.
    std::array<bool, core::kEnumCount<core::LaneSource>> read_{};
    std::array<bool, core::kEnumCount<core::LaneSource>> followed_{};
    std::array<bool, core::kEnumCount<core::LaneSource>> given_{};
    std::array<std::vector<MixPoint>, core::kEnumCount<core::LaneSource>> held_;
    std::shared_ptr<const detail::NoteSpans> spans_;
    std::vector<std::int64_t> latencies_;
    // The extra buffers, each kChunk frames left then right; and buffer 0's
    // right side when the track has none.
    std::vector<float> buffers_;
    std::vector<float> scratchRight_;
    std::vector<Line> lines_;
    // Buffer 0 while a chunk runs.
    std::span<float> left0_;
    std::span<float> right0_;
    std::size_t outKey_ = 0;     // its output's key: the last block's first
    std::uint8_t outBuffer_ = 0; // where its output ends, copied to buffer 0
    bool chunked_ = false;       // runs a chunk at a time, in its buffers
    bool stereoIn_ = false;
    bool stereoOut_ = false;
    bool ends_ = false; // its output has two sides
    bool moves_ = false;

    // Hands the blocks that read the score (gates, followed parameters)
    // their lanes.
    void readScore(const core::Rig& rig, const RigLanes& lanes, bool exporting);

    // The files and blend a cabinet's response was made of.
    struct CabinetKey {
        std::vector<core::Sha256> files;
        double blend = 0.0;
        bool operator==(const CabinetKey&) const = default;
    };
    [[nodiscard]] static CabinetKey cabinetKey(const core::RigBlock& block);
    // The file, quality and size a capture block plays: none for another
    // kind or a capture without a file. An automatic quality plays the size
    // chosen for it (RigLanes::sizes).
    struct CaptureKey {
        std::optional<core::Sha256> file;
        core::CaptureQuality quality = core::CaptureQuality::Automatic;
        CaptureSize size = CaptureSize::Light;
        bool operator==(const CaptureKey&) const = default;
    };
    [[nodiscard]] static CaptureKey captureKey(const core::RigBlock& block, CaptureSize chosen);
    // Hands each capture block of `rig` the capture `captures` prepares.
    void prepareCaptures(const core::Rig& rig, const CaptureSource* captures,
                         std::span<const CaptureSize> sizes);
    // Whether `held` is the file and quality `key` asks for, at any size an
    // automatic quality is given.
    [[nodiscard]] static bool sameCapture(const CaptureKey& held, const CaptureKey& key) noexcept;
    // Whether it holds `rig`'s blocks, their identifiers and kinds in the
    // same order, with the same cables.
    [[nodiscard]] bool holdsKinds(const core::Rig& rig) const noexcept;
    // The chain block `block` runs in and its place there; null for a split
    // or a mix.
    [[nodiscard]] std::pair<EffectChain*, std::size_t> placeOf(std::size_t block) noexcept;
    [[nodiscard]] std::pair<const EffectChain*, std::size_t>
    placeOf(std::size_t block) const noexcept;
    // The split or mix of block `block`; null for one in a chain.
    [[nodiscard]] Step* routerOf(std::size_t block) noexcept;
    [[nodiscard]] const Step* routerOf(std::size_t block) const noexcept;
    // Each block's: its cabinet's key, empty for any other kind.
    std::vector<CabinetKey> offered_;
    // Each block's: its capture's key, empty for any other kind.
    std::vector<CaptureKey> captured_;
    std::vector<std::string> problems_;
    double sampleRate_ = 0.0;
    // The linear gain into the rig: where it goes (any thread) and where it
    // stands (audio thread).
    // Atomics that a move carries over by value (a rig is moved only before
    // it runs).
    template <typename T>
    struct Cell {
        std::atomic<T> value;
        explicit Cell(T v) noexcept : value(v) {}
        Cell(Cell&& other) noexcept : value(other.value.load(std::memory_order_relaxed)) {}
        Cell& operator=(Cell&& other) noexcept {
            value.store(other.value.load(std::memory_order_relaxed), std::memory_order_relaxed);
            return *this;
        }
    };
    Cell<float> gainTo_{1.0f};
    float gainNow_ = 1.0f;
    // The probe's part of gainTo_, and the gain of a trim a hand holds
    // (holdTrim()) in place of its own, not a number for none.
    Cell<double> probeGain_{1.0};
    Cell<double> heldTrim_{std::numeric_limits<double>::quiet_NaN()};
    bool ran_ = false; // audio thread: it took its input before
    Cell<double> trim_{0.0};
    // The samples each block gave above full scale, then those at the input:
    // shared with the rig made in its place (keep()).
    std::vector<std::shared_ptr<std::atomic<std::uint64_t>>> over_;
    // Audio thread: the taps of its input, its output, its splits and its
    // mixes (those of other blocks are their chains'), none mostly, and the
    // most each block took off while its output is tapped.
    EffectTap* taps_ = nullptr;
    std::vector<BandReductions> deepest_;
    // Its blocks timed while it runs (measure()): the flag, and the ring of
    // readings, each the frames then every block's nanoseconds, made once.
    struct CostRing;
    Cell<bool> measuring_{false};
    Cell<CostRing*> ring_{nullptr};
    std::unique_ptr<CostRing> ownRing_;
    // Audio thread: the ring of the call being timed, null when none is;
    // what is added up for the next reading.
    CostRing* timing_ = nullptr;
    std::vector<std::uint64_t> spent_;
    std::uint64_t spentFrames_ = 0;
    bool timed_ = false; // the last call was timed
};

} // namespace ghostnote::audio
