// SPDX-License-Identifier: AGPL-3.0-or-later
// What the piano roll shows and what of it is folded (ADR-0487), kept with the
// lanes as the words of `LowerLanes.rollOptions`: only what is not as it first
// is, "view=strings hand=0 slim=map".
import QtQuick
import Ghostnote.App

QtObject {
    id: root

    property LowerLanes lanes: null

    readonly property var words: {
        const told = {};
        for (const word of (lanes?.rollOptions ?? "").split(" ")) {
            const eq = word.indexOf("=");
            if (eq > 0)
                told[word.slice(0, eq)] = word.slice(eq + 1);
        }
        return told;
    }

    /// The aids of a fretted instrument, and its notes by strings, not by keys.
    readonly property bool guitar: words.guitar !== "0"
    readonly property bool strings: words.view === "strings"
    readonly property bool lines: words.lines !== "0"
    readonly property bool names: words.names !== "0"
    readonly property bool others: words.others !== "0"
    readonly property bool sections: words.sections !== "0"
    readonly property bool chords: words.chords !== "0"
    readonly property bool hand: words.hand !== "0"
    readonly property bool technique: words.technique !== "0"
    readonly property bool byString: words.colour === "string"
    /// The parts folded to a line: lanes by their id, "keys", "guide", "map".
    readonly property var slim: (words.slim ?? "volume+map").split("+").filter(name => name.length > 0)

    /// Changes `key`; `first` is what it is when nothing is told.
    function put(key: string, value: string, first: string) {
        if (!lanes)
            return;
        const told = Object.assign({}, words);
        if (value === first)
            delete told[key];
        else
            told[key] = value;
        lanes.rollOptions = Object.keys(told).map(name => name + "=" + told[name]).join(" ");
    }
    function show(key: string, on: bool) {
        put(key, on ? "1" : "0", "1");
    }
    function isSlim(part: string): bool {
        return slim.includes(part);
    }
    function fold(part: string, on: bool) {
        if (isSlim(part) !== on)
            put("slim", (on ? slim.concat(part) : slim.filter(name => name !== part)).join("+"), "volume+map");
    }
}
