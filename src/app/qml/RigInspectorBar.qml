// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root
    required property RigLook look
    required property bool closed
    required property bool sliders
    readonly property RigEditor editor: look.editor
    readonly property bool circuit: look.kind === "amp"
    readonly property bool wide: width > 1120
    readonly property bool small: width < 780
    signal detailsRequested
    signal macrosRequested
    signal styleRequested
    signal foldRequested

    function change(offset: int) {
        const count = look.circuits.length;
        editor.setCircuit(look.block, (look.circuit + offset + count) % count);
    }

    color: "#171a1e"
    Rectangle {
        width: parent.width
        height: 1
        color: RigIcons.edge
    }
    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: "#2e3337"
    }

    Row {
        x: root.wide ? 34 : 12
        anchors.verticalCenter: parent.verticalCenter
        spacing: 4
        RigTool {
            objectName: "rigInspectorPower"
            path: RigIcons.power
            width: 30
            height: 30
            selected: !root.editor.openBypassed
            tip: selected ? qsTr("Bypass %1").arg(root.look.title) : qsTr("Enable %1").arg(root.look.title)
            onClicked: root.editor.setOpenBypassed(!root.editor.openBypassed)
        }
        RigTool {
            visible: root.circuit && !root.small
            path: Icons.chevronRight
            width: 24
            rotation: 180
            tip: qsTr("Previous amplifier")
            onClicked: root.change(-1)
        }
        RigTool {
            id: title
            width: Math.min(implicitWidth, Math.max(50, actions.x - parent.x - x - (next.visible ? 32 : 4)))
            clip: true
            text: root.look.title
            implicitWidth: heading.implicitWidth + (root.circuit ? 32 : 14)
            contentItem: Item {
                PlainLabel {
                    id: heading
                    x: 7
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(0, title.width - (arrow.visible ? 32 : 14))
                    text: title.text
                    color: "#f6f7fa"
                    font.pixelSize: root.wide ? 17 : 15
                    font.bold: true
                    elide: Text.ElideRight
                }
                Icon {
                    id: arrow
                    visible: root.circuit
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: parent.right
                    width: 17
                    height: 17
                    path: Icons.chevronDown
                    color: RigIcons.silver
                }
            }
            tip: root.circuit ? qsTr("Choose a circuit") : qsTr("All parameters")
            onClicked: root.circuit ? picker.popup(title, 0, height) : root.detailsRequested()
            AppMenu {
                id: picker
                Instantiator {
                    model: root.circuit ? root.look.circuits : []
                    delegate: AppMenuItem {
                        required property string modelData
                        required property int index
                        text: modelData
                        chosen: root.look.circuit === index
                        onTriggered: root.editor.setCircuit(root.look.block, index)
                    }
                    onObjectAdded: (index, object) => picker.insertItem(index, object)
                    onObjectRemoved: (index, object) => picker.removeItem(object)
                }
            }
        }
        RigTool {
            id: next
            objectName: "rigNextAmp"
            visible: root.circuit && !root.small
            width: 24
            path: Icons.chevronRight
            tip: qsTr("Next amplifier")
            onClicked: root.change(1)
        }
        Rectangle {
            visible: root.look.head && !root.small && parent.x + x + width < actions.x - 6
            width: badge.implicitWidth + 35
            anchors.verticalCenter: parent.verticalCenter
            height: 23
            radius: 5
            color: Qt.alpha(badge.color, 0.06)
            border.color: Qt.alpha(badge.color, 0.24)
            Icon {
                x: 6
                anchors.verticalCenter: parent.verticalCenter
                width: 15
                height: 15
                path: root.circuit ? RigIcons.chip : RigIcons.reverb
                color: badge.color
            }
            PlainLabel {
                id: badge
                x: 24
                anchors.verticalCenter: parent.verticalCenter
                text: root.circuit ? "Circuits" : "Captures"
                color: root.circuit ? RigIcons.amber : RigIcons.mint
                font.pixelSize: 12
                font.bold: true
            }
        }
        PlainLabel {
            visible: root.wide
            width: Math.max(0, actions.x - parent.x - x - 10)
            anchors.verticalCenter: parent.verticalCenter
            leftPadding: 6
            text: root.circuit ? [qsTr("Clean"), qsTr("Light crunch"), qsTr("Classic crunch"), qsTr("Lead"), qsTr("High gain")][root.look.circuit] : root.look.file || root.look.name
            elide: Text.ElideRight
            font.pixelSize: 12
            color: RigIcons.silver
        }
    }

    Row {
        id: actions
        anchors.right: parent.right
        anchors.rightMargin: root.wide ? 34 : 10
        anchors.verticalCenter: parent.verticalCenter
        spacing: root.small ? 1 : 6
        PlainLabel {
            visible: root.wide
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Compare")
            color: RigIcons.silver
            font.pixelSize: 12
        }
        Rectangle {
            visible: root.width > 562
            anchors.verticalCenter: parent.verticalCenter
            width: 68
            height: 30
            radius: 8
            color: RigIcons.well
            border.color: RigIcons.edge
            Row {
                anchors.centerIn: parent
                Repeater {
                    model: ["A", "B"]
                    delegate: RigTool {
                        required property string modelData
                        width: 31
                        height: 24
                        text: modelData
                        selected: root.editor.abSide === modelData
                        tip: qsTr("Compare %1").arg(modelData)
                        onClicked: if (!selected)
                            root.editor.switchAB()
                    }
                }
            }
        }
        RigTool {
            visible: !root.small
            width: 32
            path: RigIcons.copy
            tip: qsTr("Copy to the other version")
            onClicked: root.editor.copyAB()
        }
        RigTool {
            width: 32
            visible: root.width > 540
            path: RigIcons.reset
            tip: qsTr("Reset this block")
            onClicked: root.editor.resetOpen()
        }
        RigTool {
            objectName: "rigMacrosButton"
            width: 32
            path: Icons.knob
            tip: qsTr("Input and macros")
            onClicked: root.macrosRequested()
        }
        RigTool {
            objectName: "rigAllParameters"
            width: 32
            path: Icons.more
            tip: qsTr("All parameters")
            onClicked: root.detailsRequested()
        }
        RigTool {
            objectName: "rigPresentation"
            visible: !root.closed
            path: root.sliders ? Icons.knob : RigIcons.sliders
            text: root.small ? "" : tip
            framed: true
            tip: root.sliders ? qsTr("Knobs") : qsTr("Sliders")
            onClicked: root.styleRequested()
        }
        RigTool {
            objectName: "rigFold"
            width: 30
            path: root.closed ? Icons.chevronUp : Icons.chevronDown
            tip: root.closed ? qsTr("Show inspector") : qsTr("Fold inspector")
            onClicked: root.foldRequested()
        }
    }
}
