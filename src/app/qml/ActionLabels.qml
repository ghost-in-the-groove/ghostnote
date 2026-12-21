// SPDX-License-Identifier: AGPL-3.0-or-later
// Names shared by menus (including command search), controls and Settings.
pragma Singleton
import QtQuick

QtObject {
    readonly property string slower: qsTr("Decrease playback speed by 1 %")
    readonly property string faster: qsTr("Increase playback speed by 1 %")
    readonly property string playbackSpeed: qsTr("Playback speed")
    readonly property string speedHelp: qsTr("Change playback speed without editing the written tempo.")
    readonly property string tempoMap: qsTranslate("TempoMapPopover", "Written tempo map")

    function loop(marked: bool, looping: bool): string {
        return looping ? qsTr("Clear A–B loop")
                       : marked ? qsTr("Mark loop end (B)") : qsTr("Mark loop start (A)");
    }

    function loopHelp(marked: bool, looping: bool): string {
        return looping ? qsTr("Stop repeating. Saved loops stay in the song.")
                       : marked ? qsTr("Mark the playback position and repeat from A to B.")
                                : qsTr("Mark the playback position, then move to the end of the passage.");
    }
}
