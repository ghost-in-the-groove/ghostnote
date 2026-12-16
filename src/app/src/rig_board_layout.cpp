// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_board_layout.hpp"

#include <ghostnote/audio/rig.hpp>
#include <ghostnote/core/rig.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

using core::BoardCell;

// What the layout knows of a node while it works.
struct Scratch {
    // Where the node would stand but for the player's moves: what the blocks
    // after it follow.
    BoardCell flow{};
    // How many cables left its output 0 straight on, and how many paths it
    // began below it.
    bool straight = false;
    std::int32_t branches = 0;
    bool placed = false;
};

bool occupied(const std::vector<BoardNode>& nodes, const std::vector<Scratch>& scratch,
              BoardCell cell) {
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (scratch[i].placed && nodes[i].cell == cell) {
            return true;
        }
    }
    return false;
}

// Groups the cables by the node they go into (`byTarget`) or come from, as
// the nodes at their other ends, each once, in the order of the cables.
void gather(std::vector<std::size_t>& start, std::vector<std::size_t>& links,
            const std::vector<BoardCable>& cables, std::size_t nodes, bool byTarget) {
    start.assign(nodes + 1, 0);
    for (const BoardCable& cable : cables) {
        ++start[(byTarget ? cable.to : cable.from) + 1];
    }
    for (std::size_t i = 0; i < nodes; ++i) {
        start[i + 1] += start[i];
    }
    links.assign(cables.size(), 0);
    std::vector<std::size_t> filled(start.begin(), start.end() - 1);
    for (const BoardCable& cable : cables) {
        const std::size_t at = byTarget ? cable.to : cable.from;
        const std::size_t other = byTarget ? cable.from : cable.to;
        const auto first = links.begin() + static_cast<std::ptrdiff_t>(start[at]);
        const auto last = links.begin() + static_cast<std::ptrdiff_t>(filled[at]);
        if (std::find(first, last, other) == last) {
            links[filled[at]++] = other;
        }
    }
    // Close the gaps the repeated ones left.
    std::size_t out = 0;
    for (std::size_t i = 0; i < nodes; ++i) {
        const std::size_t from = start[i];
        start[i] = out;
        for (std::size_t k = from; k < filled[i]; ++k) {
            links[out++] = links[k];
        }
    }
    start[nodes] = out;
    links.resize(out);
}

std::int32_t apart(std::int32_t a, std::int32_t b) {
    return a > b ? a - b : b - a;
}

void findNeighbours(RigBoard& board) {
    const std::size_t count = board.nodes.size();
    board.neighbours.assign(count, {});
    // Left and Right: along the cables, the nearest row, then the first cable.
    for (std::size_t c = 0; c < board.cables.size(); ++c) {
        const BoardCable& cable = board.cables[c];
        const auto better = [&](std::optional<std::size_t>& slot, std::size_t other,
                                std::size_t node) {
            if (!slot || apart(board.nodes[other].cell.y, board.nodes[node].cell.y) <
                             apart(board.nodes[*slot].cell.y, board.nodes[node].cell.y)) {
                slot = other;
            }
        };
        better(board.neighbours[cable.to].left, cable.from, cable.to);
        better(board.neighbours[cable.from].right, cable.to, cable.from);
    }
    // Up and Down: another path, the nearest row, then the nearest column,
    // then the earlier block.
    for (std::size_t node = 1; node + 1 < count; ++node) {
        const BoardCell at = board.nodes[node].cell;
        for (const bool up : {true, false}) {
            std::optional<std::size_t> best;
            std::int64_t bestKey = 0;
            for (std::size_t other = 1; other + 1 < count; ++other) {
                const std::int32_t dy = board.nodes[other].cell.y - at.y;
                if (up ? dy >= 0 : dy <= 0) {
                    continue;
                }
                const std::int64_t key =
                    (static_cast<std::int64_t>(std::abs(dy)) << 32) |
                    static_cast<std::int64_t>(apart(board.nodes[other].cell.x, at.x));
                if (!best || key < bestKey) {
                    best = other;
                    bestKey = key;
                }
            }
            (up ? board.neighbours[node].up : board.neighbours[node].down) = best;
        }
    }
}

// The row a cable runs along: its source's, unless a card stands between its
// columns on it, then the first free of a few rows near its ends and, failing
// those, the row above or below every card.
std::int32_t runRowOf(const RigBoard& board, const BoardCable& cable) {
    const BoardCell from = board.nodes[cable.from].cell;
    const BoardCell to = board.nodes[cable.to].cell;
    if (to.x - from.x < 2) {
        return from.y;
    }
    const std::array<std::int32_t, 8> candidates{from.y,           to.y,           from.y + 1,
                                                 from.y - 1,       to.y + 1,       to.y - 1,
                                                 board.high.y + 1, board.low.y - 1};
    for (const std::int32_t row : candidates) {
        if (!board.rowBlocked(row, from.x, to.x)) {
            return row;
        }
    }
    return board.high.y + 1;
}

} // namespace

std::optional<std::size_t> RigBoard::blockOf(std::size_t node) const noexcept {
    if (node == 0 || node + 1 >= nodes.size()) {
        return std::nullopt;
    }
    return node - 1;
}

std::span<const std::size_t> RigBoard::sourcesOf(std::size_t node) const noexcept {
    if (node + 1 >= fromStart_.size()) {
        return {};
    }
    return std::span(fromLinks_).subspan(fromStart_[node], fromStart_[node + 1] - fromStart_[node]);
}

std::span<const std::size_t> RigBoard::targetsOf(std::size_t node) const noexcept {
    if (node + 1 >= toStart_.size()) {
        return {};
    }
    return std::span(toLinks_).subspan(toStart_[node], toStart_[node + 1] - toStart_[node]);
}

std::vector<ReaderEntry> RigBoard::runningOrder() const {
    std::vector<ReaderEntry> order;
    order.reserve(blocks());
    for (std::size_t block = 0; block < blocks(); ++block) {
        const std::size_t node = nodeOfBlock(block);
        order.push_back({.node = node,
                         .place = block + 1,
                         .of = blocks(),
                         .from = sourcesOf(node),
                         .to = targetsOf(node)});
    }
    return order;
}

std::optional<std::size_t> RigBoard::firstCableFrom(std::size_t node) const noexcept {
    std::optional<std::size_t> any;
    for (std::size_t c = 0; c < cables.size(); ++c) {
        if (cables[c].from != node) {
            continue;
        }
        if (cables[c].fromPort == 0) {
            return c;
        }
        if (!any) {
            any = c;
        }
    }
    return any;
}

bool RigBoard::rowBlocked(std::int32_t row, std::int32_t from, std::int32_t to) const noexcept {
    return std::ranges::any_of(nodes, [&](const BoardNode& node) {
        return node.cell.y == row && node.cell.x > from && node.cell.x < to;
    });
}

RigBoard rigBoardLayout(const core::Rig& rig, bool stereoIn) {
    const std::size_t blocks = rig.blocks.size();
    RigBoard board;
    board.nodes.resize(blocks + 2);
    board.nodes.front().role = BoardRole::Input;
    board.nodes.front().outputs = 1;
    board.nodes.back().role = BoardRole::Output;
    board.nodes.back().inputs = 1;

    // Its cables, and what each block is.
    board.cables.reserve(blocks + 2);
    for (std::size_t b = 0; b < blocks; ++b) {
        const core::RigBlock& block = rig.blocks[b];
        BoardNode& node = board.nodes[b + 1];
        node.id = block.id;
        node.kind = block.effect.kind;
        node.inputs = static_cast<std::uint8_t>(core::blockInputs(node.kind));
        node.outputs = static_cast<std::uint8_t>(core::blockOutputs(node.kind));
        for (const core::RigCable& cable : core::cablesInto(rig, b)) {
            std::size_t from = 0;
            if (cable.from) {
                const std::optional<std::size_t> at = rig.indexOf(*cable.from);
                if (!at || *at >= b) {
                    continue; // a rig that fails checkRig(): the cable is left out
                }
                from = *at + 1;
            }
            BoardCable& added = board.cables.emplace_back();
            added.from = from;
            added.to = b + 1;
            added.fromPort = cable.fromPort;
            added.toPort = cable.toPort;
            added.cable = cable;
        }
    }
    {
        BoardCable& last = board.cables.emplace_back();
        last.from = blocks;
        last.to = blocks + 1;
        if (blocks > 0) {
            last.cable = core::RigCable::ofBlock(rig.blocks.back().id);
        }
    }

    // Where each block stands. The cells the player chose are claimed first,
    // the others make room.
    std::vector<Scratch> scratch(blocks + 2);
    scratch[0].placed = true; // the input, at (0, 0)
    for (std::size_t b = 0; b < blocks; ++b) {
        const std::optional<BoardCell>& at = rig.blocks[b].at;
        if (at && !occupied(board.nodes, scratch, *at)) {
            board.nodes[b + 1].cell = *at;
            board.nodes[b + 1].moved = true;
            scratch[b + 1].placed = true;
        }
    }
    std::size_t cable = 0;
    for (std::size_t b = 0; b < blocks; ++b) {
        const std::size_t node = b + 1;
        std::int32_t column = 1;
        std::int32_t row = std::numeric_limits<std::int32_t>::max();
        for (; cable < board.cables.size() && board.cables[cable].to == node; ++cable) {
            const BoardCable& in = board.cables[cable];
            Scratch& source = scratch[in.from];
            column = std::max(column, source.flow.x + 1);
            std::int32_t wanted = 0;
            if (in.fromPort == 0 && !source.straight) {
                source.straight = true;
                wanted = source.flow.y;
            } else {
                wanted = source.flow.y + 1 + source.branches++;
            }
            row = std::min(row, wanted);
        }
        if (row == std::numeric_limits<std::int32_t>::max()) {
            row = 0; // a rig that fails checkRig(): a block with no cable
        }
        BoardCell natural{.x = column, .y = row};
        if (!board.nodes[node].moved) {
            while (occupied(board.nodes, scratch, natural)) {
                ++natural.y;
            }
            board.nodes[node].cell = natural;
            scratch[node].placed = true;
        }
        scratch[node].flow = natural;
    }
    // The output, one column past the farthest card.
    std::int32_t farthest = 0;
    for (const BoardNode& node : board.nodes) {
        farthest = std::max(farthest, node.cell.x);
    }
    board.nodes.back().cell = {.x = farthest + 1, .y = 0};

    board.low = board.high = board.nodes.front().cell;
    for (const BoardNode& node : board.nodes) {
        board.low = {.x = std::min(board.low.x, node.cell.x),
                     .y = std::min(board.low.y, node.cell.y)};
        board.high = {.x = std::max(board.high.x, node.cell.x),
                      .y = std::max(board.high.y, node.cell.y)};
    }

    // The widths of the cables, and the rows they run along.
    const std::vector<audio::BlockWidth> widths = audio::rigWidths(rig, stereoIn);
    for (BoardCable& each : board.cables) {
        each.stereo = each.from == 0 ? stereoIn : widths[each.from - 1].twoSidesOut;
        each.summed = each.stereo && each.to <= blocks && widths[each.to - 1].summed;
        each.runRow = runRowOf(board, each);
    }

    gather(board.fromStart_, board.fromLinks_, board.cables, board.nodes.size(), true);
    gather(board.toStart_, board.toLinks_, board.cables, board.nodes.size(), false);
    findNeighbours(board);
    return board;
}

} // namespace ghostnote::app
