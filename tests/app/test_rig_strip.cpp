// SPDX-License-Identifier: AGPL-3.0-or-later
// How the Rig tab's quick view lays a rig out (ADR-0441, section 3): every
// block of every built-in rig in exactly one card, by where it stands; the
// amp and the cabinet in their sections; a stretch of paths as one entry.
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include "rig_strip.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

using ghostnote::app::RigStrip;
using ghostnote::app::StripEntry;
using ghostnote::app::StripSection;
using ghostnote::app::rigStrip;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Rig;
using ghostnote::core::RigBlock;
using ghostnote::core::RigCable;

RigBlock blockOf(ghostnote::core::RigBlockId id, EffectKind kind, std::vector<RigCable> from = {}) {
    return RigBlock{.id = id, .effect = Effect::of(kind), .from = std::move(from)};
}

RigCable port(ghostnote::core::RigBlockId from, std::uint8_t out, std::uint8_t into) {
    RigCable cable = RigCable::ofBlock(from);
    cable.fromPort = out;
    cable.toPort = into;
    return cable;
}

// The places of every block the strip holds, sorted.
std::vector<std::size_t> placesOf(const RigStrip& strip) {
    std::vector<std::size_t> places;
    for (const auto& entries : strip.sections) {
        for (const StripEntry& entry : entries) {
            if (entry.parallel()) {
                places.insert(places.end(), entry.routers.begin(), entry.routers.end());
                for (const auto& path : entry.paths) {
                    places.insert(places.end(), path.begin(), path.end());
                }
            } else {
                places.push_back(entry.block);
            }
        }
    }
    std::ranges::sort(places);
    return places;
}

std::vector<std::size_t> upTo(std::size_t n) {
    std::vector<std::size_t> places;
    for (std::size_t i = 0; i < n; ++i) {
        places.push_back(i);
    }
    return places;
}

} // namespace

TEST_CASE("rig strip: every built-in rig puts each block in exactly one place", "[app][rig]") {
    for (const auto& builtin : ghostnote::core::builtinRigs()) {
        INFO(builtin.name);
        const Rig& rig = builtin.rig;
        const RigStrip strip = rigStrip(rig);
        CHECK(placesOf(strip) == upTo(rig.blocks.size()));
        CHECK(strip.blocks() == rig.blocks.size());
        // An amp is the rig's own, and a cabinet follows it.
        CHECK(strip.hasAmp);
        CHECK_FALSE(strip.of(StripSection::Amp).empty());
        for (const StripEntry& entry : strip.of(StripSection::Amp)) {
            CHECK_FALSE(entry.parallel());
        }
        for (const StripEntry& entry : strip.of(StripSection::Cabinet)) {
            CHECK(rig.blocks[entry.block].effect.kind == EffectKind::Cabinet);
        }
        for (const StripEntry& entry : strip.of(StripSection::Input)) {
            const EffectKind kind = rig.blocks[entry.block].effect.kind;
            CHECK((kind == EffectKind::Octaver || kind == EffectKind::Whammy ||
                   kind == EffectKind::Gate));
        }
        // A rig in a row shows no stretch of paths, and the places a section
        // holds come one after the other in the rig's order.
        std::vector<std::size_t> order;
        for (const auto& entries : strip.sections) {
            for (const StripEntry& entry : entries) {
                CHECK_FALSE(entry.parallel());
                order.push_back(entry.first());
            }
        }
        CHECK(order == upTo(rig.blocks.size()));
    }
}

TEST_CASE("rig strip: sections by where a block stands", "[app][rig]") {
    // A gate and an octaver at the input, a pedal, the amp, a cabinet, a delay.
    const Rig rig{.id = 1,
                  .name = "Row",
                  .blocks = {blockOf(1, EffectKind::Gate), blockOf(2, EffectKind::Octaver),
                             blockOf(3, EffectKind::Overdrive), blockOf(4, EffectKind::Amp),
                             blockOf(5, EffectKind::Cabinet), blockOf(6, EffectKind::Delay)},
                  .nextBlock = 7};
    const RigStrip strip = rigStrip(rig);
    CHECK(strip.of(StripSection::Input).size() == 2);
    CHECK(strip.of(StripSection::Pedals).size() == 1);
    CHECK(strip.of(StripSection::Amp).size() == 1);
    CHECK(strip.of(StripSection::Cabinet).size() == 1);
    CHECK(strip.of(StripSection::AfterAmp).size() == 1);
    CHECK(strip.of(StripSection::Pedals)[0].block == 2);
    CHECK(strip.of(StripSection::AfterAmp)[0].block == 5);
    CHECK(strip.hasAmp);
    CHECK(strip.hasCabinet);
    // A block added at the end of Pedals goes in front of the amp.
    CHECK(strip.firstFrom(StripSection::Amp) == 3);
    CHECK(strip.firstFrom(StripSection::AfterAmp) == 5);

    // A pedal after the cabinet is "after the amp", whatever its kind; one
    // before the amp is a pedal even when it is a delay.
    const Rig other{.id = 1,
                    .name = "Other",
                    .blocks = {blockOf(1, EffectKind::Delay), blockOf(2, EffectKind::Amp),
                               blockOf(3, EffectKind::Overdrive)},
                    .nextBlock = 4};
    const RigStrip second = rigStrip(other);
    CHECK(second.of(StripSection::Pedals).size() == 1);
    CHECK(second.of(StripSection::Cabinet).empty());
    CHECK_FALSE(second.hasCabinet);
    CHECK(second.of(StripSection::AfterAmp).size() == 1);
}

TEST_CASE("rig strip: a rig with no block, and one with no amp", "[app][rig]") {
    const RigStrip none = rigStrip(Rig{.id = 1, .name = "Empty"});
    CHECK(none.blocks() == 0);
    CHECK_FALSE(none.hasAmp);
    for (const auto& entries : none.sections) {
        CHECK(entries.empty());
    }
    const RigStrip pedals = rigStrip(Rig{.id = 1,
                                         .name = "Pedals",
                                         .blocks = {blockOf(1, EffectKind::Overdrive),
                                                    blockOf(2, EffectKind::Delay)},
                                         .nextBlock = 3});
    CHECK_FALSE(pedals.hasAmp);
    CHECK(pedals.blocks() == 2);
    CHECK(placesOf(pedals) == upTo(2));
}

TEST_CASE("rig strip: a stretch of paths is one entry with its paths and routers", "[app][rig]") {
    // A pedal, then a split into two paths, each through a block, into a mix,
    // then the amp and a cabinet.
    const Rig rig{.id = 1,
                  .name = "Paths",
                  .blocks = {blockOf(1, EffectKind::Overdrive), blockOf(2, EffectKind::Split),
                             blockOf(3, EffectKind::Delay, {port(2, 0, 0)}),
                             blockOf(4, EffectKind::Chorus, {port(2, 1, 0)}),
                             blockOf(5, EffectKind::Mix, {port(3, 0, 0), port(4, 0, 1)}),
                             blockOf(6, EffectKind::Amp), blockOf(7, EffectKind::Cabinet)},
                  .nextBlock = 8};
    const RigStrip strip = rigStrip(rig);
    CHECK(placesOf(strip) == upTo(7));
    CHECK(strip.of(StripSection::Pedals).size() == 2);
    const StripEntry& stretch = strip.of(StripSection::Pedals)[1];
    REQUIRE(stretch.parallel());
    CHECK(stretch.routers == std::vector<std::size_t>{1, 4});
    REQUIRE(stretch.paths.size() == 2);
    CHECK(stretch.paths[0] == std::vector<std::size_t>{2});
    CHECK(stretch.paths[1] == std::vector<std::size_t>{3});
    CHECK(stretch.first() == 1);
    CHECK(strip.of(StripSection::Amp).size() == 1);
    CHECK(strip.of(StripSection::Cabinet).size() == 1);
    // A stretch has no card of its own to put a block before but its first.
    CHECK(strip.placeOf(1)->entry == 1);
    CHECK_FALSE(strip.placeOf(2).has_value());
}
