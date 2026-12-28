// SPDX-License-Identifier: AGPL-3.0-or-later
// The keyboard guide (ADR-0205): how a song is moved through, typed and played
// from the keys. The score's own keys with what they do and the window's
// commands with the keys the player gave them come from KeyMap.guide(), the
// note effects with their keys from the caret's editor.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App
import "SearchText.js" as SearchText

AppDialog {
    id: root

    /// The caret's editor, which names the note effects and their keys.
    required property CaretEditor editor

    /// Asks for the Keys dialog, where the commands' keys are chosen.
    signal chooseKeys

    /// The guide's lines while it shows: {at, group, keys, through, what}, under
    /// their part's title, the note effects after the palette's line. Read
    /// again when the player gives a command other keys.
    readonly property var rows: {
        const found = [];
        if (!visible || !KeyMap.labels)
            return found;
        for (const section of KeyMap.guide()) {
            for (const line of section.lines)
                found.push({ at: found.length, group: section.title, keys: line.keys, through: line.through,
                             what: line.what });
            if (!section.effects)
                continue;
            for (let effect = 0; effect < editor.effectCount; ++effect)
                found.push({ at: found.length, group: section.title, keys: [editor.effectKey(effect)],
                             through: false, what: editor.effectName(effect) });
        }
        return found;
    }

    objectName: "keyboardGuide"
    title: qsTr("Keyboard guide")
    focus: true
    width: Math.min(620, (parent ? parent.width : 620) - 48)
    standardButtons: Dialog.Close
    onOpened: {
        search.clear();
        list.positionViewAtBeginning();
        search.forceActiveFocus();
    }

    ColumnLayout {
        width: root.availableWidth
        spacing: 10
        // What the field and the button leave: the lines are read from here.
        Keys.onPressed: event => {
            const page = list.height - 40;
            const by = { [Qt.Key_Up]: -56, [Qt.Key_Down]: 56, [Qt.Key_PageUp]: -page, [Qt.Key_PageDown]: page,
                         [Qt.Key_Home]: -list.contentHeight, [Qt.Key_End]: list.contentHeight }[event.key];
            if (by === undefined || event.modifiers & ~Qt.KeypadModifier)
                return;
            event.accepted = true;
            if (event.key === Qt.Key_Home || (by < 0 && list.contentY + by <= list.originY))
                list.positionViewAtBeginning();
            else
                list.contentY = Math.max(list.originY, Math.min(list.contentY + by, list.originY
                                                                + Math.max(0, list.contentHeight - list.height)));
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Field {
                id: search

                objectName: "keyboardGuideFilter"
                Layout.fillWidth: true
                Layout.maximumWidth: Theme.scaled(260)
                Layout.minimumWidth: 0
                placeholderText: qsTr("Find a command or shortcut")
                Accessible.name: placeholderText
                readonly property string query: SearchText.plain(text)
            }
            PlainLabel {
                Layout.fillWidth: true
                visible: search.query.length > 0
                text: list.count ? qsTr("%1 of %2").arg(list.count).arg(root.rows.length) : qsTr("No matches")
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
                elide: Text.ElideRight
            }
            Item { Layout.fillWidth: true }
            TextButton {
                objectName: "keyboardGuideKeys"
                text: qsTr("Choose keys…")
                onClicked: root.chooseKeys()
            }
        }

        ListView {
            id: list

            objectName: "keyboardGuideList"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(460, (root.parent ? root.parent.height : 600) - 240)
            clip: true
            model: FoundRows {
                key: "at"
                rows: !search.query ? root.rows : root.rows.filter(line =>
                    SearchText.plain(line.group + " " + line.what + " " + line.keys.join(" ")).includes(search.query))
                onPlacesChanged: list.positionViewAtBeginning()
            }
            reuseItems: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroll {}
            section.property: "group"
            section.delegate: Label {
                required property string section

                width: ListView.view.width
                topPadding: 10
                bottomPadding: 4
                text: section
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: Theme.inkSoft
            }

            delegate: RowLayout {
                id: line

                required property var modelData

                width: ListView.view.width - 12
                spacing: 12

                Flow {
                    Layout.preferredWidth: 200
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 3
                    Layout.bottomMargin: 3
                    spacing: 4

                    Repeater {
                        model: line.modelData.keys

                        delegate: Row {
                            id: key

                            required property string modelData
                            required property int index

                            spacing: 4

                            Label {
                                visible: key.index > 0
                                height: 22
                                verticalAlignment: Text.AlignVCenter
                                text: line.modelData.through ? "–" : "/"
                                font.pixelSize: Theme.fontSmall
                                color: Theme.inkSoft
                            }
                            Rectangle {
                                implicitWidth: Math.max(22, cap.implicitWidth + 12)
                                implicitHeight: 22
                                radius: Theme.radiusSmall
                                readonly property bool matched: search.query.length > 0
                                    && SearchText.plain(key.modelData).includes(search.query)
                                color: matched ? Theme.accentWash : Theme.hover
                                border.color: matched ? Theme.accentInk : Theme.line

                                Label {
                                    id: cap

                                    anchors.centerIn: parent
                                    text: key.modelData
                                    font.pixelSize: Theme.fontSmall
                                    color: Theme.ink
                                }
                            }
                        }
                    }
                    Label {
                        // A command the player took every key from.
                        visible: line.modelData.keys.length === 0
                        height: 22
                        verticalAlignment: Text.AlignVCenter
                        text: qsTr("No keys")
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                    }
                }
                Label {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    topPadding: 5
                    bottomPadding: 5
                    text: line.modelData.what
                    wrapMode: Text.Wrap
                    color: Theme.ink
                }
            }
        }
    }
}
