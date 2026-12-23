// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    required property RigEditor editor
    signal catalogRequested
    readonly property bool compact: width < 880
    readonly property bool wide: width > 1140
    readonly property int inset: wide ? 34 : 14
    readonly property int topInset: wide ? 13 : 6
    readonly property bool narrow: width < 600
    implicitHeight: Math.max(38, scenes.implicitHeight) + (narrow ? 56 : topInset * 2)
    color: RigIcons.panel

    Row {
        id: start
        x: root.inset
        y: root.topInset
        spacing: 10
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            path: RigIcons.plug
            color: RigIcons.mint
            visible: root.wide
        }
        PlainLabel {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Rig")
            font.bold: true
            font.pixelSize: Theme.fontTitle
            color: Theme.pearl
            visible: !root.compact
        }
        Rectangle {
            visible: !root.compact
            width: 1
            height: 20
            color: RigIcons.edge
            anchors.verticalCenter: parent.verticalCenter
        }
        RigTool {
            id: choice
            width: Math.max(40, Math.min(choiceText.implicitWidth + 32, 178,
                                          root.narrow ? root.width - tools.width - 42 : tools.width - 72))
            height: 38
            tip: root.editor.rigName
            ToolTip.visible: (hovered || visualFocus) && !choices.visible
            contentItem: Row {
                spacing: 6
                PlainLabel {
                    id: choiceText
                    tells: false
                    width: Math.max(0, choice.width - 30)
                    height: parent.height
                    text: root.editor.rigName
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontBody
                    font.bold: true
                    color: Theme.pearl
                    verticalAlignment: Text.AlignVCenter
                }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    path: Icons.chevronDown
                    color: RigIcons.silver
                }
            }
            onClicked: choices.popup(choice, 0, choice.height)
            AppMenu {
                id: choices
                Instantiator {
                    model: root.editor.rigs
                    delegate: AppMenuItem {
                        required property var modelData
                        text: modelData.name
                        chosen: modelData.id === root.editor.rigId
                        onTriggered: root.editor.showRig(modelData.id)
                    }
                    onObjectAdded: (index, object) => choices.insertItem(index, object)
                    onObjectRemoved: (index, object) => choices.removeItem(object)
                }
                AppMenuItem {
                    text: qsTr("Browse rigs…")
                    onTriggered: root.editor.browse()
                }
                AppMenuItem {
                    text: qsTr("Save rig as…")
                    onTriggered: root.editor.browse(true)
                }
            }
        }
    }

    RigSnapshots {
        id: scenes
        objectName: "rigSnapshots"
        editor: root.editor
        // All between the name and the buttons, its box in the middle of the
        // bar while it fits there.
        x: root.narrow ? 12 : start.x + start.width + 14
        y: root.narrow ? 48 : root.topInset
        width: Math.max(40, root.narrow ? root.width - 24 : tools.x - 14 - x)
        centre: root.width / 2 - x
    }

    Row {
        id: tools
        anchors.right: parent.right
        anchors.rightMargin: root.inset
        y: root.topInset
        spacing: 6
        RigTool {
            id: direct
            objectName: "rigDirect"
            anchors.verticalCenter: parent.verticalCenter
            path: RigIcons.direct
            text: !root.wide ? "" : "DI"
            tip: qsTr("Listen to the instrument without the rig")
            selected: root.editor.direct
            enabled: root.editor.audio !== null
            framed: true
            onClicked: root.editor.direct = !root.editor.direct
        }
        RigTool {
            objectName: "rigClearClips"
            anchors.verticalCenter: parent.verticalCenter
            visible: root.editor.hasRig && root.editor.costs.anyClipped
            text: qsTr("Clear clips")
            tip: qsTr("Clear the clip lights")
            labelColor: "#ff9b96"
            framed: true
            onClicked: root.editor.costs.clearClips()
        }
        RigTool {
            objectName: "rigCatalog"
            anchors.verticalCenter: parent.verticalCenter
            path: RigIcons.catalog
            tip: qsTr("Catalog")
            framed: true
            onClicked: root.catalogRequested()
        }
        Rectangle {
            height: 38
            width: modes.width + 6
            radius: 8
            color: RigIcons.well
            border.color: RigIcons.edge
            Row {
                id: modes
                anchors.centerIn: parent
                RigTool {
                    objectName: "rigQuickButton"
                    path: RigIcons.quick
                    tip: qsTr("Quick view")
                    selected: !root.editor.freeView && !root.editor.board
                    onClicked: root.editor.board = false
                }
                RigTool {
                    objectName: "rigBoardButton"
                    path: RigIcons.pedals
                    tip: qsTr("Pedalboard")
                    selected: root.editor.board
                    onClicked: root.editor.board = true
                }
                RigTool {
                    objectName: "rigFreeButton"
                    path: RigIcons.free
                    tip: qsTr("Free view")
                    selected: root.editor.freeView
                    onClicked: root.editor.freeView = true
                }
            }
        }
    }

    Rectangle {
        width: parent.width
        height: 1
        anchors.bottom: parent.bottom
        color: RigIcons.edge
    }
}
