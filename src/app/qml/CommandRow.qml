// SPDX-License-Identifier: AGPL-3.0-or-later
// A row of the command palette (ADR-0135, ADR-0420): a heading, or a command
// with a check mark while it is on, its name with the letters typed in bold,
// its group and its keys. The row chosen, which Enter runs, wears a bar of
// the accent. The palette's list reuses the rows as what is typed changes,
// so a row keeps nothing of its own: everything comes from the model.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    // What CommandSearch gives every row.
    required property int index
    required property string heading
    required property string marked
    required property string name
    required property string group
    required property string keys
    required property bool runs
    required property bool chosen

    /// Whether Enter runs this row.
    property bool current: false
    /// How wide the column of the keys is, so that the groups line up.
    property real keysWidth: 0

    /// The pointer chose it: the palette runs it.
    signal activated(int row)

    readonly property bool isHeading: heading.length > 0
    readonly property real dim: runs ? 1.0 : 0.62
    /// Where the column of the keys starts.
    readonly property real keysLeft: width - 16 - keysWidth

    width: ListView.view ? ListView.view.width : 0
    height: isHeading ? Theme.toolSmall : Theme.tool

    // The field steps through the rows with the arrows and runs one with
    // Enter: the click is the pointer's way (ADR-0235).
    MouseArea {
        id: area

        anchors.fill: parent
        enabled: !root.isHeading
        hoverEnabled: true
        Accessible.ignored: true
        onClicked: root.activated(root.index)
    }

    // A heading: "Used last", "All commands".
    Label {
        x: 16
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 5
        visible: root.isHeading
        text: root.heading
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontCaption
        font.weight: Font.DemiBold
        color: Theme.inkSoft
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        visible: !root.isHeading && (root.current || area.containsMouse)
        radius: Theme.radiusSmall
        color: root.current ? Theme.hover : Qt.alpha(Theme.ink, 0.04)

        // What Enter runs, told apart from what the pointer is over.
        Rectangle {
            x: 3
            width: 3
            height: parent.height - 14
            anchors.verticalCenter: parent.verticalCenter
            visible: root.current
            radius: 1.5
            color: Theme.accent
        }
    }

    // An icon is a shape and costs a shape to make: only the rows that are on
    // make their check mark.
    Loader {
        x: 16
        anchors.verticalCenter: parent.verticalCenter
        width: 16
        height: 16
        active: !root.isHeading && root.chosen
        opacity: root.dim
        sourceComponent: Icon {
            path: Icons.check
            lineWidth: 2.2
            color: Theme.accentInk
        }
    }

    // A name that is cut is said whole under the pointer. Not on the row that
    // Enter runs: an open tip would take the Escape that closes the palette.
    ToolTip.visible: root.visible && !root.isHeading && nameLabel.truncated && area.containsMouse
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: root.name

    Label {
        id: nameLabel

        x: 40
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(0, Math.min(implicitWidth, groupLabel.x - x - 12))
        visible: !root.isHeading
        text: root.marked
        textFormat: Text.StyledText
        elide: Text.ElideRight
        font.pixelSize: Theme.fontBody
        color: Theme.ink
        opacity: root.dim
    }

    // Where it belongs, its right edge on the column of the keys.
    PlainLabel {
        id: groupLabel

        x: Math.max(40, root.keysLeft - 12 - width)
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(implicitWidth, 200)
        visible: !root.isHeading && root.group.length > 0
        text: root.group
        elide: Text.ElideMiddle
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        opacity: root.dim
    }

    // The keys start the column, as the menus write them.
    KeyCap {
        x: root.keysLeft
        anchors.verticalCenter: parent.verticalCenter
        visible: !root.isHeading && root.keys.length > 0
        keys: root.keys
        opacity: root.dim
    }
}
