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
    property int pointed: -1
    property int focused: -1
    readonly property string draft: {
        if (remove.hovered || remove.visualFocus)
            return "";
        const index = pointed >= 0 ? pointed : focused;
        return index >= 0 && index < offered.length ? offered[index] : nameField.text;
    }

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
        pointed = -1;
        focused = -1;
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
                id: remove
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

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Field {
                id: nameField
                objectName: "wordsField"
                Layout.fillWidth: true
                Layout.maximumWidth: root.canExplore ? Theme.scaled(114) : root.availableWidth
                implicitHeight: 34
                placeholderText: root.canExplore ? "Am7, C/G" : root.placeholder
                Accessible.name: root.title
                font.pixelSize: Theme.fontTitle
                onTextEdited: root.pointed = -1
                onAccepted: root.apply(text)
            }

            TextButton {
                Layout.alignment: Qt.AlignRight
                objectName: "exploreChordButton"
                visible: root.canExplore
                text: qsTr("Explore chords…")
                onClicked: root.explore(nameField.text)
            }
        }

        Rectangle {
            id: sample
            Layout.fillWidth: true
            implicitHeight: Theme.scaled(48)
            visible: !root.parent || root.parent.height >= Theme.scaled(305)
            radius: Theme.radiusSmall
            color: Theme.accentWash
            clip: true

            PlainLabel {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                visible: !root.draft && !root.current
                text: root.hint
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
                color: Theme.inkSoft
                font.pixelSize: Theme.fontCaption
            }
            RowLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 10

                PlainLabel {
                    objectName: "wordsPreview"
                    Layout.fillWidth: true
                    text: root.draft
                    font.pixelSize: root.canExplore ? Theme.fontTitle : Theme.fontBody
                    font.weight: root.canExplore ? Font.DemiBold : Font.Normal
                    color: Theme.accentInk
                    elide: Text.ElideRight
                }
                PlainLabel {
                    visible: !root.draft && root.current.length > 0
                    Layout.maximumWidth: root.width - 54
                    text: root.current
                    font.strikeout: true
                    color: Theme.inkSoft
                    elide: Text.ElideRight
                }
                Loader {
                    Layout.maximumWidth: root.width * 0.55
                    active: root.visible && root.canExplore && root.draft.length > 0
                    sourceComponent: PlainLabel {
                        text: harmony.resolved ? harmony.tones.map(t => t.pitch).join("  ·  ") : ""
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        elide: Text.ElideRight
                        ChordExplorerModel {
                            id: harmony
                            query: root.draft
                        }
                    }
                }
            }
            Rectangle {
                visible: root.draft.length > 0
                x: 10
                y: parent.height - 8
                width: parent.width - 20
                height: 1
                color: Qt.alpha(Theme.accentInk, 0.35)
            }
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
                        required property int index

                        width: Math.min(implicitWidth, choices.width)
                        text: modelData
                        on: modelData === root.current
                        onClicked: root.apply(modelData)
                        onHoveredChanged: {
                            if (hovered)
                                root.pointed = index;
                            else if (root.pointed === index)
                                root.pointed = -1;
                        }
                        onActiveFocusChanged: {
                            if (!activeFocus) {
                                if (root.focused === index)
                                    root.focused = -1;
                                return;
                            }
                            root.focused = index;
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
            visible: !sample.visible
            text: root.hint
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            wrapMode: Text.Wrap
        }
    }
}
