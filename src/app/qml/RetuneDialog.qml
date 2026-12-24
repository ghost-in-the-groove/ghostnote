// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property ScoreDocument document
    property string tuning
    property bool frets
    property int affected
    property string original
    property string proposed

    function apply(preview: bool): int {
        return document.setCaretTuning(tuning, frets, preview);
    }

    function request(notes: string, keepFrets: bool) {
        tuning = notes;
        frets = keepFrets;
        affected = apply(true);
        if (affected > 0) {
            original = document.caretTuning?.notes ?? "";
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
            visible: !root.proposed
            text: qsTr("Remove the tuning change")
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
