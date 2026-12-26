// SPDX-License-Identifier: AGPL-3.0-or-later
// What each panel of PanelLayout is called, its icon and the command that
// shows it (ADR-0421): the same on its rail button, in its menus and on its
// window.
pragma Singleton
import QtQuick

QtObject {
    /// The panels that show in the lower panel: their tabs are its tabs.
    readonly property var lowerPanels: ["tracks", "piano-roll", "instrument", "rig", "effects"]

    function title(name: string): string {
        switch (name) {
        case "note-effects":
            return qsTr("Note effects");
        case "sight":
            return qsTr("Tracks in view");
        case "song":
            return qsTr("Song");
        case "track":
            return qsTr("Track");
        case "chat":
            return qsTr("Chat");
        case "tuner":
            return qsTr("Tuner");
        case "tracks":
            return qsTr("Tracks");
        case "piano-roll":
            return qsTr("Piano roll");
        case "instrument":
            return qsTr("Instrument");
        case "rig":
            return qsTr("Rig");
        case "effects":
            return qsTr("Effects");
        }
        return name;
    }

    function icon(name: string): string {
        switch (name) {
        case "note-effects":
            return Icons.vibrato;
        case "sight":
            return Icons.eye;
        }
        const drawing = Icons.tabs[kind(name)];
        return drawing ? drawing.line + (drawing.bold ?? "") + drawing.lit : "";
    }

    /// Its icon for TabIcon, which lights a piece of it; empty for a panel
    /// whose icon is one line.
    function kind(name: string): string {
        return name === "instrument" ? "fretboard" : name in Icons.tabs ? name : "";
    }

    /// The command of the View menu that shows and hides it, for its keys.
    function command(name: string): string {
        switch (name) {
        case "note-effects":
            return "view.noteEffects";
        case "sight":
            return "view.sight";
        case "song":
            return "view.songAndTracks"; // Keep saved key assignments.
        case "track":
            return "view.track";
        case "chat":
            return "view.chat";
        case "tuner":
            return "view.tuner";
        case "tracks":
            return "view.tracks";
        case "piano-roll":
            return "view.pianoRoll";
        case "instrument":
            return "view.instrument";
        case "rig":
            return "view.rig";
        case "effects":
            return "view.effects";
        }
        return "";
    }

    /// The edge's name, as a menu says where a panel goes.
    function placeTitle(place: string): string {
        switch (place) {
        case "left":
            return qsTr("At the left");
        case "right":
            return qsTr("At the right");
        case "bottom":
            return qsTr("At the bottom");
        }
        return place;
    }

    function isLower(name: string): bool {
        return lowerPanels.includes(name);
    }
}
