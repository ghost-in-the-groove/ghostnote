// SPDX-License-Identifier: AGPL-3.0-or-later
// How the Rig tab's board lays a rig out (ADR-0441, section 6): a cell for
// every block and for the rig's two ends, the audio cables between them, what
// the keyboard's arrows and a screen reader take from them. A pure function
// of the rig: no window, no Qt Quick, no pixels (rig_board_geometry.hpp puts
// the cells on the screen).
#pragma once

#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

/// What a node of the board is: the rig's input, one of its blocks or its
/// output.
enum class BoardRole : std::uint8_t { Input, Block, Output };

/// One card of the board. Nodes are numbered in running order: node 0 is the
/// rig's input, node b + 1 is block b of the rig's list, and the last node is
/// the rig's output (RigBoard::output()).
struct BoardNode {
    BoardRole role = BoardRole::Block;
    /// The block's identifier in its rig; 0 for the two ends.
    core::RigBlockId id = 0;
    core::EffectKind kind = core::EffectKind::Utility;
    /// Where the card stands, in cells: a column from the left, a row from the
    /// top. May be negative for a block the player moved there.
    core::BoardCell cell{};
    /// Whether the card keeps the cell the rig holds for it (RigBlock::at).
    bool moved = false;
    /// How many places the card takes cables into and gives them out of: a
    /// split gives two, a mix takes four, the input gives one and takes none,
    /// the output takes one and gives none.
    std::uint8_t inputs = 0;
    std::uint8_t outputs = 0;
};

/// An audio cable. Every cable of the rig is one, in the order the rig's
/// blocks take them (core::cablesInto() block after block), then the cable
/// into the output, from the last block (from the input for a rig with no
/// block).
struct BoardCable {
    std::size_t from = 0; ///< a node, its output `fromPort`
    std::size_t to = 0;   ///< a node, its input `toPort`
    std::uint8_t fromPort = 0;
    std::uint8_t toPort = 0;
    /// The cable as the rig holds it, for the edits (core::RigCable): from the
    /// input or a block. The cable into the output is no cable of the rig's:
    /// no edit takes it, the output being its last block's.
    core::RigCable cable{};
    /// The row the cable runs along between the columns of its two ends: that
    /// of its source unless a card stands in the way, then another that is free.
    std::int32_t runRow = 0;
    /// Whether the sound it carries has two sides (audio::rigWidths()).
    bool stereo = false;
    /// Whether it goes into a block that sums two sides into one: the board
    /// marks the place where the two lines become one.
    bool summed = false;
};

/// What the arrows of the keyboard reach from a node (ADR-0441, section 6):
/// Left and Right follow the cables (the nearest row when several), Up and
/// Down change path (the nearest row above or below, then the nearest column).
/// Only blocks are reached upward and downward; the ends are reached by
/// following the cables.
struct BoardNeighbours {
    std::optional<std::size_t> left;
    std::optional<std::size_t> right;
    std::optional<std::size_t> up;
    std::optional<std::size_t> down;

    friend bool operator==(const BoardNeighbours&, const BoardNeighbours&) = default;
};

/// What a screen reader says of a block: its place in the running order
/// ("2 of 6") and the nodes it takes its sound from and gives it to, each
/// once, in the order of the cables.
struct ReaderEntry {
    std::size_t node = 0;
    std::size_t place = 0; ///< from 1
    std::size_t of = 0;    ///< how many blocks the rig holds
    std::span<const std::size_t> from;
    std::span<const std::size_t> to;
};

/// A rig laid out on the board.
class RigBoard {
public:
    /// Every node, in running order.
    std::vector<BoardNode> nodes;
    /// Every cable, as BoardCable says.
    std::vector<BoardCable> cables;
    /// The arrows' neighbours of each node.
    std::vector<BoardNeighbours> neighbours;
    /// The lowest and the highest cell of any node.
    core::BoardCell low{};
    core::BoardCell high{};

    /// How many blocks the rig holds.
    [[nodiscard]] std::size_t blocks() const noexcept { return nodes.size() - 2; }
    /// The node of the rig's input.
    [[nodiscard]] static constexpr std::size_t input() noexcept { return 0; }
    /// The node of the rig's output.
    [[nodiscard]] std::size_t output() const noexcept { return nodes.size() - 1; }
    /// The node of block `block` of the rig's list.
    [[nodiscard]] static constexpr std::size_t nodeOfBlock(std::size_t block) noexcept {
        return block + 1;
    }
    /// The place in the rig's list of the block at `node`; none for an end.
    [[nodiscard]] std::optional<std::size_t> blockOf(std::size_t node) const noexcept;

    /// The nodes that give sound to `node`, and those it gives sound to, each
    /// once, in the order of the cables.
    [[nodiscard]] std::span<const std::size_t> sourcesOf(std::size_t node) const noexcept;
    [[nodiscard]] std::span<const std::size_t> targetsOf(std::size_t node) const noexcept;

    /// The blocks in running order, each with its neighbours, for a screen
    /// reader (the cables are not read: they are said here).
    [[nodiscard]] std::vector<ReaderEntry> runningOrder() const;

    /// The first cable that leaves `node`, through output 0 when it has a cable
    /// there, else through any; none for the output.
    [[nodiscard]] std::optional<std::size_t> firstCableFrom(std::size_t node) const noexcept;

    /// Whether any node stands on `row` in a column strictly between `from`
    /// and `to`.
    [[nodiscard]] bool rowBlocked(std::int32_t row, std::int32_t from,
                                  std::int32_t to) const noexcept;

private:
    friend RigBoard rigBoardLayout(const core::Rig& rig, bool stereoIn);

    // Compressed rows: the neighbours of node i are links[start[i] ... start[i + 1]).
    std::vector<std::size_t> fromStart_;
    std::vector<std::size_t> fromLinks_;
    std::vector<std::size_t> toStart_;
    std::vector<std::size_t> toLinks_;
};

/// Lays `rig` out on the board (ADR-0441, section 6); the rig must pass
/// core::checkRig(). `stereoIn` says whether the track's sound has two sides
/// (the cables' widths follow audio::rigWidths()).
///  - A block's column is the longest way to it from the input, counting its
///    place in the cables: the input is column 0, the first block after it
///    column 1; the output stands one column past the farthest card.
///  - Its row is its path: it takes the row of the block that feeds it when it
///    is the first to be fed from that output; the next to be fed from the
///    same output, or from a split's other output, begin a new path below it;
///    a mix takes the highest of its paths. The first path stays on row 0.
///  - A block the player moved keeps the cell the rig holds for it
///    (core::RigBlock::at); where two moved blocks hold one cell, or one holds
///    the input's, the one earlier in the list keeps it and the other is laid
///    out as if never moved. The others step down a row until their cell is
///    free: they make room, and no two cards share a cell.
///  - The input stands at (0, 0); the output at the column past the farthest
///    card on row 0.
/// The same rig always gives the same board.
[[nodiscard]] RigBoard rigBoardLayout(const core::Rig& rig, bool stereoIn = true);

} // namespace ghostnote::app
