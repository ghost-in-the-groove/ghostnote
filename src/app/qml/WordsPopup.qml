// SPDX-License-Identifier: AGPL-3.0-or-later
// Words for the caret's beat, its chord symbol (ADR-0080) or its text
// (ADR-0081): typed, or picked from the ones the song already has. The owner
// says what they are and applies them.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    /// What the popup is for: "Chord symbol", "Text".
    property string title
    property string placeholder
    property string hint
    property string removeTip
    /// The caret's beat's words now.
    property string current
    /// The song's words to pick from, set as the popup opens (`opening`).
    property var offered: []

    /// The popup is about to show: time to set `offered`.
    signal opening
    property bool canExplore: false
    signal explore(string symbol)
    /// Words to apply to the caret's beat; empty takes them away.
    signal applied(string words)

    function apply(words: string) {
        root.applied(words);
        root.close();
    }

    width: 320
    // ScoreView keeps an eight-pixel margin above and below the card.
    height: parent ? Math.min(implicitHeight, Math.max(0, parent.height - 16)) : implicitHeight
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

    onAboutToShow: {
        root.opening();
        suggestions.contentY = 0;
        nameField.text = root.current;
    }
    onOpened: {
        nameField.selectAll();
        nameField.forceActiveFocus();
    }

    contentItem: ColumnLayout {
        // Preserve room for a row of chord suggestions when the score
        // shares the window with the timeline and the lower panel.
        spacing: root.parent && root.parent.height < 270 ? 3 : 8

        RowLayout {
            Layout.fillWidth: true

            PlainLabel {
                Layout.fillWidth: true
                text: root.title
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            IconButton {
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                visible: root.current.length > 0
                iconPath: Icons.trash
                tip: root.removeTip
                onClicked: root.apply("")
            }
            IconButton {
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }

        Field {
            id: nameField

            Layout.fillWidth: true
            implicitHeight: 34
            placeholderText: root.placeholder
            Accessible.name: root.title
            font.pixelSize: Theme.fontTitle
            onAccepted: root.apply(text)
        }

        TextButton {
            Layout.fillWidth: true
            objectName: "exploreChordButton"
            visible: root.canExplore
            text: qsTr("Explore chords…")
            onClicked: root.explore(nameField.text)
        }

        // A taller command bar or an open lower panel can leave only a
        // few rows of suggestions. Keep typing and the actions in place.
        Flickable {
            id: suggestions

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            implicitHeight: choices.implicitHeight
            visible: root.offered.length > 0
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            contentWidth: width
            contentHeight: choices.implicitHeight
            ScrollBar.vertical: ScrollBar {}

            Flow {
                id: choices

                width: Math.max(0, suggestions.width - 12)
                spacing: 5

                Repeater {
                    model: root.offered

                    delegate: Chip {
                        required property string modelData

                        width: Math.min(implicitWidth, choices.width)
                        text: modelData
                        on: modelData === root.current
                        onClicked: root.apply(modelData)
                        onActiveFocusChanged: {
                            if (!activeFocus)
                                return;
                            if (y < suggestions.contentY)
                                suggestions.contentY = y;
                            else if (y + height > suggestions.contentY + suggestions.height)
                                suggestions.contentY = y + height - suggestions.height;
                        }
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            text: root.hint
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            wrapMode: Text.Wrap
        }
    }
}
