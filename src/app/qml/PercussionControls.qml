// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Row {
    id: tools

    required property PercussionPane pane
    readonly property bool compact: pane.width < Theme.scaled(1140)
    readonly property bool instruments: pane.page < 2
    spacing: Theme.scaled(6)

    Picker {
        objectName: "percussionView"
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: Theme.scaled(tools.compact ? 89 : 101)
        implicitHeight: Theme.toolSmall
        takesFocus: false
        model: [qsTr("Drum kit"), qsTr("Pads"), qsTr("Map"), qsTr("Mix")]
        currentIndex: tools.pane.page
        font.pixelSize: Theme.fontSmall
        Accessible.name: qsTr("Percussion view")
        onActivated: index => tools.pane.chosen = index
    }

    Picker {
        objectName: "percussionKitStyle"
        // Keep both studio views together without changing saved preset numbers.
        readonly property var presets: [0, 2, 1]
        visible: tools.pane.page === 0
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: Theme.scaled(tools.compact ? 113 : 125)
        implicitHeight: Theme.toolSmall
        takesFocus: false
        model: [qsTr("Acoustic"), qsTr("Electronic"), qsTr("Progressive")]
        currentIndex: presets.indexOf(tools.pane.preset)
        font.pixelSize: Theme.fontSmall
        Accessible.name: qsTr("Kit style")
        onActivated: index => tools.pane.preset = presets[index]
    }

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        visible: tools.instruments
        implicitWidth: choices.width + 6
        implicitHeight: Theme.toolSmall + 2
        radius: Theme.radiusSmall
        color: Theme.desk
        border.color: Theme.line
        Row {
            id: choices
            anchors.centerIn: parent
            Repeater {
                model: [qsTr("Illustrations"), qsTr("List"), qsTr("Bottom strip")]
                IconButton {
                    required property int index
                    required property string modelData
                    objectName: "percussionLayout" + index
                    implicitHeight: Theme.toolSmall - 4
                    implicitWidth: Theme.toolSmall
                    padding: 5
                    checked: tools.pane.design === index
                    tip: modelData
                    iconPath: [Icons.strokeGrid, Icons.strokeList, Icons.panelBottom][index]
                    onClicked: tools.pane.design = index
                }
            }
        }
    }

    component Tool: AbstractButton {
        id: button
        required property string glyph
        required property string hint
        property bool dropdown: false
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: contents.implicitWidth + Theme.scaled(16)
        implicitHeight: Theme.toolSmall
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.name: text
        opacity: enabled ? 1 : 0.45
        ToolTip.visible: hovered
        ToolTip.text: hint
        ToolTip.delay: Theme.tipDelay
        background: Rectangle {
            radius: Theme.radiusSmall
            color: button.down ? Theme.pressed : button.checked ? Theme.accentWash
                : button.hovered ? Theme.hover : "transparent"
            border.width: button.visualFocus ? 2 : 1
            border.color: button.visualFocus || button.checked ? Theme.accentInk
                : button.dropdown ? Theme.line : "transparent"
        }
        contentItem: Item {
            Row {
                id: contents
                anchors.centerIn: parent
                spacing: 5
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.scaled(16)
                    height: width
                    path: button.glyph
                    color: button.checked ? Theme.accentInk : Theme.ink
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !tools.compact
                    text: button.text
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: button.checked ? Theme.accentInk : Theme.ink
                }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: button.dropdown && !tools.compact
                    width: Theme.scaled(14)
                    height: width
                    path: Icons.chevronDown
                    color: Theme.inkSoft
                }
            }
        }
    }

    Tool {
        objectName: "percussionEdit"
        visible: tools.pane.page !== 3
        glyph: Icons.strokeEdit
        text: qsTr("Edit")
        hint: qsTr("Write or remove hits at the caret")
        enabled: !tools.pane.playing
        checked: tools.pane.editing && enabled
        onClicked: tools.pane.editing = !tools.pane.editing
    }

    Tool {
        id: show
        visible: tools.instruments
        text: qsTr("Show")
        hint: text
        glyph: Icons.tuning
        dropdown: true
        checked: menu.opened
        onClicked: menu.opened ? menu.close() : menu.popup(show, 0, height + 4)
        AppMenu {
            id: menu
            AppMenuItem {
                text: qsTr("Piece names")
                visible: tools.pane.page === 0
                chosen: tools.pane.labels
                onTriggered: tools.pane.labels = !tools.pane.labels
            }
            AppMenuItem {
                text: qsTr("Left-handed kit")
                visible: tools.pane.page === 0
                chosen: tools.pane.mirrored
                onTriggered: tools.pane.mirrored = !tools.pane.mirrored
            }
            AppMenuItem {
                text: qsTr("Next hits")
                chosen: tools.pane.showNext
                onTriggered: tools.pane.showNext = !tools.pane.showNext
            }
            AppMenuItem {
                text: qsTr("Pattern")
                chosen: tools.pane.showPattern
                onTriggered: tools.pane.showPattern = !tools.pane.showPattern
            }
            AppMenuItem {
                text: qsTr("Shortcut keys")
                chosen: tools.pane.showKeys
                onTriggered: tools.pane.showKeys = !tools.pane.showKeys
            }
            AppMenuItem {
                text: qsTr("Follow caret")
                chosen: tools.pane.follow
                onTriggered: tools.pane.follow = !tools.pane.follow
            }
        }
    }
    Chip {
        anchors.verticalCenter: parent.verticalCenter
        visible: tools.pane.page === 3
        text: qsTr("Brushes")
        tip: qsTr("Soften the snare on the built-in synthesizer")
        on: tools.pane.editor.brushes
        enabled: !tools.pane.playing
        onClicked: tools.pane.editor.useBrushes(!tools.pane.editor.brushes)
    }
}
