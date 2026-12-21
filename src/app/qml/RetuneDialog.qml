// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppDialog {
    id: root

    required property ScoreDocument document
    property int track: -1
    property string tuning
    property int capo
    property bool frets
    property int affected

    function apply(preview: bool): int {
        return track < 0 ? document.setCaretTuning(tuning, frets, preview)
                         : document.setTrackTuning(track, tuning, capo, frets, preview);
    }

    function request(notes: string, fret: int, keepFrets: bool) {
        tuning = notes;
        capo = fret;
        frets = keepFrets;
        affected = apply(true);
        if (affected > 0)
            open();
        else if (affected === 0)
            apply(false);
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 380
    title: frets ? qsTr("Keep fret positions") : qsTr("Keep sounding pitches")
    standardButtons: Dialog.Ok | Dialog.Cancel
    onAboutToShow: standardButton(Dialog.Ok).text = qsTr("Apply tuning")
    onDocumentChanged: if (visible) reject()
    onTrackChanged: if (visible) reject()
    contentItem: Label {
        color: Theme.ink
        wrapMode: Text.Wrap
        text: root.frets
              ? qsTr("Notes changing pitch: %1. For example, lowering a string from E to D turns its open E into D.").arg(root.affected)
              : qsTr("Notes changing position: %1. For example, lowering a string from E to D moves its open E to fret 2.").arg(root.affected)
    }
    onAccepted: apply(false)
}
