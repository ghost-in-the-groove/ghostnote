// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

// Both fixed views share selection and a single inspector. The signal path
// keeps its own editing gestures (section moves on the strip, patching on the board).
Rectangle {
    id: root

    required property RigEditor editor
    required property var portraits
    property MeterHub meters
    signal effectsRequested

    color: "#121619"
    clip: true

    function selectInitial() {
        if (!editor || !editor.count || editor.freeView)
            return;
        if (editor.open < 0) {
            if (editor.current >= 0)
                editor.openId = editor.currentId;
            else
                editor.openId = editor.surfaceTarget("amp") || editor.surfaceTarget("capture");
        }
        editor.current = Math.max(0, editor.open);
        if (editor.open < 0)
            editor.openId = editor.currentId;
    }
    function follow() {
        if (editor && editor.current >= 0 && !editor.freeView)
            editor.openId = editor.currentId;
    }
    Component.onCompleted: selectInitial()
    Connections {
        target: root.editor
        function onBrowsingChanged() {
            if (root.editor.browsing) {
                macros.close();
                details.close();
            }
        }
        function onPlaceChanged() {
            Qt.callLater(root.selectInitial);
        }
        function onCurrentChanged() {
            Qt.callLater(root.follow);
        }
        function onOpenChanged() {
            if (root.editor.open < 0)
                details.close();
        }
    }

    Item {
        id: canvas
        width: root.width
        height: Math.max(0, root.height - inspector.height)
        clip: true
        opacity: root.editor.direct ? 0.44 : 1
        Image {
            anchors.fill: parent
            source: "../rig/grid.svg"
            sourceSize: Qt.size(18, 18)
            fillMode: Image.Tile
        }
        Loader {
            objectName: "rigStripLoader"
            anchors.fill: parent
            active: !root.editor.board
            sourceComponent: RigStrip {
                objectName: "rigStrip"
                inspecting: true
                editor: root.editor
                portraits: root.portraits
                onEffectsRequested: root.effectsRequested()
                onInputRequested: macros.open()
                onBoardRequested: root.editor.board = true
                onDetailsRequested: details.open()
            }
        }
        Loader {
            id: boardLoader
            objectName: "rigBoardLoader"
            anchors.fill: parent
            active: root.editor.board
            sourceComponent: RigBoard {
                editor: root.editor
                portraits: root.portraits
                onEffectsRequested: root.effectsRequested()
                onInputRequested: macros.open()
                onDetailsRequested: details.open()
            }
        }
    }

    Row {
        id: signalRow
        readonly property string prefix: root.editor.board ? "rigBoard" : "rig"
        x: root.width > 1100 ? 34 : 12
        y: 3
        height: 18
        spacing: 8

        ClipLight {
            objectName: signalRow.prefix + "InputClip"
            visible: root.editor.costs.inputClipped
            tip: root.editor.costs.clipTipOf(0)
            onCleared: root.editor.costs.clearClip(0)
        }
        PlainLabel {
            objectName: signalRow.prefix + "LevelText"
            visible: text.length > 0
            text: root.editor.costs.levelText
            font.pixelSize: Theme.fontCaption
            color: RigIcons.silver
            HoverHandler {
                id: levelHover
            }
            ToolTip.visible: levelHover.hovered && root.editor.costs.levelTip.length > 0
            ToolTip.text: root.editor.costs.levelTip
            ToolTip.delay: Theme.tipDelay
        }
        PlainLabel {
            objectName: signalRow.prefix + "LevelWhy"
            visible: text.length > 0
            width: Math.max(0, root.width - x - 2 * signalRow.x)
            elide: Text.ElideRight
            text: root.editor.costs.levelWhy
            color: RigIcons.amber
            font.pixelSize: Theme.fontCaption
            HoverHandler {
                id: whyHover
            }
            ToolTip.visible: whyHover.hovered && truncated
            ToolTip.text: text
            ToolTip.delay: Theme.tipDelay
        }
    }

    RigInspector {
        id: inspector
        objectName: "rigInspector"
        y: canvas.height
        width: parent.width
        available: boardLoader.item?.adding ? Math.min(170, root.height) : root.height
        editor: root.editor
        portraits: root.portraits
        onDetailsRequested: details.open()
        onMacrosRequested: macros.visible ? macros.close() : macros.open()
    }
    Popup {
        id: macros
        enter: null
        exit: null
        parent: Overlay.overlay
        anchors.centerIn: parent
        focus: true
        padding: 14
        background: Rectangle {
            radius: 9
            color: RigIcons.panel
            border.color: RigIcons.edge
        }
        contentItem: Row {
            spacing: 10
            Knob {
                objectName: "rigTrim"
                anchors.verticalCenter: parent.verticalCenter
                editor: root.editor
                parameter: root.editor.trimKnob
                value: root.editor.trimKnob.position ?? 0
                tint: RigIcons.mint
                compact: true
            }
            RigMacros {
                objectName: "rigMacros"
                height: 82
                visible: root.editor.macros.length > 0
                editor: root.editor
                tint: RigIcons.mint
            }
        }
    }
    Popup {
        id: details
        enter: null
        exit: null
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(1080, (parent?.width ?? 1080) - 36)
        height: Math.min(570, (parent?.height ?? 570) - 36)
        modal: true
        focus: true
        contentItem: Loader {
            active: details.visible && root.editor.openId > 0
            sourceComponent: EffectView {
                objectName: "rigView"
                editor: root.editor
                files: root.editor.files
                meters: root.meters
            }
        }
    }
}
