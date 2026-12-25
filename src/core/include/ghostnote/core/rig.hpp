// SPDX-License-Identifier: AGPL-3.0-or-later
// The guitar rig (ADR-0410): a track's blocks and the cables between them,
// played after its sound and before its chain of mixing effects. Values only:
// playback turns them into processors.
#pragma once

#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace ghostnote::core {

/// Why an edit of a rig's cables and blocks is refused, as a code a window
/// can put into the player's language; the English sentence stays for the
/// command line and the logs.
enum class RigRefusal : std::uint8_t {
    Other,           ///< Anything else a rig's rules refuse.
    MadeAtSource,    ///< A block made from the notes must stand at the input, before the others.
    OneOfAKind,      ///< A rig holds one of this kind at most.
    ReachesNoOutput, ///< A block would reach no output.
    TooManyPaths,    ///< More paths side by side than kMaxRigPaths.
    TooManyBlocks,   ///< More blocks than kMaxRigBlocks.
    NoIdentifier,    ///< No block identifier is left in the rig.
    NoSuchCable,     ///< The block takes no such cable.
    LastCable,       ///< A block takes at least one cable.
    Loop,            ///< The cable would make a block feed itself.
    CableTaken,      ///< The block takes that cable already.
    NotBefore,       ///< A cable comes from a block that does not stand before it.
    BoardCell,       ///< A place on the board outside kMaxBoardCell.
    NoOutputPort,    ///< The block the cable leaves has no such output.
    NoInputPort,     ///< The block the cable enters has no such input.
    PathOrder,       ///< A path goes beside blocks from the first to the last.
    PathRoom,        ///< A path's split and mix would not fit in the rig.
};
/// The last code, for walking them all.
inline constexpr RigRefusal kLastRigRefusal = RigRefusal::PathRoom;

/// The exception a rig's edit throws: an invalid argument that also says why
/// by code.
class RigRefused : public std::invalid_argument {
public:
    RigRefused(RigRefusal why, const std::string& words)
        : std::invalid_argument(words), why_(why) {}
    [[nodiscard]] RigRefusal why() const noexcept { return why_; }

private:
    RigRefusal why_;
};

/// The most rigs a track holds.
inline constexpr std::size_t kMaxRigs = 8;

/// The most a rig's trim moves the level into it, in dB either way
/// (ADR-0410, section 12).
inline constexpr double kMaxRigTrim = 24.0;
/// The most blocks a rig holds.
inline constexpr std::size_t kMaxRigBlocks = 24;
/// The most macros a rig holds, each in a slot that never shifts (ADR-0410,
/// section 2).
inline constexpr std::size_t kMaxMacros = 8;
/// The most parameters one macro drives.
inline constexpr std::size_t kMaxMacroTargets = 8;
/// The most snapshots a rig holds, each in a slot that never shifts.
inline constexpr std::size_t kMaxSnapshots = 8;
/// The most paths a rig runs side by side.
inline constexpr std::size_t kMaxRigPaths = 4;
/// The furthest a block may be put from the board's origin, either way, in
/// the board's cells.
inline constexpr std::int32_t kMaxBoardCell = 1000;

/// The most files a block plays: a cabinet's two impulse responses.
inline constexpr std::size_t kMaxBlockFiles = 2;

/// The files a block of `kind` plays (ADR-0410, section 2): their kind and
/// how many at most; none (a count of 0) for a kind that plays no file.
struct BlockFiles {
    AssetKind kind = AssetKind::ImpulseResponse;
    std::size_t most = 0;
};
[[nodiscard]] BlockFiles blockFiles(EffectKind kind) noexcept;

/// How many inputs a block of `kind` has (ADR-0410, section 2): a mix's
/// MixBlockParameter::kInputs, every other kind's one.
[[nodiscard]] std::size_t blockInputs(EffectKind kind) noexcept;

/// How many outputs a block of `kind` has: a split's two (below and above,
/// or the two shares), every other kind's one.
[[nodiscard]] std::size_t blockOutputs(EffectKind kind) noexcept;

/// A block's identifier: unique in its rig and never used again in it, from 1.
using RigBlockId = std::uint32_t;
/// A rig's identifier: unique in its track, from 1.
using RigId = std::uint32_t;

/// A cable into a block: from an output of a block earlier in the rig (or
/// from the rig's input) to one of the block's inputs. Ports count from 0:
/// a split has two outputs and a mix four inputs (blockOutputs(),
/// blockInputs()), every other kind one of each.
struct RigCable {
    /// The block it comes from; none for the rig's input.
    std::optional<RigBlockId> from{};
    /// Which output of that block.
    std::uint8_t fromPort = 0;
    /// Which input of the block it goes into.
    std::uint8_t toPort = 0;

    /// A cable from the rig's input, or from block `block`'s first output.
    [[nodiscard]] static RigCable ofInput() noexcept { return {}; }
    [[nodiscard]] static RigCable ofBlock(RigBlockId block) noexcept { return {.from = block}; }

    friend bool operator==(const RigCable&, const RigCable&) = default;
};

/// A lane the sequencer reads from the track's score, in seconds like the
/// lanes of ADR-0342 (ADR-0427): a list of points from 0 to 1 over the song.
enum class LaneSource : std::uint8_t {
    /// Whether a note of the track sounds, known ahead of time: 0 between
    /// notes, from just above 0 to 1 while one sounds, the velocity of the
    /// latest struck over 127.
    Notes,
    /// Where the wah pedal is (ADR-0429): 1 from a mark that opens it and 0
    /// from one that closes it, held until the next mark, from the first
    /// mark's value at the start of the song.
    Wah,
    /// Where the whammy bar is (ADR-0410, section 7): the curve of each beat's
    /// whammy bar over its notes, 0.5 at rest, 0 two octaves down and 1 two
    /// octaves up (BendCurve::kMaxCents), in a straight line between its
    /// points, and at rest outside them.
    WhammyBar,
};
template <>
struct EnumNames<LaneSource> {
    static constexpr auto kNames = std::to_array<std::string_view>({"notes", "wah", "whammy-bar"});
};
static_assert(namesEnd(LaneSource::WhammyBar));

/// A parameter of a block that follows a score lane (ADR-0427): during the
/// song its value is the lane's, 0 giving the parameter's minimum and 1 its
/// maximum, in a straight line between. Only a parameter that glides
/// (EffectParameter::glides()) may follow one.
struct RigFollow {
    std::size_t parameter = 0; ///< its place in effectParameters()
    LaneSource source = LaneSource::Notes;

    friend bool operator==(const RigFollow&, const RigFollow&) = default;
};

/// Where the player put a block on the board, in its cells.
struct BoardCell {
    std::int32_t x = 0;
    std::int32_t y = 0;

    friend bool operator==(const BoardCell&, const BoardCell&) = default;
};

/// One block of a rig: its identifier, the effect it is (ADR-0410: a block is
/// an effect placed in a rig), the cables into it and where it is on the
/// board when the player moved it, the parameters that follow a score lane
/// and the files it plays if its kind plays some (blockFiles()). With no
/// cable written, a block takes the
/// block before it in the rig (the first block, the rig's input); several
/// cables into one input are summed. Its parameters change during the song as
/// a chain's do (ADR-0342): its effect's changes, which core answers with the
/// macros and snapshots (rigValue()).
struct RigBlock {
    RigBlockId id = 0;
    Effect effect{};
    std::vector<RigCable> from{};
    std::optional<BoardCell> at{};
    /// The parameters that follow a score lane, by parameter, each at most
    /// once (ADR-0427).
    std::vector<RigFollow> follows{};
    /// The files it plays, in their order (a cabinet's first and second
    /// impulse response), each shared with every copy of the song: as many as
    /// it has, up to blockFiles()' most. A file whose bytes could not be read
    /// stays in its place without them (Asset::missing(), ADR-0447); what the
    /// block plays then is playedFiles().
    std::vector<AssetRef> files{};
    /// The circuit an amp is shown as, a place in effectPresets(): the preset
    /// chosen last, kept while its knobs turn and never changing the sound.
    /// Every amp in a song has one (Song::setRigs()); no other kind does.
    std::optional<std::uint8_t> circuit{};

    friend bool operator==(const RigBlock&, const RigBlock&) = default;
};

/// The circuit amp `block` of `rig` is shown as: the one it keeps while that
/// has the amp's voicing, or else the preset nearest to its values, leaving
/// out what a macro drives.
[[nodiscard]] std::uint8_t ampCircuit(const struct Rig& rig, const RigBlock& block);

/// The files of `block` that can be played, in their order: those that are not
/// missing (ADR-0447). A cabinet with one of its two responses missing plays
/// the other alone; a block none of whose files is here passes the sound as it
/// does switched off.
[[nodiscard]] std::vector<AssetRef> playedFiles(const RigBlock& block);

/// Whether `block` has a file that can be played.
[[nodiscard]] bool playsAFile(const RigBlock& block) noexcept;

/// Whether `block` changes the sound: changesSound() of its effect, and, for a
/// kind that plays files (blockFiles()), a file it can play too: a cabinet or
/// a capture with none passes the sound as it does switched off (ADR-0447).
[[nodiscard]] bool blockChangesSound(const RigBlock& block) noexcept;

/// One parameter a macro drives (ADR-0410, section 2): the macro's value, 0
/// to 1, takes the parameter from `from` to `to` in a straight line. `to`
/// below `from` inverts the macro. The parameter glides
/// (EffectParameter::glides()) and has no lane of its own, no snapshot value
/// and no other macro.
struct MacroTarget {
    RigBlockId block = 0;
    std::size_t parameter = 0; ///< its place in effectParameters()
    double from = 0.0;         ///< the parameter at the macro's 0
    double to = 1.0;           ///< the parameter at the macro's 1

    friend bool operator==(const MacroTarget&, const MacroTarget&) = default;
};

/// A macro of a rig, in slot `slot` (below kMaxMacros): a name, a value from 0
/// to 1 as the rig stands, up to kMaxMacroTargets parameters it drives, and
/// how its value changes during the song (ADR-0342): changes of its parameter
/// 0, whose values are the macro's, from 0 to 1.
struct RigMacro {
    std::uint8_t slot = 0;
    std::string name;
    double value = 0.0;
    std::vector<MacroTarget> targets{};
    std::vector<EffectChange> changes{};

    friend bool operator==(const RigMacro&, const RigMacro&) = default;
};

/// A parameter's value in a snapshot.
struct SnapshotValue {
    RigBlockId block = 0;
    std::size_t parameter = 0;
    double value = 0.0;

    friend bool operator==(const SnapshotValue&, const SnapshotValue&) = default;
};

/// A macro's value in a snapshot, by its slot.
struct SnapshotMacro {
    std::uint8_t macro = 0;
    double value = 0.0;

    friend bool operator==(const SnapshotMacro&, const SnapshotMacro&) = default;
};

/// A block switched off or on by a snapshot, whatever the rig holds.
struct SnapshotSwitch {
    RigBlockId block = 0;
    bool bypassed = false;

    friend bool operator==(const SnapshotSwitch&, const SnapshotSwitch&) = default;
};

/// A snapshot of a rig, in slot `slot` (below kMaxSnapshots): a name and only
/// what differs from the rig as it stands (ADR-0410, section 2): values of
/// parameters and of macros, and blocks switched on or off. The files a block
/// plays are not part of it.
struct RigSnapshot {
    std::uint8_t slot = 0;
    std::string name;
    std::vector<SnapshotValue> values{};
    std::vector<SnapshotMacro> macros{};
    std::vector<SnapshotSwitch> switches{};

    friend bool operator==(const RigSnapshot&, const RigSnapshot&) = default;
};

/// A rig: its identifier, its name and its blocks. The list of blocks is the
/// running order: cables only go forward, the rig's output is its last
/// block's, and every block reaches it. A rig with no block passes its sound
/// on as it comes.
struct Rig {
    RigId id = 0;
    std::string name;
    std::vector<RigBlock> blocks{};
    /// The identifier the next block added gets: above every block's, and
    /// above every block's the rig ever held, so none is used again.
    RigBlockId nextBlock = 1;
    /// The player's own trim of the level into the rig, in dB, from -kMaxRigTrim
    /// to kMaxRigTrim: it adds to the gain that brings the track's sound to
    /// the level an amp or a capture expects (ADR-0410, section 12).
    double trim = 0.0;
    /// Its macros and snapshots: only the slots in use, in order of slot.
    std::vector<RigMacro> macros{};
    std::vector<RigSnapshot> snapshots{};

    /// The macro in slot `slot`, or null.
    [[nodiscard]] const RigMacro* macro(std::uint8_t slot) const noexcept;
    /// The snapshot in slot `slot`, or null.
    [[nodiscard]] const RigSnapshot* snapshot(std::uint8_t slot) const noexcept;
    /// The block whose identifier is `block`, or null.
    [[nodiscard]] const RigBlock* find(RigBlockId block) const noexcept;
    /// The place of the block whose identifier is `block` in the list, or
    /// nothing.
    [[nodiscard]] std::optional<std::size_t> indexOf(RigBlockId block) const noexcept;

    friend bool operator==(const Rig&, const Rig&) = default;
};

/// The cables into block `index` of `rig` as they run: those written, or
/// with none written one from the block before it (the first block's from
/// the rig's input). Throws std::out_of_range for a missing block.
[[nodiscard]] std::vector<RigCable> cablesInto(const Rig& rig, std::size_t index);

/// The most paths `rig` runs side by side: at each point between two blocks
/// of its list, how many outputs (and the rig's input) blocks after it
/// still take. 1 for a rig in a row; 0 for a rig with no block.
[[nodiscard]] std::size_t rigPaths(const Rig& rig);

/// Whether `rig` runs in a row: each block takes the block before it alone
/// (the first block, the rig's input), so that no path runs beside another.
/// True for a rig with no block.
[[nodiscard]] bool inARow(const Rig& rig) noexcept;

/// Throws std::invalid_argument unless `rig` is one a track may hold: an
/// identifier from 1, a name, at most kMaxRigBlocks blocks, each with an
/// identifier from 1, below nextBlock and unique in the rig, an effect as
/// checkEffects() takes it (its changes during the song only of parameters
/// that may move, rigParameterMoves()), files as
/// blockFiles() allows for its kind and none empty, cables only from
/// the rig's input or a block before it, at most once each, ports its kinds
/// have (blockInputs(), blockOutputs(); the rig's input has one), a place on the board within
/// kMaxBoardCell; every block reaching the output and at most kMaxRigPaths paths side by side;
/// its macros and snapshots in order of slot, each as the types above say, with
/// every parameter a macro drives free of a lane, a snapshot value and another
/// macro.
void checkRig(const Rig& rig);

/// Whether parameter `parameter` of a block of `kind` may change during the
/// song, be driven by a macro or hold a snapshot's value (ADR-0410, section
/// 2): any a rig's chain runs, but not a split's or a mix's, which route the
/// sound, and of the octaver and the whammy pedal, which the sound the notes
/// make reads (madeAtSource()), only the whammy's position, which bends the
/// layer's voices (ADR-0434).
[[nodiscard]] bool rigParameterMoves(EffectKind kind, std::size_t parameter) noexcept;

/// Whether a snapshot may switch a block of `kind` on or off during the song:
/// a block of a chain, not a split, a mix, an octaver or a whammy pedal.
[[nodiscard]] bool rigBlockSwitches(EffectKind kind) noexcept;

/// What the lanes say at one moment of the song, for rigValue(): which snapshot
/// of the rig is in force, and the value of each lane that has begun
/// (ADR-0342; a lane before its first point says nothing). The sequencer works
/// them out from the song's time; a caller with none passes none.
struct RigLaneValue {
    RigBlockId block = 0;
    std::size_t parameter = 0;
    double value = 0.0;
};
struct RigMacroLaneValue {
    std::uint8_t macro = 0;
    double value = 0.0;
};
struct RigMoment {
    std::optional<std::uint8_t> snapshot{};
    std::span<const RigLaneValue> lanes{};
    std::span<const RigMacroLaneValue> macroLanes{};
};

/// The macro that drives parameter `parameter` of block `block` of `rig`, and
/// the target it does it by; null when none does.
struct MacroDriver {
    const RigMacro* macro = nullptr;
    const MacroTarget* target = nullptr;
};
[[nodiscard]] MacroDriver macroDriving(const Rig& rig, RigBlockId block,
                                       std::size_t parameter) noexcept;

/// What parameter `parameter` of block `block` (its place in the list) of
/// `rig` is worth at `moment` (ADR-0410, section 2), the one answer for the
/// sequencer, the command line and the app, in this order: its macro's value
/// through the macro's range; else its own lane where it has begun; else the
/// snapshot in force; else the rig's value. A macro's value is its lane's
/// where that has begun, else the snapshot's, else its own.
[[nodiscard]] double rigValue(const Rig& rig, std::size_t block, std::size_t parameter,
                              const RigMoment& moment = {}) noexcept;

/// A macro's value at `moment`: its lane's where that has begun, else the
/// snapshot in force's, else its own.
[[nodiscard]] double rigMacroValue(const Rig& rig, const RigMacro& macro,
                                   const RigMoment& moment = {}) noexcept;

/// Whether block `block` (its place in the list) of `rig` is switched off at
/// `moment`: the snapshot in force's switch for it, else the block's own.
[[nodiscard]] bool rigBypassed(const Rig& rig, std::size_t block,
                               const RigMoment& moment = {}) noexcept;

/// `rig` as it stands at `moment`: every block's values and bypass flag as
/// rigValue() and rigBypassed() give them, no changes during the song, and the
/// macros' values as they stand. What a chain made from it plays before any
/// lane moves it.
[[nodiscard]] Rig rigValues(const Rig& rig, const RigMoment& moment = {});

/// Throws std::invalid_argument unless `rigs` are those a track may hold: at
/// most kMaxRigs, identifiers unique in the track, each as checkRig() takes
/// it.
void checkRigs(std::span<const Rig> rigs);

/// The rig of `rigs` whose identifier is `rig`, or null.
[[nodiscard]] const Rig* findRig(std::span<const Rig> rigs, RigId rig) noexcept;

/// A change of rig on a track (ADR-0410, section 5): from `offset` whole
/// notes into `measure` the track plays rig `rig`, from a snapshot slot when
/// it names one (macros and snapshots come with ADR-0410's task 18; until
/// then a slot is kept and written but plays as the rig stands). At most one
/// a place; they move with their measures as mix changes do (ADR-0297).
struct RigChange {
    /// One kind of change: at most one at a place (PlacedChange).
    static constexpr int parameter = 0;

    std::size_t measure = 0;
    Fraction offset{};
    RigId rig = 0;
    std::optional<std::uint8_t> snapshot{};

    friend bool operator==(const RigChange&, const RigChange&) = default;
};

/// True when `a` comes before `b` in a track's rig changes: by measure, then
/// offset.
[[nodiscard]] bool rigChangeBefore(const RigChange& a, const RigChange& b) noexcept;

/// The places in `rigs` of the rigs a track plays (ADR-0410, section 5): the
/// first, from the start, and every rig `changes` name, in the order of
/// `rigs`. Empty for a track with no rig.
[[nodiscard]] std::vector<std::size_t> usedRigs(std::span<const Rig> rigs,
                                                std::span<const RigChange> changes);

/// The rig in force at the start of `measure` (ADR-0410, section 5): the last
/// of `changes` (in order) at or before that measure that names a rig of
/// `rigs`, else the first rig; a change inside the measure counts for all of
/// it, as the Rig tab shows. Null for a track with no rig.
[[nodiscard]] const Rig* rigInForceAt(std::span<const Rig> rigs, std::span<const RigChange> changes,
                                      std::size_t measure) noexcept;

/// The measures where the rig changes a score draws differ between two
/// versions of a track (`wasRigs` and `wasChanges`, then `isRigs` and
/// `isChanges`): one added, taken away, to another rig or snapshot, to a rig
/// that has another name now, or whose snapshot stands with or without its
/// rig's name now. In order, each once.
[[nodiscard]] std::vector<std::size_t> rigChangeMeasures(std::span<const Rig> wasRigs,
                                                         std::span<const RigChange> wasChanges,
                                                         std::span<const Rig> isRigs,
                                                         std::span<const RigChange> isChanges);

/// Takes block `index` out of `rig`, joining the cables through it: each
/// block it fed takes what it took instead. Throws std::out_of_range for a
/// missing block. The rig may then fail checkRig() (more paths side by side).
void takeOutRigBlock(Rig& rig, std::size_t index);

/// Writes `rig`'s cables as short as they can be: a block whose only cable
/// is from the block right before it (or the first block's from the rig's
/// input) holds none.
void tidyRigCables(Rig& rig);

} // namespace ghostnote::core
