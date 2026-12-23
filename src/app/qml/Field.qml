// SPDX-License-Identifier: AGPL-3.0-or-later
// A line of text to type, as high as the other controls: its outline takes the
// accent while it has the keyboard, and its placeholder shows while it is empty.
import QtQuick
import QtQuick.Templates as T
import Ghostnote.App

T.TextField {
    id: root

    property color focusTint: Theme.accentInk
    /// Whether leaving it writes what it says, so that Undo is then the song's
    /// (WindowKeyboard).
    property bool writesOnLeaving: false

    /// Takes the keyboard with the whole line selected, for a field opened by
    /// a click: the second click of a double click leaves it selected.
    function selectWhole() {
        forceActiveFocus();
        selectAll();
        opening.restart();
    }

    implicitWidth: 160
    implicitHeight: Theme.control
    leftPadding: 9
    rightPadding: 9
    topPadding: 0
    bottomPadding: 0
    font.pixelSize: Theme.fontBody
    color: Theme.ink
    selectionColor: Qt.alpha(root.focusTint, 0.4)
    selectedTextColor: Theme.ink
    placeholderTextColor: Theme.inkSoft
    verticalAlignment: TextInput.AlignVCenter
    selectByMouse: true
    hoverEnabled: true
    opacity: enabled ? 1.0 : 0.38

    cursorDelegate: Rectangle {
        id: cursor

        width: 1.5
        color: root.focusTint
        visible: root.activeFocus && !root.readOnly && root.selectionStart === root.selectionEnd

        // Blinks at the pace the platform asks for, only while it shows.
        Timer {
            running: cursor.visible && Application.styleHints.cursorFlashTime > 0
            interval: Application.styleHints.cursorFlashTime / 2
            repeat: true
            onTriggered: cursor.opacity = cursor.opacity > 0 ? 0 : 1
            onRunningChanged: cursor.opacity = 1
        }
        Connections {
            target: root

            function onCursorPositionChanged() {
                cursor.opacity = 1;
            }
        }
    }

    Timer {
        id: opening
        interval: Qt.styleHints.mouseDoubleClickInterval
    }
    MouseArea {
        anchors.fill: parent
        enabled: opening.running
        cursorShape: Qt.IBeamCursor
    }

    Text {
        x: root.leftPadding
        width: root.width - root.leftPadding - root.rightPadding
        height: root.height
        visible: root.length === 0 && root.preeditText.length === 0
        text: root.placeholderText
        font: root.font
        color: root.placeholderTextColor
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: Theme.surface
        border.width: root.activeFocus ? 2 : 1
        border.color: root.activeFocus ? root.focusTint : root.hovered ? Theme.faint : Theme.line
    }
}
