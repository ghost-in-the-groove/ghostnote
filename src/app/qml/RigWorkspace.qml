// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root
    required property RigEditor editor
    property var portraits: ({})
    property MeterHub meters
    property bool expanded: false
    signal effectsRequested
    function inspect() {
        details.open();
    }
    function trim() {
        level.open();
    }
    function snapshot() {
        return surface.remember();
    }
    function resume(state) {
        if (state) {
            surface.sync()
            surface.recall(state)
        }
    }

    Item {
        id: workspace
        parent: root.expanded && root.Window.window ? root.Window.window.contentItem : root
        anchors.fill: parent
        z: root.expanded ? 100 : 0
        visible: root.visible
        RigSurface {
            id: surface
            anchors.fill: parent
            editor: root.editor
            workspace: root
        }

        Palette {
            x: 14
            width: layout.width + 10
            Row {
                id: layout
                anchors.centerIn: parent
                spacing: 2
                RigTool {
                    objectName: "rigArrange"
                    path: RigIcons.arrange
                    tip: qsTr("Arrange")
                    onClicked: surface.arrange()
                }
                RigTool {
                    objectName: "rigRestore"
                    path: RigIcons.restore
                    tip: qsTr("Restore")
                    onClicked: surface.restore()
                }
                RigTool {
                    objectName: "rigGrid"
                    path: RigIcons.grid
                    tip: qsTr("Grid")
                    selected: surface.grid
                    onClicked: surface.grid = !surface.grid
                }
            }
        }
        PlainLabel {
            visible: workspace.width > 830
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 25
            color: RigIcons.silver
            font.pixelSize: Theme.fontSmall
            text: surface.highlighted >= 0 ? qsTr("Insert on this cable") : qsTr("Right-click to add · Drag to move")
        }

        Palette {
            anchors.right: parent.right
            anchors.rightMargin: 14
            width: zoomTools.width + 10
            Row {
                id: zoomTools
                anchors.centerIn: parent
                spacing: 2
                RigTool {
                    visible: workspace.width > 385
                    path: Icons.minus
                    tip: qsTr("Zoom out")
                    onClicked: surface.scaleBy(1 / 1.12)
                }
                RigTool {
                    objectName: "rigZoom"
                    text: Math.round(surface.zoom * 100) + " %"
                    tip: qsTr("Zoom")
                    onClicked: zoomMenu.popup()
                    AppMenu {
                        id: zoomMenu
                        AppMenuItem {
                            text: qsTr("Show all")
                            onTriggered: surface.fit()
                        }
                        Instantiator {
                            model: [50, 75, 100, 125, 150, 200]
                            delegate: AppMenuItem {
                                required property int modelData
                                text: modelData + " %"
                                chosen: Math.round(surface.zoom * 100) === modelData
                                onTriggered: surface.scaleAt(modelData / 100, surface.width / 2, surface.room / 2)
                            }
                            onObjectAdded: (index, object) => zoomMenu.insertItem(index + 1, object)
                            onObjectRemoved: (index, object) => zoomMenu.removeItem(object)
                        }
                    }
                }
                RigTool {
                    visible: workspace.width > 385
                    path: Icons.plus
                    tip: qsTr("Zoom in")
                    onClicked: surface.scaleBy(1.12)
                }
                RigTool {
                    path: root.expanded ? RigIcons.collapse : RigIcons.expand
                    tip: root.expanded ? qsTr("Exit full screen") : qsTr("Expand rig")
                    onClicked: {
                        root.expanded = !root.expanded;
                        surface.forceActiveFocus();
                        Qt.callLater(surface.fit);
                    }
                }
            }
        }
        Popup {
            id: details
            parent: Overlay.overlay
            anchors.centerIn: parent
            width: Math.min(1080, (parent?.width ?? 1080) - 36)
            height: Math.min(570, (parent?.height ?? 570) - 36)
            modal: true
            focus: true
            Overlay.modal: Rectangle {
                color: Theme.scrim
            }
            background: Rectangle {
                radius: Theme.radiusSheet
                color: Theme.surface
                border.color: Theme.line
            }
            contentItem: Loader {
                active: details.visible && root.editor.openId > 0
                sourceComponent: EffectView {
                    editor: root.editor
                    files: root.editor.files
                    meters: root.meters
                }
            }
            Connections {
                target: root.editor
                function onOpenChanged() {
                    if (root.editor.openId === 0)
                        details.close();
                }
            }
        }
        Popup {
            id: level
            anchors.centerIn: parent
            focus: true
            contentItem: Knob {
                editor: root.editor
                parameter: root.editor.trimKnob
                value: root.editor.trimKnob.position ?? 0
                tint: Theme.accent
            }
        }
    }

    component Palette: Rectangle {
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 12
        color: RigIcons.panel
        border.color: RigIcons.edge
        radius: 9
        height: 42
    }
}
