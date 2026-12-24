// SPDX-License-Identifier: AGPL-3.0-or-later
// What the Effects tab puts in the panel's own row: which of its two views
// shows, and what the console shows, after the tabs; hearing the song without
// its effects, the chains, the inspector and the panel's height at the end.
import QtQuick
import Ghostnote.App

Row {
    id: root
    /// The tab's pane; null while it is being made.
    required property var desk
    /// The part at the end of the row.
    property bool trailing: false
    /// There is room for words beside the icons.
    property bool worded: true
    readonly property bool desked: desk?.desked ?? false

    spacing: trailing ? 2 : 6

    Rectangle {
        visible: !root.trailing && (root.desk?.canDesk ?? false)
        anchors.verticalCenter: parent.verticalCenter
        width: choices.width + 4
        height: Theme.toolSmall
        radius: Theme.radiusSmall
        color: Theme.hover
        Row {
            id: choices
            x: 2
            y: 2
            Repeater {
                model: [{mode: 1, name: qsTr("Track"), hint: qsTr("One track's effects, with all their detail (2)")},
                        {mode: 0, name: qsTr("Console"), hint: qsTr("Every track at once, with its effects and sends (1)")}]
                ConsoleButton {
                    id: choice
                    required property var modelData
                    objectName: modelData.mode === 0 ? "effectsConsoleView" : "effectsTrackView"
                    height: Theme.toolSmall - 4
                    implicitHeight: height
                    leftPadding: 4
                    rightPadding: 4
                    text: modelData.name
                    hint: modelData.hint
                    Accessible.name: modelData.name
                    checked: root.desk?.mode === modelData.mode
                    inkOn: Theme.bar
                    ink: Theme.inkSoft
                    background: Rectangle {
                        radius: Theme.radiusSmall - 1
                        color: choice.checked ? Theme.ink : choice.hovered ? Theme.hover : "transparent"
                        border.width: choice.visualFocus ? 2 : 0
                        border.color: Theme.accentInk
                    }
                    onClicked: root.desk.changeMode(modelData.mode)
                }
            }
        }
    }
    ConsoleButton {
        id: view
        objectName: "consoleView"
        visible: !root.trailing && root.desked
        anchors.verticalCenter: parent.verticalCenter
        path: Icons.eye
        text: root.worded ? qsTr("View") : ""
        hint: qsTr("What the columns show")
        ink: Theme.inkSoft
        onClicked: root.desk.showViewMenu(view)
    }

    ConsoleButton {
        id: listen
        // A click leaves it on; held down, it is on until it is let go.
        property bool was: false
        property bool acted: false
        objectName: "effectsDry"
        visible: root.trailing
        anchors.verticalCenter: parent.verticalCenter
        path: Icons.listen
        text: !root.worded ? "" : checked ? qsTr("Playing without effects") : qsTr("Hear without effects")
        hint: qsTr("Hear without effects: hold it to compare, or click to leave it so")
        ink: Theme.inkSoft
        tint: Theme.solo
        checked: root.desk?.dry ?? false
        enabled: !!root.desk?.meters?.transport
        onPressedChanged: {
            const audio = root.desk.meters.transport;
            if (pressed) {
                acted = true;
                was = audio.dry;
                audio.dry = !was;
                hold.restart();
            } else if (!hold.running) {
                audio.dry = was;
            }
        }
        onCanceled: {
            root.desk.meters.transport.dry = was;
            acted = false;
        }
        // Clicked without a press: a screen reader.
        onClicked: {
            const audio = root.desk.meters.transport;
            if (!acted)
                audio.dry = !audio.dry;
            acted = false;
        }
        Timer {
            id: hold
            interval: 380
        }
    }
    ConsoleButton {
        id: chains
        objectName: "effectsChains"
        visible: root.trailing
        anchors.verticalCenter: parent.verticalCenter
        path: Icons.open
        text: root.worded ? qsTr("Chains") : ""
        hint: qsTr("Chain presets")
        ink: Theme.inkSoft
        enabled: root.desk?.editor.ready ?? false
        onClicked: root.desk.showPresets(chains)
    }
    ConsoleButton {
        objectName: "consoleInspectorToggle"
        visible: root.trailing && root.desked && root.desk.width >= Theme.scaled(900)
        anchors.verticalCenter: parent.verticalCenter
        path: Icons.panelRight
        text: root.worded ? qsTr("Inspector") : ""
        hint: qsTr("The chosen effect, beside the console (I)")
        ink: Theme.inkSoft
        inkOn: Theme.ink
        checked: root.desk?.inspectorShown ?? false
        onClicked: root.desk.toggleInspector()
    }
    Repeater {
        model: root.trailing && (root.desk?.resizes ?? false) && root.desk.width >= Theme.scaled(480) ? [-1, 1] : []
        ConsoleButton {
            required property int modelData
            objectName: modelData < 0 ? "effectsLower" : "effectsTaller"
            anchors.verticalCenter: parent?.verticalCenter
            path: modelData < 0 ? Icons.chevronDown : Icons.chevronUp
            hint: modelData < 0 ? qsTr("Lower panel") : qsTr("Taller panel")
            enabled: modelData < 0 ? root.desk.heightStep > 0 : root.desk.heightStep < root.desk.heights.length - 1
            onClicked: root.desk.stepHeight(modelData)
        }
    }
}
