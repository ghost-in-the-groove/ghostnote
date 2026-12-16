// SPDX-License-Identifier: AGPL-3.0-or-later
// What the board's layout and cables cost (ADR-0441, section 9): laying a rig
// out and routing its cables, writing the vertices of all the cables, a frame
// of a drag (the same vertices again into the same buffer), and what lies
// under a point, for a rig of 8 blocks and the largest of 24. Hidden from
// CTest, run by `python scripts/ghostnote.py bench -- "[rigview]"`; the
// figures are recorded in docs/performance.md.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include "rig_board_geometry.hpp"
#include "rig_board_layout.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace app = ghostnote::app;
namespace core = ghostnote::core;
using core::Effect;
using core::EffectKind;
using core::Rig;
using core::RigBlock;
using core::RigCable;

RigCable port(core::RigBlockId from, std::uint8_t out, std::uint8_t into) {
    RigCable cable = RigCable::ofBlock(from);
    cable.fromPort = out;
    cable.toPort = into;
    return cable;
}

void add(Rig& rig, EffectKind kind, std::vector<RigCable> from = {}) {
    rig.blocks.push_back(
        RigBlock{.id = rig.nextBlock++, .effect = Effect::of(kind), .from = std::move(from)});
}

// 8 blocks: a gate, a pedal, a split into two paths and their mix, an amp, a cabinet.
Rig smallRig() {
    Rig rig{.id = 1, .name = "Small", .nextBlock = 1};
    add(rig, EffectKind::Gate);
    add(rig, EffectKind::Overdrive);
    add(rig, EffectKind::Split);
    add(rig, EffectKind::Delay, {port(3, 0, 0)});
    add(rig, EffectKind::Chorus, {port(3, 1, 0)});
    add(rig, EffectKind::Mix, {port(4, 0, 0), port(5, 0, 1)});
    add(rig, EffectKind::Amp);
    add(rig, EffectKind::Cabinet);
    return rig;
}

// 24 blocks, four paths: two splits nested in the two paths of a third.
Rig largestRig() {
    Rig rig{.id = 1, .name = "Largest", .nextBlock = 1};
    add(rig, EffectKind::Gate);                                  // 1
    add(rig, EffectKind::Overdrive);                             // 2
    add(rig, EffectKind::Split);                                 // 3
    add(rig, EffectKind::Split, {port(3, 0, 0)});                // 4
    add(rig, EffectKind::Delay, {port(4, 0, 0)});                // 5
    add(rig, EffectKind::Chorus, {port(4, 1, 0)});               // 6
    add(rig, EffectKind::Mix, {port(5, 0, 0), port(6, 0, 1)});   // 7
    add(rig, EffectKind::Reverb);                                // 8
    add(rig, EffectKind::Split, {port(3, 1, 0)});                // 9
    add(rig, EffectKind::Phaser, {port(9, 0, 0)});               // 10
    add(rig, EffectKind::Reverb, {port(9, 1, 0)});               // 11
    add(rig, EffectKind::Mix, {port(10, 0, 0), port(11, 0, 1)}); // 12
    add(rig, EffectKind::Delay);                                 // 13
    add(rig, EffectKind::Mix, {port(8, 0, 0), port(13, 0, 1)});  // 14
    for (const EffectKind kind :
         {EffectKind::Amp, EffectKind::Cabinet, EffectKind::Equalizer, EffectKind::Compressor,
          EffectKind::Delay, EffectKind::Reverb, EffectKind::Utility, EffectKind::Limiter,
          EffectKind::Chorus, EffectKind::Volume}) {
        add(rig, kind); // 15 to 24
    }
    return rig;
}

app::BoardMetrics metrics() {
    return {.cardWidth = 112.0f,
            .cardHeight = 44.0f,
            .columnPitch = 148.0f,
            .rowPitch = 60.0f,
            .margin = 16.0f,
            .pinRadius = 7.0f};
}

app::CableLook look() {
    return {.mono = {.r = 150, .g = 160, .b = 170, .a = 255},
            .stereo = {.r = 150, .g = 160, .b = 170, .a = 255},
            .lit = {.r = 240, .g = 200, .b = 90, .a = 255},
            .thickness = 2.0f,
            .feather = 1.0f,
            .stereoGap = 4.0f,
            .taper = 10.0f};
}

void measure(const char* name, const Rig& rig) {
    REQUIRE_NOTHROW(core::checkRig(rig));
    const app::BoardMetrics m = metrics();
    const app::CableLook drawn = look();
    const app::RigBoard board = app::rigBoardLayout(rig, false);
    std::vector<app::CableRoute> routes;
    app::routeCables(board, m, routes);
    std::vector<app::BoardVertex> vertices;
    vertices.reserve(app::cableVertexBound(routes));
    const std::size_t count = app::writeCableVertices(vertices, routes, drawn);
    std::printf("%s: %zu blocks, %zu cables, %zu vertices (%zu bytes), bound %zu\n", name,
                rig.blocks.size(), board.cables.size(), count, count * sizeof(app::BoardVertex),
                app::cableVertexBound(routes));

    const std::string layout = std::string(name) + ": lay out and route the cables";
    BENCHMARK(layout.c_str()) {
        const app::RigBoard laid = app::rigBoardLayout(rig, false);
        app::routeCables(laid, m, routes);
        return laid.cables.size();
    };
    const std::string write = std::string(name) + ": write the cables' vertices";
    BENCHMARK(write.c_str()) {
        return app::writeCableVertices(vertices, routes, drawn);
    };
    std::vector<app::CableRoute> moving = routes;
    moving.push_back(
        app::routeBetween(app::outputPin(board, m, 1, 0), {.x = 300.0f, .y = 200.0f}, 36.0f));
    const std::string drag = std::string(name) + ": a frame of a drag";
    float x = 300.0f;
    BENCHMARK(drag.c_str()) {
        x += 1.0f;
        moving.back().to = {.x = x, .y = 200.0f};
        return app::writeCableVertices(vertices, moving, drawn, moving.size() - 1);
    };
    // A whole frame of a block dragged in from the bar: the place it would take
    // (the nearest cable), the cable lit and the vertices written again.
    const std::string frame = std::string(name) + ": a frame of a block dragged over the cables";
    float fx = 0.0f;
    BENCHMARK(frame.c_str()) {
        fx += 1.0f;
        const app::BoardPoint at = {.x = 100.0f + fx, .y = 60.0f};
        const std::optional<app::DropPlace> place =
            app::dropPlace(board, m, routes, at, m.rowPitch);
        return app::writeCableVertices(vertices, routes, drawn,
                                       place ? place->cable : routes.size()) +
               (place ? 1U : 0U);
    };
    const std::string hit = std::string(name) + ": what is under a point";
    float y = 0.0f;
    BENCHMARK(hit.c_str()) {
        y += 1.0f;
        return app::boardHit(board, m, routes, {.x = 400.0f, .y = y}, 6.0f).kind;
    };
}

} // namespace

TEST_CASE("Rig board benchmarks", "[!benchmark][app][rigview][.]") {
    measure("8 blocks", smallRig());
    measure("24 blocks", largestRig());
}
