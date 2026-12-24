// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root
    required property var desk
    readonly property int channel: desk.channel
    readonly property var panel: desk.panel
    readonly property var document: desk.editor.document
    property bool armed: false
    property bool writingControl: false
    property string field: "volume"
    property int effect: 0
    property var choices: []
    readonly property int selected: choices.findIndex(entry => entry.field === field && entry.effect === effect)
    objectName: "consoleAutomation"
    color: Theme.surface
    clip: true

    function rebuild() {
        let options = [
            {field: "volume", effect: 0, text: qsTr("Volume")},
            {field: "pan", effect: 0, text: qsTr("Pan")},
            {field: "reverb-send", effect: 0, text: qsTr("Reverb send")},
            {field: "delay-send", effect: 0, text: qsTr("Delay send")}
        ];
        for (const fx of document.trackEffectParameters(channel)) {
            for (const p of fx.parameters) {
                if (p.active)
                    options.push({field: p.name, effect: fx.effectId, text: fx.title + " · " + p.label + (p.hasPoints ? " •" : "")});
            }
        }
        choices = options;
        if (selected < 0)
            choose("volume", 0);
    }
    function writeControl(name: string, value: real, released: bool): bool {
        const key = name === "reverb" || name === "delay" ? name + "-send" : name;
        if (effect || key !== field)
            return false;
        writer.value = name === "pan" ? (value + 1) / 2 : value;
        writingControl = !released;
        lane.capture(writer.value);
        if (released)
            lane.finishCapture();
        return true;
    }
    function dropControl() {
        if (writingControl) {
            writingControl = false;
            lane.cancelCapture();
        }
    }
    onArmedChanged: {
        if (!armed)
            writingControl = false;
    }
    function choose(name: string, id: int) {
        armed = false;
        field = name;
        effect = id;
    }
    onChannelChanged: startOver()
    onDocumentChanged: startOver()
    function startOver() {
        armed = false;
        if (document)
            rebuild();
    }
    Component.onCompleted: rebuild()
    Connections {
        target: root.document
        function onSongChanged() { root.rebuild(); }
        function onHistoryStepping() { root.writingControl = false; }
    }
    Connections {
        target: root.panel
        function onPlayingChanged() {
            if (!root.panel.playing) {
                const held = root.writingControl;
                lane.finishCapture();
                root.armed = false;
                if (held)
                    root.desk.writingStopped();
            }
        }
    }

    TimeAxis {
        id: clock
        document: root.document
        width: lane.width
        position: root.panel.cursorSeconds
        positionSpeed: root.panel.cursorSpeed
        following: root.panel.playing && root.visible
    }

    Row {
        id: tools
        x: 4
        height: Theme.toolSmall
        spacing: 4
        PlainLabel {
            height: parent.height
            width: Math.min(120, root.width * 0.17)
            verticalAlignment: Text.AlignVCenter
            text: root.desk.nameOf(root.channel)
            font.pixelSize: Theme.fontSmall
            color: root.desk.hue(root.channel)
            elide: Text.ElideRight
        }
        Picker {
            width: Math.min(264, root.width * 0.32)
            height: parent.height
            model: root.choices.map(entry => entry.text)
            currentIndex: root.selected
            font.pixelSize: Theme.fontSmall
            onActivated: index => root.choose(root.choices[index].field, root.choices[index].effect)
        }
        ConsoleButton {
            objectName: "armConsoleAutomation"
            checked: root.armed
            text: root.width > 580 ? qsTr("Write") : "●"
            tint: Theme.dangerInk
            hint: qsTr("Hold the slider during playback to write automation")
            onClicked: {
                root.armed = !root.armed;
                if (root.armed && !root.panel.playing && root.desk.meters?.transport)
                    root.desk.meters.transport.togglePlayback();
            }
        }
        Fader {
            id: writer
            width: Math.min(170, root.width * 0.2)
            height: parent.height
            value: 0.5
            tint: Theme.dangerInk
            enabled: !root.armed || root.panel.playing
            tip: qsTr("Write automation")
            onMoved: {
                if (enabled && root.armed && root.panel.playing)
                    lane.capture(value);
            }
            onReleased: lane.finishCapture()
            Timer {
                interval: 50
                repeat: true
                running: root.armed && writer.enabled && (writer.pressed || root.writingControl)
                onTriggered: lane.capture(writer.value)
            }
        }
        ConsoleButton {
            visible: root.width > 640
            path: Icons.plus
            hint: qsTr("Add point")
            enabled: clock.cursorShown
            onClicked: {
                lane.capture(writer.value);
                lane.finishCapture();
            }
        }
        ConsoleButton {
            visible: root.width > 640
            path: Icons.trash
            hint: qsTr("Clear this curve")
            onClicked: lane.clearAutomation()
        }
        ConsoleButton { visible: root.width > 820; path: Icons.zoomOut; hint: qsTr("Zoom out"); onClicked: clock.zoomOut() }
        ConsoleButton { visible: root.width > 820; path: Icons.zoomIn; hint: qsTr("Zoom in"); onClicked: clock.zoomIn() }
        ConsoleButton { visible: root.width > 820; path: Icons.wholeSong; hint: qsTr("Whole song"); onClicked: clock.showWholeSong() }
    }
    ConsoleButton {
        anchors.right: parent.right
        hint: qsTr("Close automation")
        path: Icons.close
        onClicked: root.desk.automating = false
    }
    TimeRuler {
        id: ruler
        x: 6
        y: tools.height
        width: lane.width
        height: visible ? Theme.ruler : 0
        visible: root.height >= 110
        axis: clock
        ink: Theme.inkSoft
        tick: Theme.faint
        section: Theme.accentInk
        font.pixelSize: Theme.fontCaption
        activeFocusOnTab: true
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Playback position")
        function step(direction: int) {
            root.panel.seekRequested(clock.seekAt(Math.max(0, Math.min(width, clock.cursorX + direction * 16))));
        }
        Accessible.onIncreaseAction: step(1)
        Accessible.onDecreaseAction: step(-1)
        Keys.onLeftPressed: step(-1)
        Keys.onRightPressed: step(1)
        TapHandler { onTapped: point => root.panel.seekRequested(clock.seekAt(point.position.x)) }
    }
    MixLaneView {
        id: lane
        objectName: "consoleAutomationLane"
        y: ruler.y + ruler.height
        x: 6
        width: Math.max(0, parent.width - 12)
        height: Math.max(0, parent.height - y)
        axis: clock
        document: root.document
        pinnedTrack: root.channel
        parameter: root.field
        effectId: root.effect
        hue: root.desk.hue(root.channel)
        surface: Theme.surface
        lineColour: Theme.line
        ink: Theme.ink
        font.pixelSize: Theme.fontCaption
        activeFocusOnTab: true
        Accessible.role: Accessible.Pane
        Accessible.name: root.choices[root.selected]?.text ?? ""
        onContextMenuRequested: (x, y, onPoint, gradual) => {
            actions.onPoint = onPoint;
            actions.gradual = gradual;
            actions.popup(lane, x, y);
        }
        Rectangle {
            visible: clock.cursorShown
            x: clock.cursorX
            width: 2
            height: parent.height
            color: writer.pressed ? Theme.danger : Theme.accentInk
        }
        WheelHandler {
            target: null
            onWheel: event => clock.scrollBy(-Math.sign(event.angleDelta.y) * clock.span * 0.1)
        }
    }
    AppMenu {
        id: actions
        property bool onPoint
        property bool gradual
        AppMenuItem {
            text: actions.onPoint ? qsTr("Remove point") : qsTr("Add point")
            onTriggered: actions.onPoint ? lane.removeContextPoint() : lane.addContextPoint()
        }
        AppMenuItem {
            text: qsTr("Gradual")
            enabled: actions.onPoint && lane.canGlide
            chosen: actions.gradual
            onTriggered: lane.toggleContextGradual()
        }
    }
}
