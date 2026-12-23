// SPDX-License-Identifier: AGPL-3.0-or-later
// How the mixing console shares its room out: the width of its columns, the
// height of what each one stacks, and how much of a chain of effects shows. A
// function of the room and of the longest chains alone, so that every column
// lines up with the next and none moves when the inspector opens.
#pragma once

#include <vector>

namespace ghostnote::app {

/// One column as the layout sees it.
struct ConsoleChannel {
    int effects = 0;     ///< in its chain
    int curves = 0;      ///< of them, equalisers, whose curve may show under them
    bool beside = false; ///< its effects are unfolded beside it
};

/// What there is to lay out, in pixels at `scale` (the interface's, 1 for 100 %).
struct ConsoleRoom {
    double width = 0.0;
    double height = 0.0;
    double scale = 1.0;
    bool effects = true;
    bool sends = true;
    bool mix = true;
    bool inspecting = false;
    int inspectorWidth = 0;                 ///< as dragged; 0 for the one that suits the room
    std::vector<ConsoleChannel> channels{}; ///< tracks, returns and master, as shown
};

/// The heights a column stacks its effects with, in pixels.
struct ConsoleRows {
    int row = 0;
    int gap = 0;
    int curve = 0; ///< an equaliser's, 0 for none
    int plus = 0;  ///< the button that adds an effect
    bool operator==(const ConsoleRows&) const = default;
};

struct ConsoleLayout {
    int column = 0;  ///< a column's width
    int beside = 0;  ///< what its effects take when unfolded beside it
    int header = 0;  ///< hue line and header
    int footer = 0;  ///< the name under a column; 0 when the header has it
    int map = 0;     ///< the map of the tracks, under them; 0 when they all fit
    int effects = 0; ///< the height of the chain of effects
    int sends = 0;
    int mix = 0;         ///< pan, switches and fader; what is left, when `tall`
    bool low = false;    ///< one row of each thing, the name in the header
    bool icons = false;  ///< the effects as icons
    bool tall = false;   ///< the fader stands
    bool roomy = false;  ///< each send has a row of its own
    bool narrow = false; ///< words are cut short
    ConsoleRows rows;
    int inspector = 0;          ///< the inspector's width, 0 while it is shut
    bool canInspect = false;    ///< there is room for it
    bool inspectorFull = false; ///< drawing over the controls, both at ease
    bool inspectorWide = false; ///< drawing beside the controls
    bool operator==(const ConsoleLayout&) const = default;
};

[[nodiscard]] ConsoleLayout layOutConsole(const ConsoleRoom& room);

/// How the chain of one column goes into the height the console gives it.
struct ConsoleChain {
    ConsoleRows rows;
    int height = 0; ///< of the list, whole rows when it scrolls
    int more = 0;   ///< of the button that counts what is out of sight, or 0
    int shown = 0;  ///< effects made: all, unless as icons they do not fit
    int quick = 0;  ///< of the quick controls of the effect that shows them
    bool operator==(const ConsoleChain&) const = default;
};

/// `quick`: one of its effects shows its quick controls.
[[nodiscard]] ConsoleChain layOutChain(const ConsoleLayout& console, double scale, int effects,
                                       int curves, bool quick);

} // namespace ghostnote::app
