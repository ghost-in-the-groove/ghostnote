// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root
    required property RigEditor editor
    required property var portraits
    required property real available
    property bool folded: false
    property bool sliders: false
    signal detailsRequested
    signal macrosRequested

    readonly property bool closed: folded || available < 175
    readonly property real barHeight: available < 370 ? 40 : 46
    readonly property real room: Math.max(0, available - barHeight)
    readonly property real bodyHeight: closed ? 0 : Math.min(sliders ? 108 : look.head ? 250 : 162, Math.floor(room * (editor.board ? 0.53 : 0.59)))
    visible: editor.open >= 0
    height: visible ? barHeight + bodyHeight : 0
    color: "#171a1e"

    RigLook {
        id: look
        editor: root.editor
        block: root.editor.openId
        kind: root.editor.openKind
        name: root.editor.openName
        portraits: root.portraits
    }

    RigInspectorBar {
        id: bar
        width: root.width
        height: root.barHeight
        look: look
        sliders: root.sliders
        closed: root.closed
        onDetailsRequested: root.detailsRequested()
        onMacrosRequested: root.macrosRequested()
        onStyleRequested: root.sliders = !root.sliders
        onFoldRequested: {
            if (root.available < 175)
                root.detailsRequested();
            else
                root.folded = !root.folded;
        }
    }
    Rectangle {
        id: stage
        objectName: "rigControlArea"
        width: root.width
        y: bar.height
        height: root.bodyHeight
        clip: true
        visible: height > 0
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop {
                position: 0
                color: "#101215"
            }
            GradientStop {
                position: 0.5
                color: "#25282b"
            }
            GradientStop {
                position: 1
                color: "#101215"
            }
        }

        Loader {
            anchors.centerIn: parent
            active: !root.closed && look.head && !root.sliders
            sourceComponent: RigHardware {
                objectName: "rigInspectorHead"
                onDetailsRequested: root.detailsRequested()
                editor: root.editor
                block: look.block
                row: root.editor.open
                kind: look.kind
                name: look.name
                bypassed: root.editor.openBypassed
                portraits: root.portraits
                // Without a size yet while it is made: a scale with no end is no number at 0.
                scale: width > 0 && height > 0 ? Math.max(0, Math.min((stage.width - 28) / width, (stage.height - 12) / height)) : 1
            }
        }
        Row {
            id: parameters
            visible: !look.head || root.sliders
            anchors.centerIn: parent
            spacing: 10
            Item {
                id: portrait
                visible: !root.sliders && !look.head && stage.width > 520
                width: visible ? Math.min(stage.width * 0.29, 325) : 0
                height: Math.max(0, Math.min(110, stage.height - 6))
                RigMiniature {
                    id: miniature
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(portrait.width * 0.45, portrait.height)
                    height: portrait.height - 8
                    skin: look.skin
                    label: look.title
                    artwork: look.thumbnail
                }
                Column {
                    x: miniature.width + 12
                    width: Math.max(0, portrait.width - x - 12)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4
                    PlainLabel {
                        width: parent.width
                        text: look.title
                        elide: Text.ElideRight
                        font.bold: true
                        font.pixelSize: 17
                        color: "#edf3f6"
                    }
                    PlainLabel {
                        width: parent.width
                        text: look.file || (look.name === look.title ? "" : look.name)
                        elide: Text.ElideMiddle
                        color: RigIcons.silver
                        font.pixelSize: Theme.fontSmall
                    }
                }
                Rectangle {
                    anchors.right: parent.right
                    width: 1
                    height: parent.height
                    color: RigIcons.edge
                }
            }
            Repeater {
                model: !root.closed && (!look.head || root.sliders) ? look.controls.length : 0
                delegate: RigControl {
                    required property int index
                    editor: root.editor
                    block: look.block
                    control: look.controls[index]
                    slider: root.sliders
                    accent: look.paint
                    width: Math.max(1, Math.min(232, (stage.width - 34 - portrait.width) / look.controls.length - 10))
                    height: Math.max(0, Math.min(110, stage.height - 6))
                }
            }
            RigTool {
                visible: look.controls.length === 0
                path: Icons.effectSliders
                text: qsTr("All parameters")
                tip: text
                onClicked: root.detailsRequested()
            }
        }
    }
}
