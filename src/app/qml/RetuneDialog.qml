// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property ScoreDocument document
    property int track: -1
    property string tuning
    property int capo
    property bool frets
    property int affected
    property string original
    property int oldCapo
    property string proposed

    function apply(preview: bool): int {
        return track < 0 ? document.setCaretTuning(tuning, frets, preview)
                         : document.setTrackTuning(track, tuning, capo, frets, preview);
    }

    function request(notes: string, fret: int, keepFrets: bool) {
        tuning = notes;
        capo = fret;
        frets = keepFrets;
        affected = apply(true);
        if (affected > 0) {
            const info = track < 0 ? document.caretTuning : document.tracks[track];
            original = info?.notes ?? info?.tuning ?? "";
            oldCapo = info?.capo ?? 0;
            proposed = document.tuningPresets.find(item => item.id === notes)?.notes ?? notes;
            open();
        } else if (affected === 0)
            apply(false);
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(380, parent ? parent.width : 380)
    title: frets ? qsTr("Keep fret positions") : qsTr("Keep sounding pitches")
    standardButtons: Dialog.Ok | Dialog.Cancel
    onAboutToShow: standardButton(Dialog.Ok).text = qsTr("Apply tuning")
    onDocumentChanged: if (visible) reject()
    onTrackChanged: if (visible) reject()
    contentItem: ColumnLayout {
        spacing: 8
        StringPreview {
            Layout.fillWidth: true
            visible: root.proposed.length > 0
            before: root.original
            notes: root.proposed
        }
        Label {
            Layout.fillWidth: true
            color: Theme.inkSoft
            wrapMode: Text.Wrap
            visible: text.length > 0
            text: !root.proposed ? qsTr("Remove the tuning change")
                  : root.track >= 0 && root.capo !== root.oldCapo
                    ? qsTr("Capo %1 → %2").arg(root.oldCapo).arg(root.capo) : ""
        }
        Label {
            Layout.fillWidth: true
            color: Theme.ink
            wrapMode: Text.Wrap
            text: root.frets ? qsTr("Notes changing pitch: %1").arg(root.affected)
                             : qsTr("Notes changing position: %1").arg(root.affected)
        }
    }
    onAccepted: apply(false)
}
