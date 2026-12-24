// SPDX-License-Identifier: AGPL-3.0-or-later
// The whole chain of a column in a list, for a panel with room for a few icons
// of it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Popup {
    id: root
    required property var desk
    /// The column whose chain it is.
    property var strip: null
    function openFor(column: Item, from: Item) {
        strip = column;
        parent = from;
        x = (from.width - width) / 2;
        y = -height - 6;
        open();
    }

    objectName: "consoleChainList"
    width: Theme.scaled(236)
    margins: 8
    padding: 10
    focus: true
    onClosed: strip = null
    background: Rectangle {
        radius: Theme.radiusCard
        color: Theme.surface
        border.color: Theme.line
        Elevation { radius: parent.radius }
    }
    contentItem: Column {
        spacing: 3
        PlainLabel {
            width: parent.width
            bottomPadding: 5
            elide: Text.ElideRight
            text: qsTr("%1: %n effect(s)", "", root.strip?.inserts.length ?? 0).arg(root.strip?.name ?? "")
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        Repeater {
            model: root.strip?.inserts ?? []
            ConsoleInsert {
                required property int index
                required property var modelData
                listed: true
                strip: root.strip
                row: index
                effect: modelData
                width: parent?.width ?? 0
            }
        }
        ConsoleButton {
            id: plus
            width: parent.width
            text: qsTr("Add an effect")
            path: Icons.plus
            enabled: (root.strip?.inserts.length ?? 0) < root.desk.editor.most
            onClicked: root.desk.addAt(root.strip.channel, plus)
        }
    }
}
