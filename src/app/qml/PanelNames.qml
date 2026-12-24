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
        case "song":
            return Icons.allTracks;
        case "track":
            return Icons.strip;
        case "chat":
            return Icons.chat;
        case "tuner":
            return Icons.tuner;
        }
        const drawing = Icons.tabs[name === "instrument" ? "fretboard" : name];
        return drawing ? drawing.line + drawing.lit : "";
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
