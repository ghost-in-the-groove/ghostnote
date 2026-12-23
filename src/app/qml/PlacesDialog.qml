// SPDX-License-Identifier: AGPL-3.0-or-later
// A list of places or notes, one line each, in a dialog with a Close button:
// the layout and measure issues, and what an import or export left out. When
// the lines can be chosen, Tab reaches each, and Space, Enter or a click
// emits `chosen` with its index (ADR-0235); otherwise they are plain notes.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppDialog {
    id: root

    /// The window the dialog is centred in and sized by.
    required property ApplicationWindow host
    /// One line each.
    property list<string> lines
    /// Whether a line can be chosen; chosen lines show with a pointer, a
    /// hover and a focus ring, the others with a bullet.
    property bool choosable: true

    /// Line `index` was chosen.
    signal chosen(int index)

    parent: host.contentItem
    anchors.centerIn: parent
    width: Math.min(560, host.width - 48)
    modal: true
    standardButtons: Dialog.Close

    ListView {
        implicitHeight: Math.min(contentHeight, root.host.height * 0.5)
        width: root.availableWidth
        clip: true
        spacing: root.choosable ? 0 : 6
        model: root.lines
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroll {}
        delegate: Item {
            id: row

            required property string modelData
            required property int index

            readonly property bool highlighted: root.choosable && (hover.hovered || activeFocus)
            width: ListView.view.width - 12
            implicitHeight: label.implicitHeight + (root.choosable ? 16 : 0)
            activeFocusOnTab: root.choosable
            Keys.onSpacePressed: root.chosen(row.index)
            Keys.onReturnPressed: root.chosen(row.index)
            Keys.onEnterPressed: root.chosen(row.index)
            onActiveFocusChanged: {
                if (activeFocus)
                    ListView.view.positionViewAtIndex(index, ListView.Contain);
            }
            Accessible.role: root.choosable ? Accessible.Button : Accessible.StaticText
            Accessible.name: root.choosable ? qsTr("Go to %1").arg(modelData) : modelData

            HoverHandler {
                id: hover

                enabled: root.choosable
                cursorShape: Qt.PointingHandCursor
            }

            TapHandler {
                enabled: root.choosable
                onTapped: root.chosen(row.index)
            }

            Rectangle {
                anchors.fill: parent
                visible: root.choosable
                radius: Theme.radiusSmall
                color: row.highlighted ? Theme.accentWash : "transparent"
                border.width: row.activeFocus ? 2 : 0
                border.color: Theme.accentInk
            }

            Icon {
                id: arrow

                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                anchors.rightMargin: 6
                visible: root.choosable
                path: Icons.chevronRight
                color: row.highlighted ? Theme.accentInk : Theme.inkSoft
            }
            Label {
                id: destination

                anchors.verticalCenter: parent.verticalCenter
                anchors.right: arrow.left
                visible: row.highlighted
                text: qsTr("Go to")
                font.pixelSize: Theme.fontSmall
                color: Theme.accentInk
            }
            PlainLabel {
                id: label

                anchors.verticalCenter: parent.verticalCenter
                x: root.choosable ? 8 : 0
                width: parent.width - (root.choosable ? 24 + arrow.width + destination.implicitWidth : 0)
                text: root.choosable ? row.modelData : "• " + row.modelData
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontBody
                color: Theme.ink
            }
        }
    }
}
