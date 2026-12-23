// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Sheet {
    id: root

    property ScoreDocument document: null
    property int track: -1
    property string automatic
    property string current
    property string title
    property int preview: -1
    property color hue: Theme.accentInk
    property var choices: []
    signal chosen(string key)

    function openFor(index: int, from: Item) {
        const row = document?.tracks[index];
        if (!row)
            return;
        track = index;
        hue = Theme.trackHue(index);
        show(row.automaticIcon, row.icon, row.name, from);
    }

    function show(instrument: string, key: string, name: string, from: Item) {
        automatic = instrument;
        current = key || instrument;
        title = name;
        preview = -1;
        choices = [instrument].concat(Array.from(TrackIcons.choices(instrument)));
        parent = from;
        x = 0;
        y = from.height + 4;
        open();
    }

    function choose(key: string) {
        const value = key === automatic ? "" : key;
        const index = track;
        close();
        if (document)
            document.setTrackIcon(index, value);
        else
            chosen(value);
    }

    objectName: "trackIconPicker"
    focus: true
    margins: 8
    width: Math.max(Theme.scaled(226), grid.columns * (tileSize + grid.spacing) - grid.spacing + leftPadding + rightPadding)
    readonly property int tileSize: Theme.scaled(38)
    onOpened: tiles.itemAt(Math.max(0, choices.indexOf(current)))?.forceActiveFocus(Qt.TabFocusReason)
    onClosed: choices = []
    onDocumentChanged: {
        if (visible)
            close();
    }
    Connections {
        target: root.document
        function onSongReplaced() { root.close(); }
        function onSongChanged() {
            if (root.opened)
                root.close();
        }
    }

    contentItem: Column {
        spacing: 8
        PlainLabel {
            width: parent.width
            text: qsTr("Icon for %1").arg(root.title)
            elide: Text.ElideRight
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        Grid {
            id: grid
            columns: Math.max(1, Math.min(7, root.choices.length,
                Math.floor(((root.parent?.Window.width || 800) - 48) / (root.tileSize + spacing))))
            spacing: 4
            Repeater {
                id: tiles
                model: root.choices
                delegate: AbstractButton {
                    id: tile
                    required property int index
                    required property string modelData
                    readonly property bool chosen: root.current === modelData
                    objectName: "trackIconChoice-" + modelData
                    width: root.tileSize
                    height: width
                    hoverEnabled: true
                    focusPolicy: Qt.StrongFocus
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: chosen
                    Accessible.name: TrackIconNames.label(root.automatic, modelData, index)
                    onHoveredChanged: {
                        if (hovered)
                            root.preview = index;
                        else if (root.preview === index)
                            root.preview = -1;
                    }
                    onActiveFocusChanged: {
                        if (activeFocus)
                            root.preview = index;
                    }
                    onClicked: root.choose(modelData)
                    Keys.onReturnPressed: click()
                    Keys.onEnterPressed: click()
                    function move(offset: int) {
                        tiles.itemAt(index + offset)?.forceActiveFocus(Qt.TabFocusReason);
                    }
                    Keys.onRightPressed: move(1)
                    Keys.onLeftPressed: move(-1)
                    Keys.onDownPressed: move(grid.columns)
                    Keys.onUpPressed: move(-grid.columns)
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: tile.chosen ? Qt.alpha(root.hue, 0.18) : tile.hovered ? Theme.hover : Theme.bar
                        border.color: tile.visualFocus ? Theme.accentInk : root.hue
                        border.width: tile.visualFocus ? 2 : tile.chosen ? 1 : 0
                    }
                    contentItem: Item {
                        Icon {
                            anchors.centerIn: parent
                            width: root.tileSize * 0.68
                            height: width
                            path: Icons.instrument(tile.modelData)
                            solid: true
                            color: tile.chosen || tile.hovered ? root.hue : Theme.ink
                        }
                        Icon {
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            width: 11
                            height: 11
                            visible: tile.chosen
                            path: Icons.check
                            color: root.hue
                        }
                    }
                }
            }
        }
        PlainLabel {
            width: parent.width
            text: root.choices.length === 1 ? qsTr("Only one icon available")
                : root.preview >= 0 && root.preview < root.choices.length
                    ? TrackIconNames.label(root.automatic, root.choices[root.preview], root.preview)
                    : qsTr("First icon follows the instrument")
            elide: Text.ElideRight
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
        }
    }
}
