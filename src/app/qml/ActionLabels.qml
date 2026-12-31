// SPDX-License-Identifier: AGPL-3.0-or-later
// Names shared by menus (including command search), controls and Settings.
pragma Singleton
import QtQuick
import Ghostnote.App

QtObject {
    readonly property string slower: qsTr("Decrease playback speed by 1 %")
    readonly property string faster: qsTr("Increase playback speed by 1 %")
    readonly property string playbackSpeed: qsTr("Playback speed")
    readonly property string speedHelp: qsTr("Change playback speed without editing the written tempo.")
    readonly property string tempoMap: qsTranslate("TempoMapPopover", "Written tempo map")

    /// What AudioController::markLoop() does now.
    function loop(playback: AudioController): string {
        return playback.loopsSelection ? qsTr("Loop selection")
             : playback.looping ? qsTr("Clear A–B loop")
             : playback.loopMarked ? qsTr("Mark loop end (B)") : qsTr("Mark loop start (A)");
    }

    function loopHelp(playback: AudioController): string {
        return playback.loopsSelection ? qsTr("Repeat the notes, measures or section selected.")
             : playback.looping ? qsTr("Stop repeating. Saved loops stay in the song.")
             : playback.loopMarked ? qsTr("Mark the playback position and repeat from A to B.")
             : qsTr("To repeat a passage, select it first. With nothing selected, this marks where it starts.");
    }
}
