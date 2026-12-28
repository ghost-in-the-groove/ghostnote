// SPDX-License-Identifier: AGPL-3.0-or-later
// By the note, what an edit just did to notes that were there and a button that
// takes it back (ADR-0503). It goes by itself, and with any other change.
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    property ScoreDocument document: null

    /// Says `text` with its top middle at `at`, inside `parent`; without the
    /// button when nothing was changed.
    function show(text: string, at: point, undoable: bool) {
        words.text = text;
        back.visible = undoable;
        x = Math.max(8, Math.min(parent.width - implicitWidth - 8, at.x - implicitWidth / 2));
        y = Math.max(8, Math.min(parent.height - implicitHeight - 8, at.y));
        visible = true;
        life.restart();
    }
    function hide() {
        visible = false;
        life.stop();
    }

    // Another song: what it says was done to the last one.
    onDocumentChanged: hide()

    visible: false
    implicitWidth: row.implicitWidth + 20
    implicitHeight: row.implicitHeight + 10
    width: implicitWidth
    height: implicitHeight
    radius: Theme.radiusCard
    color: Theme.surface
    border.color: Theme.line
    Accessible.role: Accessible.AlertMessage
    Accessible.name: words.text

    Elevation {
        radius: parent.radius
    }
    Connections {
        target: root.document
        enabled: root.visible
        function onHistoryChanged() { root.hide(); }
        function onSongReplaced() { root.hide(); }
    }
    Timer {
        id: life

        interval: 6000
        onTriggered: hover.hovered || back.activeFocus ? restart() : root.hide()
    }
    HoverHandler { id: hover }

    Row {
        id: row

        anchors.centerIn: parent
        spacing: 10

        PlainLabel {
            id: words

            anchors.verticalCenter: parent.verticalCenter
            font.pixelSize: Theme.fontSmall
            color: Theme.ink
        }
        TextButton {
            id: back

            objectName: "undoTipButton"
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Undo")
            onClicked: {
                root.hide();
                root.document.undo();
            }
        }
    }
}
