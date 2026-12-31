// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Ghostnote.App

// The model owns the pin and drop geometry. Run each lead from the edge of
// the cell to the painted enclosure, without stretching the image to the cell.
Item {
    id: card

    objectName: "rigBoardCard"
    required property RigEditor editor
    required property RigBoardModel patch
    required property var portraits
    required property int index
    required property string type
    required property int blockId
    required property string kind
    required property string name
    required property bool bypassed
    required property bool missing
    required property real cardX
    required property real cardY
    required property string speech
    required property bool clipped
    required property string clipTip
    required property bool inRange
    property string missingName
    property bool cursor
    property bool held
    property bool opened
    property bool dragging
    readonly property bool isBlock: type === "block"
    readonly property bool selected: cursor || opened || inRange || dragging
    readonly property bool router: kind === "split" || kind === "mix"

    property var routerPins: []
    function syncPins() {
        routerPins = router && patch ? patch.pinsOf(index) : [];
    }
    Component.onCompleted: syncPins()
    onIndexChanged: syncPins()
    Connections {
        target: card.patch
        enabled: card.router
        function onCablesChanged() {
            card.syncPins();
        }
    }

    signal clipCleared

    Accessible.role: Accessible.ListItem
    Accessible.name: speech
    Accessible.selected: cursor
    Accessible.focusable: true
    Accessible.focused: cursor && held

    RigLook {
        id: look
        editor: card.editor
        block: card.blockId
        kind: card.isBlock ? card.kind : card.type
        name: card.name
        portraits: card.portraits
    }

    Repeater {
        model: card.router ? 0 : 2
        delegate: Rectangle {
            required property int index
            visible: index === 0 ? card.type !== "input" : card.type !== "output"
            anchors.verticalCenter: parent.verticalCenter
            x: index === 0 ? -1 : card.width - width + 1
            width: Math.max(0, (card.width - picture.width) / 2 + 1)
            height: 2
            color: RigIcons.mint
            Rectangle {
                x: index === 0 ? parent.width - 7 : 0
                anchors.verticalCenter: parent.verticalCenter
                width: 7
                height: 7
                radius: 4
                color: RigIcons.well
                border.width: 1.5
                border.color: RigIcons.mint
            }
        }
    }

    Repeater {
        model: card.routerPins
        delegate: Shape {
            id: lead
            required property var modelData
            visible: modelData.used
            anchors.fill: parent
            ShapePath {
                strokeColor: RigIcons.mint
                strokeWidth: 2
                fillColor: "transparent"
                startX: lead.modelData.x - card.cardX
                startY: lead.modelData.y - card.cardY
                PathLine {
                    x: card.width / 2
                    y: card.height / 2
                }
            }
        }
    }

    Item {
        id: picture
        objectName: "rigBoardPortrait"
        anchors.centerIn: parent
        readonly property bool shortBox: card.kind === "delay" || card.kind === "reverb"
        readonly property real ratio: look.head ? 498 / 192 : !card.isBlock || card.router ? 1 : card.kind === "cabinet" ? 1.035 : shortBox ? 1.46 : 0.73
        width: Math.min(card.width - 6, ratio * card.height * (shortBox ? 0.67 : 1), look.head ? 205 : !card.isBlock || card.router ? 42 : 115)
        height: width / ratio
        opacity: card.bypassed ? 0.44 : 1
        Rectangle {
            anchors.fill: parent
            anchors.margins: -4
            radius: card.isBlock ? 8 : width / 2
            visible: card.selected
            color: "#15ffbf67"
            border.width: 2
            border.color: card.held && card.cursor ? RigIcons.mint : RigIcons.amber
            Rectangle {
                anchors.fill: parent
                anchors.margins: -3
                radius: parent.radius + 3
                color: "transparent"
                border.width: 3
                border.color: Qt.alpha(parent.border.color, 0.1)
            }
        }
        RigMiniature {
            visible: !card.router
            anchors.fill: parent
            skin: look.skin
            label: look.title
            plate: look.plate
            artwork: look.thumbnail
        }
        Rectangle {
            anchors.centerIn: parent
            visible: card.router
            width: 10
            height: width
            radius: width / 2
            color: RigIcons.mint
        }
    }
    PlainLabel {
        width: card.width + 12
        anchors.horizontalCenter: parent.horizontalCenter
        y: picture.y + picture.height + 7
        horizontalAlignment: Text.AlignHCenter
        font.pixelSize: card.width < 144 ? 12 : 14
        font.bold: card.isBlock
        font.strikeout: card.bypassed
        color: card.missing ? Theme.dangerInk : card.selected ? RigIcons.amber : !card.isBlock || card.bypassed ? RigIcons.silver : "#e1e6eb"
        text: card.missing ? qsTr("Missing: %1").arg(card.missingName) : look.title
        elide: Text.ElideRight
    }
    ClipLight {
        visible: card.clipped
        anchors.right: picture.right
        y: picture.y
        tip: card.clipTip
        onCleared: card.clipCleared()
    }
}
