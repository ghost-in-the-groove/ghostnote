// SPDX-License-Identifier: AGPL-3.0-or-later
// A channel without effects (ADR-0484): it says so, and offers to add one or
// to start from a whole chain already made.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property var desk
    readonly property EffectChainEditor editor: desk.editor
    property int columns: 1
    /// The most ready-made chains offered: the rest are in the list of them.
    property int most: 3
    property var chains: []
    function refresh() {
        chains = editor.ready ? editor.chainPresetList("").filter(one => one.usable).slice(0, most) : [];
    }
    implicitHeight: said.implicitHeight
    Component.onCompleted: refresh()
    onMostChanged: refresh()

    Column {
        id: said
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        spacing: 2
        Flow {
            width: parent.width
            spacing: 8
            PlainLabel {
                width: Math.min(implicitWidth, parent.width)
                height: Theme.toolSmall
                padding: 0
                verticalAlignment: Text.AlignVCenter
                text: qsTr("%1 plays as it is, without effects.").arg(root.desk.nameOf(root.desk.channel))
                elide: Text.ElideRight
                font.pixelSize: Theme.fontBody
                color: Theme.inkSoft
            }
            ConsoleButton {
                id: add
                objectName: "effectsEmptyAdd"
                path: Icons.plus
                text: qsTr("Add effect")
                ink: Theme.ink
                enabled: root.editor.ready
                onClicked: root.desk.addAt(root.desk.channel, add)
            }
        }
        Text {
            visible: root.chains.length > 0
            topPadding: 6
            bottomPadding: 2
            text: qsTr("Or start from a whole chain")
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            color: Theme.inkSoft
        }
        Grid {
            columns: root.columns
            columnSpacing: 16
            Repeater {
                model: root.chains
                AbstractButton {
                    id: one
                    required property var modelData
                    required property int index
                    objectName: "effectsEmptyChain" + index
                    x: -8
                    width: (root.width - (root.columns - 1) * 16) / root.columns
                    height: words.implicitHeight + 10
                    hoverEnabled: true
                    focusPolicy: Qt.StrongFocus
                    Accessible.name: modelData.title
                    Accessible.description: modelData.tags
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: one.down ? Theme.pressed : one.hovered ? Theme.hover : "transparent"
                        border.width: one.visualFocus ? 2 : 0
                        border.color: Theme.accentInk
                    }
                    contentItem: Column {
                        id: words
                        leftPadding: 8
                        topPadding: 5
                        PlainLabel {
                            width: one.width - 16
                            padding: 0
                            text: one.modelData.title
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontBody
                            color: Theme.ink
                        }
                        PlainLabel {
                            width: one.width - 16
                            padding: 0
                            text: one.modelData.tags
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                        }
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    onClicked: {
                        // Its row in the list as it is now: a search may have been its last.
                        const now = root.editor.chainPresetList("")
                                        .find(each => each.title === modelData.title && each.mine === modelData.mine);
                        if (now)
                            root.editor.chooseChainPreset(now.row);
                        if (root.editor.count > 0)
                            root.desk.showAdded(0);
                    }
                }
            }
        }
    }
}
