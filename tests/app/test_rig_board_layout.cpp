// SPDX-License-Identifier: AGPL-3.0-or-later
// How the Rig tab's board lays a rig out and draws its cables (ADR-0441,
// section 6): the cells, the routes, what lies under a point, the keyboard's
// neighbours, the running order for a screen reader and the cables' vertices.
// Pure functions of the app's view library: no window.
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include "rig_board_geometry.hpp"
#include "rig_board_layout.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace {

namespace app = ghostnote::app;
namespace core = ghostnote::core;
using app::BoardCable;
using app::BoardMetrics;
using app::BoardPoint;
using app::BoardVertex;
using app::CableLook;
using app::CableRoute;
using app::RigBoard;
using app::rigBoardLayout;
using core::BoardCell;
using core::Effect;
using core::EffectKind;
using core::Rig;
using core::RigBlock;
using core::RigBlockId;
using core::RigCable;

RigBlock blockOf(RigBlockId id, EffectKind kind, std::vector<RigCable> from = {}) {
    return RigBlock{.id = id, .effect = Effect::of(kind), .from = std::move(from)};
}

RigCable port(RigBlockId from, std::uint8_t out, std::uint8_t into) {
    RigCable cable = RigCable::ofBlock(from);
    cable.fromPort = out;
    cable.toPort = into;
    return cable;
}

// Sizes of a test board: a card 100 by 40 in cells 140 by 60, 10 from the corner.
BoardMetrics metrics() {
    return {.cardWidth = 100.0f,
            .cardHeight = 40.0f,
            .columnPitch = 140.0f,
            .rowPitch = 60.0f,
            .margin = 10.0f,
            .pinRadius = 6.0f};
}

// A float compared to within a hair, without promoting it to double.
Catch::Approx nearly(float value) {
    return Catch::Approx(static_cast<double>(value));
}

CableLook look() {
    return {.mono = {.r = 200, .g = 100, .b = 50, .a = 255},
            .stereo = {.r = 10, .g = 220, .b = 30, .a = 255},
            .lit = {.r = 250, .g = 250, .b = 0, .a = 255},
            .thickness = 2.0f,
            .feather = 1.0f,
            .stereoGap = 4.0f,
            .taper = 10.0f};
}

std::vector<std::size_t> listOf(std::span<const std::size_t> nodes) {
    return {nodes.begin(), nodes.end()};
}

// A pedal, a split into a delay and a chorus, a mix, the amp and a cabinet.
Rig pathsRig() {
    return Rig{.id = 1,
               .name = "Paths",
               .blocks = {blockOf(1, EffectKind::Overdrive), blockOf(2, EffectKind::Split),
                          blockOf(3, EffectKind::Delay, {port(2, 0, 0)}),
                          blockOf(4, EffectKind::Chorus, {port(2, 1, 0)}),
                          blockOf(5, EffectKind::Mix, {port(3, 0, 0), port(4, 0, 1)}),
                          blockOf(6, EffectKind::Amp), blockOf(7, EffectKind::Cabinet)},
               .nextBlock = 8};
}

// Two splits, one inside the first path of the other: block ids 1 to 7.
//   1 split, 2 split (path A), 3 and 4 its paths, 5 its mix, 6 path B, 7 the mix.
Rig nestedRig() {
    return Rig{.id = 1,
               .name = "Nested",
               .blocks = {blockOf(1, EffectKind::Split),
                          blockOf(2, EffectKind::Split, {port(1, 0, 0)}),
                          blockOf(3, EffectKind::Delay, {port(2, 0, 0)}),
                          blockOf(4, EffectKind::Chorus, {port(2, 1, 0)}),
                          blockOf(5, EffectKind::Mix, {port(3, 0, 0), port(4, 0, 1)}),
                          blockOf(6, EffectKind::Reverb, {port(1, 1, 0)}),
                          blockOf(7, EffectKind::Mix, {port(5, 0, 0), port(6, 0, 1)})},
               .nextBlock = 8};
}

// A deterministic builder of valid rigs: stretches of blocks, with splits into
// two paths that meet in a mix, nested up to four paths and 24 blocks.
struct Builder {
    Rig rig{.id = 1, .name = "Random", .nextBlock = 1};
    std::uint64_t seed = 1;
    std::size_t pending = 0; // mixes still to be added

    std::uint32_t next() {
        seed = (seed * 6364136223846793005ULL) + 1442695040888963407ULL;
        return static_cast<std::uint32_t>(seed >> 33);
    }
    RigBlockId add(EffectKind kind, std::vector<RigCable> from) {
        const RigBlockId id = rig.nextBlock++;
        rig.blocks.push_back(blockOf(id, kind, std::move(from)));
        return id;
    }
    [[nodiscard]] bool room(std::size_t more) const {
        return rig.blocks.size() + pending + more <= core::kMaxRigBlocks;
    }

    RigCable stretch(RigCable in, int depth, bool greedy) {
        static constexpr std::array kinds{EffectKind::Overdrive, EffectKind::Delay,
                                          EffectKind::Chorus,    EffectKind::Reverb,
                                          EffectKind::Phaser,    EffectKind::Cabinet};
        const std::uint32_t chain = greedy ? 1 : next() % 3;
        for (std::uint32_t i = 0; i < chain && room(1); ++i) {
            in = RigCable::ofBlock(add(kinds[next() % kinds.size()], {in}));
        }
        if (depth < 2 && room(2) && (greedy || next() % 2 == 0)) {
            const RigBlockId split = add(EffectKind::Split, {in});
            ++pending;
            RigCable a = port(split, 0, 0);
            RigCable b = port(split, 1, 0);
            a = stretch(a, depth + 1, greedy);
            b = stretch(b, depth + 1, greedy);
            --pending;
            a.toPort = 0;
            b.toPort = 1;
            in = RigCable::ofBlock(add(EffectKind::Mix, {a, b}));
        }
        return in;
    }
};

Rig randomRig(std::uint64_t seed, bool greedy = false) {
    Builder builder;
    builder.seed = seed;
    RigCable tail = RigCable::ofInput();
    while (builder.room(1) && (builder.rig.blocks.empty() || greedy || builder.next() % 3 != 0)) {
        const std::size_t before = builder.rig.blocks.size();
        tail = builder.stretch(tail, 0, greedy);
        if (builder.rig.blocks.size() == before) {
            break;
        }
    }
    return builder.rig;
}

void checkUniqueCells(const RigBoard& board) {
    for (std::size_t a = 0; a < board.nodes.size(); ++a) {
        for (std::size_t b = a + 1; b < board.nodes.size(); ++b) {
            REQUIRE_FALSE(board.nodes[a].cell == board.nodes[b].cell);
        }
    }
}

// The invariants of any board, moved blocks or not.
void checkLinks(const RigBoard& board) {
    for (std::size_t node = 0; node < board.nodes.size(); ++node) {
        for (const std::size_t source : board.sourcesOf(node)) {
            CHECK(std::ranges::any_of(board.cables, [&](const BoardCable& cable) {
                return cable.from == source && cable.to == node;
            }));
        }
        for (const std::size_t target : board.targetsOf(node)) {
            CHECK(std::ranges::any_of(board.cables, [&](const BoardCable& cable) {
                return cable.to == target && cable.from == node;
            }));
        }
        std::vector<std::size_t> sources = listOf(board.sourcesOf(node));
        std::ranges::sort(sources);
        CHECK(std::ranges::adjacent_find(sources) == sources.end());
        const app::BoardNeighbours& around = board.neighbours[node];
        if (around.left) {
            CHECK(std::ranges::count(board.sourcesOf(node), *around.left) == 1);
        }
        if (around.right) {
            CHECK(std::ranges::count(board.targetsOf(node), *around.right) == 1);
        }
        if (around.up) {
            CHECK(board.nodes[*around.up].cell.y < board.nodes[node].cell.y);
        }
        if (around.down) {
            CHECK(board.nodes[*around.down].cell.y > board.nodes[node].cell.y);
        }
    }
}

// The invariants of the board of a valid rig whose blocks nobody moved.
void checkBoard(const Rig& rig, const RigBoard& board) {
    const std::size_t blocks = rig.blocks.size();
    REQUIRE(board.nodes.size() == blocks + 2);
    CHECK(board.blocks() == blocks);
    CHECK(board.nodes.front().cell == BoardCell{});
    CHECK(board.nodes.front().role == app::BoardRole::Input);
    CHECK(board.nodes.back().role == app::BoardRole::Output);
    checkUniqueCells(board);

    // The cables are the rig's, then one into the output.
    std::size_t cables = 1;
    for (std::size_t b = 0; b < blocks; ++b) {
        cables += core::cablesInto(rig, b).size();
    }
    CHECK(board.cables.size() == cables);
    // A block's column is the longest way to it from the input.
    std::int32_t farthest = 0;
    for (std::size_t node = 1; node <= blocks; ++node) {
        std::int32_t column = 1;
        for (const BoardCable& cable : board.cables) {
            if (cable.to == node) {
                REQUIRE(cable.from < node);
                column = std::max(column, board.nodes[cable.from].cell.x + 1);
            }
        }
        CHECK(board.nodes[node].cell.x == column);
        CHECK(board.nodes[node].cell.y >= 0);
        farthest = std::max(farthest, column);
    }
    CHECK(board.nodes.back().cell == BoardCell{.x = farthest + 1, .y = 0});
    // The first path stays straight.
    if (blocks > 0) {
        CHECK(board.nodes[1].cell.y == 0);
    }
    // Every cable runs forward, and along a row no card stands on.
    for (const BoardCable& cable : board.cables) {
        const BoardCell from = board.nodes[cable.from].cell;
        const BoardCell to = board.nodes[cable.to].cell;
        CHECK(to.x > from.x);
        CHECK_FALSE(board.rowBlocked(cable.runRow, from.x, to.x));
    }
    checkLinks(board);
    // The same rig, the same board.
    const RigBoard again = rigBoardLayout(rig);
    REQUIRE(again.nodes.size() == board.nodes.size());
    for (std::size_t node = 0; node < board.nodes.size(); ++node) {
        CHECK(again.nodes[node].cell == board.nodes[node].cell);
        CHECK(again.neighbours[node] == board.neighbours[node]);
    }
    for (std::size_t c = 0; c < board.cables.size(); ++c) {
        CHECK(again.cables[c].runRow == board.cables[c].runRow);
    }
}

// How many vertices the cables take, as writeCableVertices() writes them.
std::size_t expectedVertices(std::span<const CableRoute> routes, const CableLook& drawn) {
    std::size_t total = 0;
    std::size_t lines = 0;
    for (const CableRoute& route : routes) {
        std::array<BoardPoint, app::kMaxRoutePoints> points;
        std::size_t n = app::routePoints(route, points);
        if (route.stereo && route.summed && drawn.taper > 0.0f) {
            ++n;
        }
        const std::size_t count = route.stereo ? 2 : 1;
        total += count * ((6 * n) + 4);
        lines += count;
    }
    return lines == 0 ? 0 : total + (2 * (lines - 1));
}

} // namespace

TEST_CASE("rig board: every built-in rig is laid out in a row", "[app][rig]") {
    for (const auto& builtin : core::builtinRigs()) {
        INFO(builtin.name);
        Rig rig = builtin.rig;
        rig.id = 1;
        const RigBoard board = rigBoardLayout(rig);
        checkBoard(rig, board);
        if (core::inARow(rig)) {
            for (std::size_t node = 0; node < board.nodes.size(); ++node) {
                CHECK(board.nodes[node].cell ==
                      BoardCell{.x = static_cast<std::int32_t>(node), .y = 0});
            }
            CHECK(board.high.y == 0);
            // The cables of a row: one fewer than the cards.
            CHECK(board.cables.size() == board.nodes.size() - 1);
        }
    }
}

TEST_CASE("rig board: a rig with no block has its two ends and one cable", "[app][rig]") {
    const RigBoard board = rigBoardLayout(Rig{.id = 1, .name = "Empty"}, false);
    REQUIRE(board.nodes.size() == 2);
    CHECK(board.nodes[0].cell == BoardCell{.x = 0, .y = 0});
    CHECK(board.nodes[1].cell == BoardCell{.x = 1, .y = 0});
    REQUIRE(board.cables.size() == 1);
    CHECK(board.cables[0].from == 0);
    CHECK(board.cables[0].to == 1);
    CHECK_FALSE(board.cables[0].stereo);
    CHECK(board.runningOrder().empty());
    CHECK(board.output() == 1);
    CHECK(board.neighbours[0].right == 1);
}

TEST_CASE("rig board: parallel paths take rows, the first path stays straight", "[app][rig]") {
    const Rig rig = pathsRig();
    const RigBoard board = rigBoardLayout(rig);
    checkBoard(rig, board);
    const auto at = [&](std::size_t block) {
        return board.nodes[block + 1].cell;
    };
    CHECK(at(0) == BoardCell{.x = 1, .y = 0}); // pedal
    CHECK(at(1) == BoardCell{.x = 2, .y = 0}); // split
    CHECK(at(2) == BoardCell{.x = 3, .y = 0}); // delay: the split's first output
    CHECK(at(3) == BoardCell{.x = 3, .y = 1}); // chorus: its second, a new path
    CHECK(at(4) == BoardCell{.x = 4, .y = 0}); // the mix goes back to the first path
    CHECK(at(5) == BoardCell{.x = 5, .y = 0});
    CHECK(at(6) == BoardCell{.x = 6, .y = 0});
    CHECK(board.nodes.back().cell == BoardCell{.x = 7, .y = 0});
    CHECK(board.nodes[2].outputs == 2);
    CHECK(board.nodes[5].inputs == core::blockInputs(EffectKind::Mix));
    CHECK(board.low == BoardCell{});
    CHECK(board.high == BoardCell{.x = 7, .y = 1});
    for (const auto& node : board.nodes) {
        CHECK_FALSE(node.moved);
    }
}

TEST_CASE("rig board: nested paths take rows of their own and cables go round cards",
          "[app][rig]") {
    const Rig rig = nestedRig();
    REQUIRE_NOTHROW(core::checkRig(rig));
    const RigBoard board = rigBoardLayout(rig);
    checkBoard(rig, board);
    const auto at = [&](std::size_t block) {
        return board.nodes[block + 1].cell;
    };
    CHECK(at(0) == BoardCell{.x = 1, .y = 0}); // outer split
    CHECK(at(1) == BoardCell{.x = 2, .y = 0}); // inner split
    CHECK(at(2) == BoardCell{.x = 3, .y = 0});
    CHECK(at(3) == BoardCell{.x = 3, .y = 1});
    CHECK(at(4) == BoardCell{.x = 4, .y = 0}); // inner mix
    CHECK(at(5) == BoardCell{.x = 2, .y = 1}); // the outer split's other path
    CHECK(at(6) == BoardCell{.x = 5, .y = 0}); // outer mix
    // The reverb's cable into the outer mix crosses columns 3 and 4: row 1
    // holds the chorus, row 0 the delay and the inner mix, so it runs on row 2.
    const BoardCable* longest = nullptr;
    for (const BoardCable& cable : board.cables) {
        if (cable.from == 6 && cable.to == 7) {
            longest = &cable;
        }
    }
    REQUIRE(longest != nullptr);
    CHECK(longest->runRow == 2);

    // The keyboard: Right follows the cables to the nearest row, Left comes back,
    // Up and Down change path to the nearest row and then the nearest column.
    const std::size_t outer = 1;
    const std::size_t inner = 2;
    const std::size_t delay = 3;
    const std::size_t chorus = 4;
    const std::size_t innerMix = 5;
    const std::size_t reverb = 6;
    const std::size_t outerMix = 7;
    CHECK(board.neighbours[outer].right == inner);
    CHECK(board.neighbours[outerMix].left == innerMix);
    CHECK(board.neighbours[delay].down == chorus);
    CHECK(board.neighbours[chorus].up == delay);
    CHECK(board.neighbours[delay].up == std::nullopt);
    CHECK(board.neighbours[reverb].up == inner);
    CHECK(board.neighbours[reverb].right == outerMix);
    CHECK(board.neighbours[board.input()].left == std::nullopt);
    CHECK(board.neighbours[board.input()].up == std::nullopt);

    // For a screen reader: "Delay, 3 of 7, from the inner split, to the inner mix".
    const std::vector<app::ReaderEntry> order = board.runningOrder();
    REQUIRE(order.size() == 7);
    CHECK(order[2].node == delay);
    CHECK(order[2].place == 3);
    CHECK(order[2].of == 7);
    CHECK(listOf(order[2].from) == std::vector<std::size_t>{inner});
    CHECK(listOf(order[2].to) == std::vector<std::size_t>{innerMix});
    // The outer mix takes two paths; the last block gives to the output.
    CHECK(listOf(order[6].from) == std::vector<std::size_t>{innerMix, reverb});
    CHECK(listOf(order[6].to) == std::vector<std::size_t>{board.output()});
}

TEST_CASE("rig board: blocks the player moved keep their cells and the others make room",
          "[app][rig]") {
    const auto row = [](std::optional<BoardCell> first, std::optional<BoardCell> second,
                        std::optional<BoardCell> third) {
        Rig rig{.id = 1,
                .name = "Row",
                .blocks = {blockOf(1, EffectKind::Gate), blockOf(2, EffectKind::Overdrive),
                           blockOf(3, EffectKind::Delay)},
                .nextBlock = 4};
        rig.blocks[0].at = first;
        rig.blocks[1].at = second;
        rig.blocks[2].at = third;
        return rig;
    };
    SECTION("a moved block keeps its cell, what follows it does not follow") {
        const Rig rig = row({}, BoardCell{.x = 5, .y = 3}, {});
        const RigBoard board = rigBoardLayout(rig);
        checkUniqueCells(board);
        checkLinks(board);
        CHECK(board.nodes[2].cell == BoardCell{.x = 5, .y = 3});
        CHECK(board.nodes[2].moved);
        CHECK(board.nodes[3].cell == BoardCell{.x = 3, .y = 0});
        CHECK_FALSE(board.nodes[3].moved);
        CHECK(board.nodes.back().cell == BoardCell{.x = 6, .y = 0});
        CHECK(board.high == BoardCell{.x = 6, .y = 3});
    }
    SECTION("a moved block that holds another's natural cell makes it step down") {
        const Rig rig = row(BoardCell{.x = 2, .y = 0}, {}, {});
        const RigBoard board = rigBoardLayout(rig);
        CHECK(board.nodes[1].cell == BoardCell{.x = 2, .y = 0});
        CHECK(board.nodes[1].moved);
        CHECK(board.nodes[2].cell == BoardCell{.x = 2, .y = 1}); // it made room
        CHECK(board.nodes[3].cell == BoardCell{.x = 3, .y = 1}); // and the next follows it
        checkUniqueCells(board);
    }
    SECTION("two blocks moved to one cell: the earlier keeps it") {
        const Rig rig = row(BoardCell{.x = 4, .y = 4}, BoardCell{.x = 4, .y = 4}, {});
        const RigBoard board = rigBoardLayout(rig);
        CHECK(board.nodes[1].cell == BoardCell{.x = 4, .y = 4});
        CHECK(board.nodes[1].moved);
        CHECK_FALSE(board.nodes[2].moved);
        CHECK(board.nodes[2].cell == BoardCell{.x = 2, .y = 0});
        checkUniqueCells(board);
    }
    SECTION("the input's cell is not for a block") {
        const Rig rig = row(BoardCell{.x = 0, .y = 0}, {}, {});
        const RigBoard board = rigBoardLayout(rig);
        CHECK_FALSE(board.nodes[1].moved);
        CHECK(board.nodes[1].cell == BoardCell{.x = 1, .y = 0});
    }
    SECTION("cells left of the input and above the board") {
        const Rig rig = row(BoardCell{.x = -3, .y = -2}, {}, {});
        const RigBoard board = rigBoardLayout(rig);
        CHECK(board.nodes[1].cell == BoardCell{.x = -3, .y = -2});
        CHECK(board.low == BoardCell{.x = -3, .y = -2});
        // The pixels count from the lowest cell.
        const BoardMetrics m = metrics();
        CHECK(app::cardRect(board, m, 1).x == nearly(m.margin));
        CHECK(app::cardRect(board, m, 0).x == nearly(m.margin + (3 * 140.0f)));
        CHECK(app::cellAt(board, m, {.x = m.margin + 3.0f, .y = m.margin + 3.0f}) ==
              BoardCell{.x = -3, .y = -2});
    }
}

TEST_CASE("rig board: any valid rig, nested and crossing paths included", "[app][rig]") {
    for (std::uint64_t seed = 1; seed <= 300; ++seed) {
        INFO("seed " << seed);
        const Rig rig = randomRig(seed, seed % 5 == 0);
        REQUIRE_NOTHROW(core::checkRig(rig));
        checkBoard(rig, rigBoardLayout(rig, seed % 2 == 0));
    }
}

TEST_CASE("rig board: the largest rig the model allows", "[app][rig]") {
    const Rig rig = randomRig(7, true);
    REQUIRE_NOTHROW(core::checkRig(rig));
    CHECK(rig.blocks.size() >= 20);
    CHECK(core::rigPaths(rig) >= 3);
    checkBoard(rig, rigBoardLayout(rig));

    // A chain of 24 blocks, every one moved to the same cell.
    Rig chain{.id = 1, .name = "Chain", .nextBlock = 1};
    for (std::size_t i = 0; i < core::kMaxRigBlocks; ++i) {
        chain.blocks.push_back(blockOf(chain.nextBlock++, EffectKind::Overdrive));
        chain.blocks.back().at = BoardCell{.x = 1, .y = 1};
    }
    REQUIRE_NOTHROW(core::checkRig(chain));
    const RigBoard packed = rigBoardLayout(chain);
    CHECK(packed.nodes[1].moved);
    checkUniqueCells(packed);
    checkLinks(packed);
}

TEST_CASE("rig board: cables are as wide as the sound they carry", "[app][rig]") {
    // A delay makes two sides of one; an overdrive runs in mono, so the two
    // sides are summed before it, which the board marks.
    const Rig rig{.id = 1,
                  .name = "Narrow",
                  .blocks = {blockOf(1, EffectKind::Delay), blockOf(2, EffectKind::Overdrive)},
                  .nextBlock = 3};
    const RigBoard mono = rigBoardLayout(rig, false);
    REQUIRE(mono.cables.size() == 3);
    CHECK_FALSE(mono.cables[0].stereo);
    CHECK(mono.cables[1].stereo);
    CHECK(mono.cables[1].summed);
    CHECK_FALSE(mono.cables[2].stereo);
    const RigBoard stereo = rigBoardLayout(rig, true);
    CHECK(stereo.cables[0].stereo);
    CHECK_FALSE(stereo.cables[0].summed); // the delay runs at the width it gets
    CHECK(stereo.cables[1].summed);

    // Its route marks the place, a taper before the block it narrows into.
    std::vector<CableRoute> routes;
    app::routeCables(mono, metrics(), routes);
    REQUIRE(routes.size() == 3);
    CHECK_FALSE(app::cableMark(routes[0], 10.0f).has_value());
    const std::optional<BoardPoint> mark = app::cableMark(routes[1], 10.0f);
    REQUIRE(mark.has_value());
    CHECK(routes[1].to.x - mark->x == nearly(10.0f).margin(0.5));
    CHECK(mark->y == nearly(routes[1].to.y).margin(0.5));
}

TEST_CASE("rig board: pins, cards and routes stand where the metrics say", "[app][rig]") {
    const Rig rig = pathsRig();
    const RigBoard board = rigBoardLayout(rig);
    const BoardMetrics m = metrics();
    // The input at the corner: its output pin on its right edge, level with its middle.
    const BoardPoint inputOut = app::outputPin(board, m, board.input(), 0);
    CHECK(inputOut.x == nearly(110.0f));
    CHECK(inputOut.y == nearly(30.0f));
    // A split's two outputs share the card's height in thirds; a mix's four
    // inputs in fifths.
    const std::size_t split = 2;
    CHECK(app::outputPin(board, m, split, 0).y == nearly(10.0f + (40.0f / 3.0f)));
    CHECK(app::outputPin(board, m, split, 1).y == nearly(10.0f + (80.0f / 3.0f)));
    const std::size_t mix = 5;
    CHECK(app::inputPin(board, m, mix, 1).y == nearly(10.0f + 16.0f));
    CHECK(app::inputPin(board, m, mix, 0).x == nearly(10.0f + (4 * 140.0f)));
    const BoardPoint size = app::boardSize(board, m);
    CHECK(size.x == nearly(20.0f + (7 * 140.0f) + 100.0f));
    CHECK(size.y == nearly(20.0f + 60.0f + 40.0f));

    std::vector<CableRoute> routes;
    app::routeCables(board, m, routes);
    REQUIRE(routes.size() == board.cables.size());
    for (std::size_t c = 0; c < routes.size(); ++c) {
        const BoardCable& cable = board.cables[c];
        CHECK(routes[c].from == app::outputPin(board, m, cable.from, cable.fromPort));
        CHECK(routes[c].to == app::inputPin(board, m, cable.to, cable.toPort));
        std::array<BoardPoint, app::kMaxRoutePoints> points;
        const std::size_t n = app::routePoints(routes[c], points);
        REQUIRE(n >= 2);
        CHECK(points[0] == routes[c].from);
        CHECK(points[n - 1] == routes[c].to);
        for (std::size_t i = 1; i < n; ++i) {
            CHECK(std::isfinite(points[i].x));
            CHECK(std::isfinite(points[i].y));
        }
    }
    // A level cable is a straight line of two points; one that changes row bends.
    std::array<BoardPoint, app::kMaxRoutePoints> points;
    CHECK(app::routePoints(routes[0], points) == 2);
    std::size_t bends = 0;
    for (const CableRoute& route : routes) {
        if (app::routePoints(route, points) > 3) {
            ++bends;
        }
    }
    CHECK(bends >= 2); // out of the split and into the mix
}

TEST_CASE("rig board: what lies under a point", "[app][rig]") {
    const Rig rig = pathsRig();
    const RigBoard board = rigBoardLayout(rig);
    const BoardMetrics m = metrics();
    std::vector<CableRoute> routes;
    app::routeCables(board, m, routes);

    SECTION("pins first, then cards, then cables") {
        auto hit = app::boardHit(board, m, routes, {.x = 112.0f, .y = 31.0f}, 4.0f);
        CHECK(hit.kind == app::BoardHitKind::OutputPin);
        CHECK(hit.node == board.input());
        CHECK(hit.port == 0);
        hit = app::boardHit(board, m, routes, {.x = 150.0f, .y = 30.0f}, 4.0f);
        CHECK(hit.kind == app::BoardHitKind::InputPin);
        CHECK(hit.node == 1);
        hit = app::boardHit(board, m, routes, {.x = 200.0f, .y = 30.0f}, 4.0f);
        CHECK(hit.kind == app::BoardHitKind::Block);
        CHECK(hit.node == 1);
        hit = app::boardHit(board, m, routes, {.x = 130.0f, .y = 32.0f}, 4.0f);
        CHECK(hit.kind == app::BoardHitKind::Cable);
        CHECK(hit.cable == 0);
        CHECK(hit.distance == nearly(2.0f));
        CHECK(hit.at.y == nearly(30.0f));
        hit = app::boardHit(board, m, routes, {.x = 130.0f, .y = 300.0f}, 4.0f);
        CHECK(hit.kind == app::BoardHitKind::Nothing);
        // Beyond the reach it is nothing, within it a cable.
        hit = app::boardHit(board, m, routes, {.x = 130.0f, .y = 36.0f}, 4.0f);
        CHECK(hit.kind == app::BoardHitKind::Nothing);
        hit = app::boardHit(board, m, routes, {.x = 130.0f, .y = 36.0f}, 8.0f);
        CHECK(hit.kind == app::BoardHitKind::Cable);
        // The split's second output pin is on the split.
        const BoardPoint second = app::outputPin(board, m, 2, 1);
        hit = app::boardHit(board, m, routes, second, 4.0f);
        CHECK(hit.kind == app::BoardHitKind::OutputPin);
        CHECK(hit.node == 2);
        CHECK(hit.port == 1);
    }

    SECTION("the nearest of several cables within a distance") {
        // Out of the split, one cable stays level and the other bends down.
        const BoardPoint from = app::outputPin(board, m, 2, 0);
        const BoardPoint to = app::inputPin(board, m, 3, 0);
        const BoardPoint middle{.x = 0.5f * (from.x + to.x), .y = 0.5f * (from.y + to.y)};
        const auto nearest = app::nearestCable(routes, middle, 3.0f);
        REQUIRE(nearest.has_value());
        CHECK(nearest->distance <= 3.0f);
        CHECK(board.cables[nearest->cable].from == 2);
        CHECK_FALSE(app::nearestCable(routes, {.x = 5.0f, .y = 400.0f}, 3.0f).has_value());
        CHECK_FALSE(app::nearestCable({}, middle, 3.0f).has_value());
        // Every cable is found at a point of its own line.
        for (const CableRoute& route : routes) {
            std::array<BoardPoint, app::kMaxRoutePoints> points;
            REQUIRE(app::routePoints(route, points) >= 2);
            const BoardPoint at{.x = 0.5f * (points[0].x + points[1].x),
                                .y = 0.5f * (points[0].y + points[1].y)};
            const auto found = app::nearestCable(routes, at, 1.0f);
            REQUIRE(found.has_value());
            CHECK(found->distance < 0.01f);
        }
    }

    SECTION("where a block dropped would go") {
        // On the first cable: in front of the pedal, at the list's start.
        auto place = app::dropPlace(board, m, routes, {.x = 130.0f, .y = 31.0f}, 4.0f);
        REQUIRE(place.has_value());
        CHECK(place->cable == 0);
        CHECK(place->position == 0);
        CHECK_FALSE(place->onCard);
        CHECK(place->cell == BoardCell{.x = 0, .y = 0});
        CHECK(place->at.y == nearly(30.0f));
        // On a card: after it, into the cable that leaves it.
        place = app::dropPlace(board, m, routes, {.x = 300.0f, .y = 30.0f}, 4.0f);
        REQUIRE(place.has_value());
        CHECK(place->onCard);
        CHECK(board.cables[place->cable].from == 2); // the split: node 2 at column 2
        CHECK(place->position == board.cables[place->cable].to - 1);
        CHECK(place->cell == BoardCell{.x = 3, .y = 0});
        // On the output: into the cable that goes into it, at the end of the list.
        const BoardPoint outputCard{.x = app::cardRect(board, m, board.output()).x + 50.0f,
                                    .y = 30.0f};
        place = app::dropPlace(board, m, routes, outputCard, 4.0f);
        REQUIRE(place.has_value());
        CHECK(place->cable == board.cables.size() - 1);
        CHECK(place->position == board.blocks());
        // On nothing: nowhere.
        CHECK_FALSE(app::dropPlace(board, m, routes, {.x = 5.0f, .y = 500.0f}, 4.0f).has_value());
    }
}

TEST_CASE("rig board: every cable of every built-in rig is found under its own line",
          "[app][rig]") {
    for (const auto& builtin : core::builtinRigs()) {
        INFO(builtin.name);
        Rig rig = builtin.rig;
        rig.id = 1;
        const RigBoard board = rigBoardLayout(rig);
        std::vector<CableRoute> routes;
        app::routeCables(board, metrics(), routes);
        for (const CableRoute& route : routes) {
            std::array<BoardPoint, app::kMaxRoutePoints> points;
            const std::size_t n = app::routePoints(route, points);
            REQUIRE(n >= 2);
            const BoardPoint at{.x = 0.5f * (points[n - 2].x + points[n - 1].x),
                                .y = 0.5f * (points[n - 2].y + points[n - 1].y)};
            const auto found = app::nearestCable(routes, at, 0.5f);
            REQUIRE(found.has_value());
            CHECK(found->distance < 0.01f);
        }
    }
}

TEST_CASE("rig board: the vertices of the cables, one buffer", "[app][rig]") {
    const Rig rig = pathsRig();
    const RigBoard board = rigBoardLayout(rig, false);
    std::vector<CableRoute> routes;
    app::routeCables(board, metrics(), routes);
    const CableLook drawn = look();
    std::vector<BoardVertex> vertices;
    const std::size_t count = app::writeCableVertices(vertices, routes, drawn);
    CHECK(count == vertices.size());
    CHECK(count == expectedVertices(routes, drawn));
    CHECK(count <= app::cableVertexBound(routes));
    CHECK(count > 0);
    for (const BoardVertex& vertex : vertices) {
        CHECK(std::isfinite(vertex.x));
        CHECK(std::isfinite(vertex.y));
    }

    SECTION("a core of the cable's colour inside a feather that fades to nothing") {
        bool faded = false;
        bool solid = false;
        for (const BoardVertex& vertex : vertices) {
            faded = faded || (vertex.a == 0 && vertex.r == 0);
            solid =
                solid || (vertex.a == 255 && vertex.r == 200 && vertex.g == 100 && vertex.b == 50);
        }
        CHECK(faded);
        CHECK(solid);
    }

    SECTION("the sizes and colours are the caller's") {
        CableLook other = drawn;
        other.mono = {.r = 255, .g = 2, .b = 3, .a = 128};
        other.thickness = 6.0f;
        other.feather = 2.0f;
        std::vector<BoardVertex> again;
        app::writeCableVertices(again, routes, other);
        CHECK(again.size() == vertices.size());
        // The first cable is a level mono line at y = 30: its vertices reach
        // half the core and the feather either side.
        float reach = 0.0f;
        bool tinted = false;
        for (std::size_t i = 0; i < 12; ++i) {
            reach = std::max(reach, std::abs(again[i].y - 30.0f));
            tinted = tinted || (again[i].a == 128 && again[i].r == 128);
        }
        CHECK(reach == nearly(5.0f));
        CHECK(tinted); // premultiplied: 255 at an alpha of 128 is 128
    }

    SECTION("a cable that is lit takes the lit colour") {
        std::vector<BoardVertex> lit;
        app::writeCableVertices(lit, routes, drawn, 0);
        CHECK(lit.size() == vertices.size());
        CHECK(std::ranges::any_of(lit,
                                  [](const BoardVertex& v) { return v.r == 250 && v.g == 250; }));
        CHECK_FALSE(std::ranges::any_of(
            vertices, [](const BoardVertex& v) { return v.r == 250 && v.g == 250; }));
    }

    SECTION("a drag changes the vertices and allocates nothing once the buffer has its size") {
        vertices.reserve(app::cableVertexBound(routes) + app::cableVertexBound(routes));
        const BoardVertex* data = vertices.data();
        const std::size_t room = vertices.capacity();
        CableRoute drag = app::routeBetween(app::outputPin(board, metrics(), 1, 0),
                                            {.x = 300.0f, .y = 200.0f}, 40.0f);
        drag.stereo = true;
        std::vector<CableRoute> moving = routes;
        moving.push_back(drag);
        for (int frame = 0; frame < 50; ++frame) {
            moving.back().to = {.x = 300.0f + static_cast<float>(frame * 7),
                                .y = 200.0f - static_cast<float>(frame * 5)};
            app::writeCableVertices(vertices, moving, drawn, moving.size() - 1);
            CHECK(vertices.data() == data);
            CHECK(vertices.capacity() == room);
        }
        CHECK(vertices.size() == expectedVertices(moving, drawn));
    }
}

TEST_CASE("rig board: two lines for a stereo cable, which meet where a sound is narrowed",
          "[app][rig]") {
    const Rig rig{.id = 1,
                  .name = "Narrow",
                  .blocks = {blockOf(1, EffectKind::Delay), blockOf(2, EffectKind::Overdrive)},
                  .nextBlock = 3};
    const RigBoard board = rigBoardLayout(rig, false);
    std::vector<CableRoute> routes;
    app::routeCables(board, metrics(), routes);
    const CableLook drawn = look();
    std::vector<BoardVertex> vertices;
    app::writeCableVertices(vertices, routes, drawn);
    CHECK(vertices.size() == expectedVertices(routes, drawn));
    // A mono cable is 16 vertices (two points: 6 * 2 + 4); the stereo one two
    // lines of three points (the taper's one more) of 22; every join two more.
    CHECK(vertices.size() == 16 + 22 + 22 + 16 + (3 * 2));

    // At the end of the narrowing cable the two lines are one: the core's
    // vertices of both lines lie within half its thickness of the pin.
    const BoardPoint end = routes[1].to;
    std::size_t onThePin = 0;
    for (const BoardVertex& vertex : vertices) {
        if (vertex.g == 220 && vertex.a == 255 && vertex.x > end.x - 0.01f) {
            CHECK(std::abs(vertex.y - end.y) <= 1.001f);
            ++onThePin;
        }
    }
    CHECK(onThePin >= 4);
    // Where the taper begins the lines are the gap apart: their cores reach
    // half the gap and half the thickness either side.
    float high = 0.0f;
    float low = 1e9f;
    for (const BoardVertex& vertex : vertices) {
        if (vertex.g == 220 && vertex.a == 255 && vertex.x < end.x - 9.0f &&
            vertex.x > routes[1].from.x - 0.01f) {
            high = std::max(high, vertex.y);
            low = std::min(low, vertex.y);
        }
    }
    CHECK(high - low == nearly(6.0f).margin(0.01));
}
