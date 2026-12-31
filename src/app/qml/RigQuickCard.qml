// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: card

    objectName: "rigQuickFace"
    required property RigEditor editor
    required property var portraits
    required property int block
    required property int row
    required property string kind
    required property string name
    required property bool bypassed
    readonly property bool chosen: editor.openId === block
    readonly property string missing: editor.files.missingNames[String(block)] ?? ""

    property bool movable: true
    signal menuRequested
    signal detailsRequested
    signal dragBegan
    signal dragMoved(real sceneX)
    signal dragEnded

    function select() {
        editor.current = row;
        editor.openId = block;
    }
    RigLook {
        id: look
        editor: card.editor
        block: card.block
        kind: card.kind
        name: card.name
        portraits: card.portraits
    }

    color: hover.hovered ? "#2b3036" : "#20252a"
    radius: 8
    border.width: chosen || activeFocus ? 2 : 1
    border.color: activeFocus ? RigIcons.mint : chosen ? RigIcons.amber : "#444d54"
    Rectangle {
        anchors.fill: parent
        anchors.margins: -3
        radius: card.radius + 3
        visible: card.chosen
        color: "transparent"
        border.width: 3
        border.color: Qt.alpha(card.border.color, 0.1)
    }
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: look.title
    Accessible.pressed: chosen
    Accessible.description: missing || name
    Accessible.onPressAction: select()
    Keys.onSpacePressed: editor.setBypassed(row, !bypassed)
    Keys.onReturnPressed: select()
    Keys.onEnterPressed: select()
    Keys.onMenuPressed: menuRequested()
    Keys.onDeletePressed: editor.remove(row)
    HoverHandler {
        id: hover
        cursorShape: Qt.PointingHandCursor
    }
    ToolTip.visible: hover.hovered && (title.truncated || card.missing.length > 0)
    ToolTip.text: card.missing ? qsTr("Missing: %1").arg(card.missing) : look.title
    ToolTip.delay: Theme.tipDelay
    TapHandler {
        onTapped: card.select()
        onDoubleTapped: card.detailsRequested()
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: card.menuRequested()
    }
    DragHandler {
        enabled: card.movable
        target: null
        yAxis.enabled: false
        cursorShape: Qt.ClosedHandCursor
        onActiveChanged: {
            if (active) {
                card.select();
                card.dragBegan();
            } else {
                card.dragEnded();
            }
        }
        onCentroidChanged: if (active)
            card.dragMoved(centroid.scenePosition.x)
    }
    Row {
        anchors.centerIn: parent
        opacity: card.bypassed ? 0.52 : 1
        spacing: card.width > 130 ? 8 : 4
        Icon {
            id: symbol
            anchors.verticalCenter: parent.verticalCenter
            width: card.width > 130 ? 22 : 16
            height: width
            path: look.head ? RigIcons.amp : ({
                    capture: RigIcons.overdrive,
                    compressor: RigIcons.compressor,
                    cabinet: RigIcons.cabinet,
                    overdrive: RigIcons.overdrive,
                    delay: RigIcons.delay,
                    reverb: RigIcons.reverb
                })[card.kind] ?? Icons.effectSliders
            color: look.paint
        }
        PlainLabel {
            id: title
            width: Math.min(implicitWidth, Math.max(0, card.width - symbol.width - parent.spacing - 12))
            anchors.verticalCenter: parent.verticalCenter
            text: look.title
            color: card.missing ? Theme.dangerInk : card.chosen ? RigIcons.amber : "#e1e6eb"
            font.bold: true
            font.pixelSize: card.width > 130 ? 14 : 12
            font.strikeout: card.bypassed
            elide: Text.ElideRight
        }
    }
    Repeater {
        model: 2
        delegate: Rectangle {
            required property int index
            x: index ? card.width : -width
            anchors.verticalCenter: parent.verticalCenter
            width: 7
            height: width
            radius: width / 2
            color: RigIcons.well
            border.color: RigIcons.mint
            border.width: 1.5
        }
    }
    ClipLight {
        anchors.right: parent.right
        visible: card.editor.costs.revision >= 0 && card.editor.costs.clippedOf(card.block)
        tip: card.editor.costs.clipTipOf(card.block)
        onCleared: card.editor.costs.clearClip(card.block)
    }
}
