// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App
import "RigLayout.js" as Layout

Item {
    id: root
    required property var surface
    required property int block
    required property string kind
    required property string name
    property int row: -1
    property bool bypassed: false
    readonly property RigEditor editor: surface.editor
    readonly property bool terminal: block <= 0
    readonly property bool capture: kind === "capture"
    readonly property bool head: kind === "amp" || capture
    readonly property bool cabinet: kind === "cabinet"
    readonly property bool selected: !terminal && editor.currentId === block
    readonly property var dimensions: Layout.size(kind)
    readonly property var centre: surface.moving === block ? surface.dragPoint : surface.points[block]
    property var face: ({})
    property bool sideB: false
    readonly property var controls: face.controls ?? []
    readonly property var circuits: ["Chime", "Edge", "Roar", "Bloom", "Forge"]
    readonly property var captures: ["American Clean", "British Lead", "Modern High Gain", "Vintage Crunch"]
    readonly property var captureSkins: ["american", "british", "modern", "sunset"]
    readonly property int circuit: face.circuit ?? 2
    readonly property string file: face.file ?? ""
    readonly property int artwork: {
        const chosen = surface.workspace.portraits[block];
        if (chosen !== undefined)
            return chosen;
        const f = file.toLowerCase();
        if (f.includes("vintage") || f.includes("crunch") || f.includes("sunset"))
            return 3;
        if (f.includes("modern") || f.includes("high gain") || f.includes("metal"))
            return 2;
        if (f.includes("british") || f.includes("lead"))
            return 1;
        return 0;
    }
    readonly property string skin: {
        switch (kind) {
        case "amp":
            return circuits[circuit].toLowerCase();
        case "capture":
            return captureSkins[artwork];
        case "compressor":
            return "comp";
        case "utility":
        case "volume":
        case "octaver":
            return "boost";
        case "eq":
        case "gate":
        case "limiter":
            return "eq";
        case "saturation":
        case "distortion":
        case "fuzz":
            return "red";
        case "tremolo":
        case "phaser":
            return "trem";
        case "chorus":
        case "flanger":
        case "rotary":
            return "chorus";
        case "delay":
        case "reverb":
        case "cabinet":
            return kind;
        case "overdrive":
            return "pedal";
        case "input":
        case "output":
            return "jack";
        default:
            return "filter";
        }
    }
    readonly property color ink: head && ["edge", "bloom", "forge", "modern", "british"].includes(skin) ? "#fff0cb" : "#16130f"

    function readFace() {
        if (!terminal) {
            face = editor.surfaceFace(block);
            readSide();
        }
    }
    function readSide() {
        sideB = editor.isOnB(block);
    }
    function select() {
        if (!terminal) {
            editor.current = row;
            editor.openId = block;
        }
    }
    function toggle() {
        if (!terminal) {
            select();
            editor.setBypassed(row, !bypassed);
        }
    }
    function edit() {
        if (terminal) {
            surface.endpoint(block);
            return;
        }
        select();
        surface.inspect();
    }
    function modelMenu() {
        select();
        if (capture || cabinet)
            surface.chooseFile(capture);
        else
            circuitsMenu.popup(root, 45, 0);
    }
    function change(offset: int) {
        select();
        editor.setCircuit(block, (circuit + offset + circuits.length) % circuits.length);
    }

    Component.onCompleted: readFace()
    Connections {
        target: root.editor
        enabled: !root.terminal
        function onRigSynced() {
            root.readFace();
        }
        function onPresetChanged() {
            root.readSide();
        }
    }

    objectName: "rigDevice" + block
    width: dimensions.w
    height: dimensions.h
    x: (centre?.x ?? 0) - width / 2
    y: (centre?.y ?? 0) - height / 2
    z: surface.moving === block ? 3 : selected ? 2 : 1
    activeFocusOnTab: true
    Accessible.role: Accessible.Grouping
    Accessible.name: name
    Accessible.description: qsTr("Drag to move. Press Enter to edit or Space to bypass.")
    Keys.onReturnPressed: edit()
    Keys.onSpacePressed: toggle()
    Keys.onMenuPressed: surface.options(root, width / 2, height / 2)
    Keys.onDeletePressed: {
        if (!terminal)
            editor.remove(row);
    }
    Keys.onPressed: event => {
        if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down].includes(event.key)) {
            const step = surface.grid ? 24 : 4;
            surface.nudge(block, event.key === Qt.Key_Left ? -step : event.key === Qt.Key_Right ? step : 0, event.key === Qt.Key_Up ? -step : event.key === Qt.Key_Down ? step : 0);
            event.accepted = true;
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: -5
        radius: root.terminal ? width / 2 : 13
        color: "transparent"
        border.width: 2
        border.color: RigIcons.mint
        visible: root.activeFocus || root.surface.moving === root.block
    }

    Repeater {
        model: 2
        delegate: Rectangle {
            required property int index
            visible: index === 0 ? root.block !== 0 : root.block !== -1
            x: index === 0 ? -8 : root.width - 1
            anchors.verticalCenter: parent.verticalCenter
            width: 9
            height: 14
            radius: 2
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: "#292520"
                }
                GradientStop {
                    position: 0.3
                    color: "#cfc1a6"
                }
                GradientStop {
                    position: 0.65
                    color: "#5c5147"
                }
                GradientStop {
                    position: 1
                    color: "#120f0c"
                }
            }
        }
    }

    Image {
        readonly property real margin: root.terminal || root.head || root.cabinet ? 0 : 6
        anchors.fill: parent
        anchors.margins: -margin
        source: "../rig/" + root.skin + ".png"
        mipmap: true
        opacity: root.bypassed ? 0.6 : 1
    }
    MouseArea {
        id: housing
        width: parent.width
        y: root.head ? -42 : 0
        height: parent.height - y
        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        preventStealing: true
        onPressed: mouse => {
            if (mouse.button === Qt.RightButton) {
                root.surface.options(root, mouse.x, mouse.y + y);
                return;
            }
            root.surface.beginMove(root, mapToItem(root.surface, mouse.x, mouse.y));
        }
        onPositionChanged: mouse => {
            if (pressedButtons & Qt.LeftButton)
                root.surface.moveTo(mapToItem(root.surface, mouse.x, mouse.y), mouse.modifiers);
        }
        onReleased: mouse => {
            if (mouse.button === Qt.LeftButton)
                root.surface.endMove();
        }
        onCanceled: root.surface.cancelMove()
        onDoubleClicked: root.edit()
    }

    Row {
        id: dials
        x: root.head ? 92 : 5
        y: root.head ? 79 : root.cabinet ? 106 : 11
        width: root.head ? 507 : root.width - 10
        height: root.head ? 91 : root.cabinet ? 46 : 54
        Repeater {
            model: root.controls.length
            delegate: RigDial {
                required property int index
                width: dials.width / Math.max(1, root.controls.length)
                height: dials.height
                control: root.controls[index]
                block: root.block
                editor: root.editor
                head: root.head
                cabinet: root.cabinet
                skin: root.skin
                ink: root.ink
            }
        }
    }
    Loader {
        active: root.head
        sourceComponent: Item {
            width: root.width
            height: root.height
            PlainLabel {
                x: 27
                y: 151
                width: 73
                color: root.ink
                text: qsTr("Input").toUpperCase()
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 10
                font.bold: true
            }
            Row {
                x: 2
                y: -40
                height: 32
                spacing: 2
                Icon {
                    path: RigIcons.grip
                    anchors.verticalCenter: parent.verticalCenter
                    color: root.selected ? RigIcons.mint : RigIcons.silver
                    lineWidth: 3
                }
                RigTool {
                    visible: !root.capture
                    width: 28
                    path: Icons.chevronRight
                    rotation: 180
                    tip: qsTr("Previous amplifier")
                    onClicked: root.change(-1)
                }
                RigTool {
                    labelSize: 17
                    labelColor: RigIcons.mint
                    text: root.capture ? root.captures[root.artwork] : root.circuits[root.circuit]
                    tip: root.capture ? qsTr("Choose a NAM file") : qsTr("Choose a circuit")
                    onClicked: root.modelMenu()
                }
                RigTool {
                    visible: !root.capture
                    width: 28
                    path: Icons.chevronRight
                    tip: qsTr("Next amplifier")
                    onClicked: root.change(1)
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: family.implicitWidth + 18
                    height: 23
                    radius: 5
                    color: Qt.alpha(family.color, 0.07)
                    border.color: Qt.alpha(family.color, 0.24)
                    PlainLabel {
                        id: family
                        anchors.centerIn: parent
                        color: root.capture ? RigIcons.mint : "#ffc271"
                        text: root.capture ? "Ghostnote Captures" : "Ghostnote Circuits"
                        font.pixelSize: 11
                        font.bold: true
                    }
                }
                PlainLabel {
                    width: 210
                    leftPadding: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.capture ? (root.file || qsTr("Choose a NAM file")) : [qsTr("Clean"), qsTr("Light crunch"), qsTr("Classic crunch"), qsTr("Lead"), qsTr("High gain")][root.circuit]
                    color: root.face.missing ? Theme.warning : RigIcons.silver
                    font.pixelSize: 12
                    elide: Text.ElideMiddle
                }
            }

            Row {
                anchors.right: parent.right
                y: -40
                spacing: 3
                Repeater {
                    model: ["A", "B"]
                    delegate: RigTool {
                        required property string modelData
                        text: modelData
                        selected: (root.sideB ? "B" : "A") === modelData
                        tip: qsTr("Compare %1").arg(modelData)
                        onClicked: {
                            root.select();
                            if (root.editor.abSide !== modelData)
                                root.editor.switchAB();
                        }
                    }
                }
                RigTool {
                    path: Icons.more
                    tip: qsTr("Block options")
                    onClicked: root.surface.options(root, root.width - 20, -8)
                }
            }
        }
    }

    AbstractButton {
        id: power
        visible: !root.terminal && !root.cabinet
        x: root.head ? 599 : (root.width - width) / 2
        y: root.head ? 79 : 102
        width: root.head ? 78 : 56
        height: root.head ? 91 : 58
        hoverEnabled: true
        Accessible.name: root.bypassed ? qsTr("Enable %1").arg(root.name) : qsTr("Bypass %1").arg(root.name)
        Accessible.checked: !root.bypassed
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: Accessible.name
        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            color: "transparent"
            radius: 6
            border.color: power.visualFocus ? RigIcons.mint : "transparent"
        }
        Image {
            y: root.head ? 19 : power.down ? 17 : 14
            anchors.horizontalCenter: parent.horizontalCenter
            width: root.head ? 78 : 36
            height: root.head ? 54 : 36
            source: !power.visible ? "" : root.head ? "../rig/" + root.skin + (root.bypassed ? "-off.png" : "-on.png") : "../rig/foot.png"
            mipmap: true
        }
        Rectangle {
            visible: !root.head
            anchors.horizontalCenter: parent.horizontalCenter
            width: 10
            height: 10
            radius: 5
            color: root.bypassed ? "#373e3b" : "#d9fff1"
            border.width: 2
            border.color: root.bypassed ? "#272e2b" : "#4ae3b5"
        }
        PlainLabel {
            visible: root.head
            y: 73
            width: parent.width
            color: root.ink
            text: (root.bypassed ? qsTr("Off") : qsTr("On")).toUpperCase()
            font.pixelSize: 10
            font.bold: true
            horizontalAlignment: Text.AlignHCenter
        }
        onClicked: root.toggle()
    }
    PlainLabel {
        visible: !root.head && !root.terminal && !root.cabinet
        y: 72
        width: root.width - 10
        height: 26
        anchors.horizontalCenter: parent.horizontalCenter
        text: ({
                "overdrive": "Drive",
                "delay": "Delay",
                "reverb": "Reverb"
            })[root.kind]?.toUpperCase() ?? root.name.toUpperCase()
        color: "#091517"
        font.pixelSize: 15
        font.bold: true
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 9
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    PlainLabel {
        visible: root.cabinet
        y: 62
        width: root.width
        text: root.file.match(/\d+x\d+/)?.[0]?.replace("x", "×") ?? "IR"
        horizontalAlignment: Text.AlignHCenter
        font.bold: true
        font.italic: true
        font.pixelSize: 18
        color: "#ffe8bd"
    }
    RigTool {
        visible: root.terminal || root.cabinet
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.height + 5
        text: root.cabinet && root.file ? root.file.replace(/(\d+)x(\d+).*/, "$1×$2").substring(0, 20) : root.name
        tip: root.cabinet ? qsTr("Choose an impulse response") : root.name
        onClicked: root.cabinet ? root.modelMenu() : root.edit()
    }
    AppMenu {
        id: circuitsMenu
        Instantiator {
            model: root.kind === "amp" ? root.circuits : []
            delegate: AppMenuItem {
                required property int index
                required property string modelData
                text: modelData
                chosen: root.circuit === index
                onTriggered: root.editor.setCircuit(root.block, index)
            }
            onObjectAdded: (index, object) => circuitsMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => circuitsMenu.removeItem(object)
        }
    }
}
