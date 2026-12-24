// SPDX-License-Identifier: AGPL-3.0-or-later
// How the console shares its room out (ADR-0484): the same width for every
// column, whether the inspector is open or not, and heights that take in the
// chains before they hide any of them.
#include "console_layout.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <initializer_list>
#include <vector>

namespace {

using ghostnote::app::ConsoleChain;
using ghostnote::app::ConsoleChannel;
using ghostnote::app::ConsoleLayout;
using ghostnote::app::ConsoleRoom;
using ghostnote::app::layOutChain;
using ghostnote::app::layOutConsole;

/// The panel's room with `tracks` tracks of `effects` each, the two returns
/// and the master.
ConsoleRoom room(double width, double height, int tracks, int effects = 3) {
    ConsoleRoom made{.width = width, .height = height};
    made.channels.assign(static_cast<std::size_t>(tracks), ConsoleChannel{.effects = effects});
    made.channels.insert(made.channels.end(), 3, ConsoleChannel{.effects = 1});
    return made;
}

int stacked(const ConsoleLayout& layout) {
    return layout.header + layout.footer + layout.map + layout.effects + layout.sends + layout.mix;
}

} // namespace

TEST_CASE("Console layout: opening the inspector moves no column", "[app][effects]") {
    for (const double width : {940.0, 1232.0, 1500.0, 1900.0}) {
        for (const double height : {260.0, 434.0, 600.0}) {
            for (const int tracks : {1, 6, 24}) {
                CAPTURE(width, height, tracks);
                ConsoleRoom shut = room(width, height, tracks);
                ConsoleRoom open = shut;
                open.inspecting = true;
                CHECK(layOutConsole(shut).column == layOutConsole(open).column);
                CHECK(layOutConsole(open).inspector > 0);
                CHECK(layOutConsole(shut).inspector == 0);
            }
        }
    }
}

TEST_CASE("Console layout: columns keep to their widths at every scale", "[app][effects]") {
    CHECK(layOutConsole(room(1232, 434, 24)).column == 82);
    CHECK(layOutConsole(room(2400, 434, 6)).column == 132);
    ConsoleRoom large = room(2464, 868, 24);
    large.scale = 2.0;
    CHECK(layOutConsole(large).column == 164);
    CHECK(layOutConsole(large).header == 48);
}

TEST_CASE("Console layout: what a column stacks fills its height exactly", "[app][effects]") {
    for (double height = 98; height < 900; height += 7) {
        for (const int effects : {0, 3, 9, 16}) {
            CAPTURE(height, effects);
            const ConsoleLayout layout = layOutConsole(room(1232, height, 8, effects));
            CHECK(stacked(layout) <= static_cast<int>(height));
            CHECK(layout.effects >= 0);
            // Nothing left over but where the fader does not stand.
            if (layout.tall) {
                CHECK(stacked(layout) == static_cast<int>(height));
            }
        }
    }
}

TEST_CASE("Console layout: a low panel puts the name up and the effects as icons",
          "[app][effects]") {
    const ConsoleLayout low = layOutConsole(room(1232, 98, 6));
    CHECK(low.low);
    CHECK(low.icons);
    CHECK(low.footer == 0);
    CHECK_FALSE(low.canInspect);
    const ConsoleLayout medium = layOutConsole(room(1232, 260, 6));
    CHECK_FALSE(medium.low);
    CHECK_FALSE(medium.tall);
    CHECK(medium.canInspect);
    CHECK(medium.inspectorWide);
    const ConsoleLayout high = layOutConsole(room(1232, 430, 6));
    CHECK(high.tall);
    CHECK(high.inspectorFull);
}

TEST_CASE("Console layout: a part that is hidden gives its height to the rest", "[app][effects]") {
    ConsoleRoom bare = room(1232, 430, 6);
    bare.effects = false;
    CHECK(layOutConsole(bare).effects == 0);
    CHECK(stacked(layOutConsole(bare)) == 430);
    bare = room(1232, 430, 6);
    bare.mix = false;
    CHECK(layOutConsole(bare).mix == 0);
    CHECK(stacked(layOutConsole(bare)) == 430);
}

TEST_CASE("Console layout: a map shows only when the tracks do not fit", "[app][effects]") {
    CHECK(layOutConsole(room(1232, 430, 6)).map == 0);
    CHECK(layOutConsole(room(1232, 430, 24)).map > 0);
    ConsoleRoom beside = room(1000, 430, 8);
    CHECK(layOutConsole(beside).map == 0);
    beside.channels[0].beside = true;
    CHECK(layOutConsole(beside).map > 0);
}

TEST_CASE("Console layout: a long chain is tightened, then counted, never cut", "[app][effects]") {
    const ConsoleLayout layout = layOutConsole(room(1232, 430, 8, 3));
    const ConsoleChain few = layOutChain(layout, 1.0, 3, 0, false);
    CHECK(few.more == 0);
    CHECK(few.height == layout.effects);
    const ConsoleChain many = layOutChain(layout, 1.0, 16, 0, false);
    CHECK(many.more > 0);
    CHECK(many.height + many.more == layout.effects);
    CHECK((many.height - 1) % (many.rows.row + many.rows.gap) == 0);
    // Its quick controls take room of their own.
    CHECK(layOutChain(layout, 1.0, 16, 0, true).quick > 0);
}

TEST_CASE("Console layout: icons that do not fit give the last place to a count",
          "[app][effects]") {
    const ConsoleLayout layout = layOutConsole(room(1232, 98, 24, 12));
    REQUIRE(layout.icons);
    const ConsoleChain chain = layOutChain(layout, 1.0, 12, 0, false);
    CHECK(chain.shown < 12);
    CHECK(chain.shown > 0);
    CHECK(layOutChain(layout, 1.0, 2, 0, false).shown == 2);
}
