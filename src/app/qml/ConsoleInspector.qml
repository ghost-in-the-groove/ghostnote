// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root
    required property var desk
    readonly property EffectChainEditor editor: desk.editor
    readonly property color tint: desk.hue(desk.channel)
    readonly property int line: Theme.toolSmall
    objectName: "consoleInspector"
    color: Theme.surface
    clip: true
    function step(delta: int) {
        desk.inspect(desk.channel, (editor.open + delta + editor.count) % editor.count);
    }

    Row {
        x: 8
        width: parent.width - 12
        ConsoleButton {
            width: parent.width - 3 * root.line
            text: root.desk.nameOf(root.desk.channel)
            id: channelButton
            solid: root.desk.channel >= 0
            path: root.desk.channelIcon(root.desk.channel)
            checked: true
            tint: root.tint
            // The name first: a long one is cut on the button.
            hint: text + "\n" + (solid ? qsTr("Choose channel · Right-click to change icon")
                                       : qsTr("Choose channel"))
            Keys.onMenuPressed: root.desk.editIcon(root.desk.channel, channelButton)
            TapHandler {
                enabled: channelButton.solid
                acceptedButtons: Qt.RightButton
                onTapped: root.desk.editIcon(root.desk.channel, channelButton)
            }
            onClicked: channels.popup(this, 0, height)
        }
        ConsoleButton {
            path: Icons.open
            hint: qsTr("Chain presets")
            width: root.line
            onClicked: chains.open()
            EffectPresetPopup { id: chains; chainEditor: root.editor; y: parent.height }
        }
        ConsoleButton {
            path: Icons.expandWidth
            hint: qsTr("Full editor")
            width: root.line
            enabled: root.editor.open >= 0
            onClicked: root.desk.changeMode(2)
        }
        ConsoleButton {
            objectName: "closeConsoleInspector"
            path: Icons.close
            hint: qsTr("Hide inspector")
            width: root.line
            onClicked: root.desk.inspecting = false
        }
    }
    AppMenu {
        id: channels
        Instantiator {
            model: channels.visible ? root.desk.count + 3 : 0
            delegate: AppMenuItem {
                required property int index
                readonly property int channel: index < root.desk.count ? index : root.desk.count - index - 1
                id: option
                text: root.desk.nameOf(channel)
                iconPath: root.desk.channelIcon(channel)
                iconSolid: channel >= 0
                function changeIcon() {
                    if (channel >= 0) {
                        const index = channel;
                        channels.close();
                        root.desk.editIcon(index, channelButton);
                    }
                }
                Keys.onMenuPressed: changeIcon()
                TapHandler {
                    enabled: option.iconSolid
                    acceptedButtons: Qt.RightButton
                    onTapped: option.changeIcon()
                }
                chosen: root.desk.channel === channel
                onTriggered: root.desk.chooseTrack(channel)
            }
            onObjectAdded: (index, object) => channels.insertItem(index, object)
            onObjectRemoved: (index, object) => channels.removeItem(object)
        }
    }

    ConsoleButton {
        anchors.centerIn: parent
        visible: root.editor.open < 0
        path: Icons.plus
        text: root.editor.count ? qsTr("Select effect") : qsTr("Add effect")
        enabled: root.editor.ready
        onClicked: root.editor.count ? root.desk.openCurrent() : root.desk.addAt(root.desk.channel, this)
    }
    Flickable {
        y: root.line
        width: parent.width
        height: Math.max(0, parent.height - y)
        contentHeight: Math.max(height, 3 * root.line + 310)
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        visible: root.editor.open >= 0
        ScrollBar.vertical: Scroll {}
        Row {
            x: 8
            width: parent.width - 12
            ConsoleButton {
                width: parent.width - 2 * root.line
                path: Icons.power
                text: root.editor.openName
                checked: !root.editor.openBypassed
                struck: !checked
                tint: root.tint
                onClicked: root.editor.setOpenBypassed(!root.editor.openBypassed)
            }
            ConsoleButton {
                width: root.line
                path: Icons.chevronRight
                rotation: 180
                hint: qsTr("Previous effect")
                enabled: root.editor.count > 1
                onClicked: root.step(-1)
            }
            ConsoleButton {
                width: root.line
                path: Icons.chevronRight
                hint: qsTr("Next effect")
                enabled: root.editor.count > 1
                onClicked: root.step(1)
            }
        }
        Row {
            x: 8
            y: root.line
            width: parent.width - 12
            ConsoleButton {
                width: parent.width - 2 * root.line - 60
                path: Icons.chevronDown
                text: (root.editor.openPreset || qsTr("Presets")) + (root.editor.openPresetEdited ? " *" : "")
                onClicked: presets.open()
                EffectPresetPopup { id: presets; editor: root.editor; y: parent.height }
            }
            Repeater {
                model: ["A", "B"]
                ConsoleButton {
                    required property string modelData
                    text: modelData
                    width: root.line
                    checked: root.editor.abSide === text
                    onClicked: {
                        if (!checked)
                            root.editor.switchAB();
                    }
                }
            }
            ConsoleButton {
                width: 60
                text: root.editor.abSide === "A" ? "A → B" : "B → A"
                onClicked: root.editor.copyAB()
            }
        }
        Loader {
            x: 5
            y: 2 * root.line
            width: parent.width - 10
            height: parent.height - 3 * root.line
            active: root.editor.open >= 0
            sourceComponent: EffectView {
                inspector: true
                editor: root.editor
                tint: root.tint
                meters: root.desk.meters
                chainPoint: root.editor.chain === "track" ? "track:" + root.editor.track : root.editor.chain
            }
        }
        ConsoleButton {
            x: 8
            anchors.bottom: parent.bottom
            path: Icons.undo
            text: qsTr("Reset")
            enabled: !root.editor.openAtDefaults
            onClicked: root.editor.resetOpen()
        }
        ConsoleButton {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            text: qsTr("Full editor")
            path: Icons.chevronRight
            onClicked: root.desk.changeMode(2)
        }
    }
    MouseArea {
        height: parent.height
        width: 7
        cursorShape: Qt.SizeHorCursor
        activeFocusOnTab: true
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Inspector width")
        Accessible.onIncreaseAction: root.desk.inspectorWidth = Math.min(560, root.width + 12)
        Accessible.onDecreaseAction: root.desk.inspectorWidth = Math.max(260, root.width - 12)
        Keys.onLeftPressed: root.desk.inspectorWidth = Math.min(560, root.width + 12)
        Keys.onRightPressed: root.desk.inspectorWidth = Math.max(260, root.width - 12)
        property real start
        property real initial
        onPressed: mouse => {
            start = mapToItem(root.desk, mouse.x, 0).x;
            initial = root.width;
        }
        onPositionChanged: mouse => {
            if (pressed)
                root.desk.inspectorWidth = Math.max(260, Math.min(560, initial + start - mapToItem(root.desk, mouse.x, 0).x));
        }
        Rectangle {
            width: parent.activeFocus ? 4 : 2
            height: parent.height
            color: parent.pressed || parent.activeFocus ? root.tint : Theme.line
        }
    }
}
