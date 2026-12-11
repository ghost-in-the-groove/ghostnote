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
#include <string>
#include <vector>

namespace ghostnote::core {

/// The most rigs a track holds.
inline constexpr std::size_t kMaxRigs = 8;

/// The most a rig's trim moves the level into it, in dB either way
/// (ADR-0410, section 12).
inline constexpr double kMaxRigTrim = 24.0;
/// The most blocks a rig holds.
inline constexpr std::size_t kMaxRigBlocks = 24;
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
/// cables into one input are summed. A block's parameters do not change
/// during the song yet: its effect holds no changes (ADR-0410, task 18).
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
    /// it has, up to blockFiles()' most. A file that could not be read leaves
    /// its block switched off and out of this list.
    std::vector<AssetRef> files{};

    friend bool operator==(const RigBlock&, const RigBlock&) = default;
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
/// checkEffects() takes it with no changes during the song, files as
/// blockFiles() allows for its kind and none empty, cables only from
/// the rig's input or a block before it, at most once each, ports its kinds
/// have (blockInputs(), blockOutputs(); the rig's input has one), a place on the board within
/// kMaxBoardCell; every block reaching the output and at most kMaxRigPaths paths side by side.
void checkRig(const Rig& rig);

/// Throws std::invalid_argument unless `rigs` are those a track may hold: at
/// most kMaxRigs, identifiers unique in the track, each as checkRig() takes
/// it.
void checkRigs(std::span<const Rig> rigs);

/// The rig of `rigs` whose identifier is `rig`, or null.
[[nodiscard]] const Rig* findRig(std::span<const Rig> rigs, RigId rig) noexcept;

/// The most snapshots a rig holds, each in a slot (ADR-0410, section 2).
inline constexpr std::size_t kMaxSnapshots = 8;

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

/// The measures where the rig changes a score draws differ between two
/// versions of a track (`wasRigs` and `wasChanges`, then `isRigs` and
/// `isChanges`): one added, taken away, to another rig or snapshot, or to a
/// rig that has another name now. In order, each once.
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
