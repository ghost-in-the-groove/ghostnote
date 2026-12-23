// SPDX-License-Identifier: AGPL-3.0-or-later
// The open effect in a small place (ADR-0484): its switch, its name and its
// preset, A and B, its drawing with the room that is left, and its controls in
// pages, all of it in sight at once. Low and wide, the drawing goes beside the
// controls; low and narrow, everything is a size smaller.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    property MeterHub meters: null
    property string chainPoint
    property color tint: Theme.accent
    property bool wide: false
    property bool small: false
    readonly property bool on: !editor.openBypassed
    readonly property int gap: small || wide ? 4 : 6
    /// Where the controls start beside the drawing.
    readonly property int split: Math.min(Theme.scaled(330), Math.max(Theme.scaled(272), Math.round(width * 0.56)))
    signal removed()
    signal fullAsked()

    Accessible.role: Accessible.Pane
    Accessible.name: editor.openName

    // ---- What it is -----------------------------------------------------------
    Item {
        id: head
        width: root.wide ? root.width - root.split - 14 : root.width
        height: Theme.scaled(root.small ? 28 : 36)

        ConsoleButton {
            id: power
            // A click turns it on or off; held down, it is so until it is let go.
            property bool was: false
            property bool acted: false
            objectName: "effectPanePower"
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.scaled(root.small ? 26 : 32)
            height: width
            path: Icons.power
            tint: root.tint
            wash: Qt.alpha(root.tint, 0.26)
            rounding: Theme.radiusCard
            checked: root.on
            hint: checked ? qsTr("Turn %1 off; hold it to hear the difference").arg(root.editor.openName)
                          : qsTr("Turn %1 on; hold it to hear the difference").arg(root.editor.openName)
            background: Rectangle {
                radius: power.rounding
                color: power.checked ? power.wash : Theme.hover
                border.width: power.visualFocus ? 2 : power.hovered ? 1 : 0
                border.color: power.visualFocus ? Theme.accentInk : Qt.alpha(root.tint, 0.6)
            }
            onPressedChanged: {
                if (pressed) {
                    acted = true;
                    was = root.on;
                    root.editor.setOpenBypassed(was);
                    hold.restart();
                } else if (!hold.running) {
                    root.editor.setOpenBypassed(!was);
                }
            }
            onCanceled: root.editor.setOpenBypassed(!was)
            // Clicked without a press: a screen reader.
            onClicked: {
                if (!acted)
                    root.editor.setOpenBypassed(root.on);
                acted = false;
            }
            Timer {
                id: hold
                interval: 380
            }
        }
        PlainLabel {
            id: title
            objectName: "effectPaneName"
            x: power.width + 9
            y: root.small ? (parent.height - height) / 2 : 0
            width: Math.min(implicitWidth, tools.x - x - 8)
            height: Theme.scaled(root.small ? 18 : 19)
            padding: 0
            text: root.editor.openName
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: root.small ? Theme.fontBody : Theme.fontTitle
            font.weight: Font.DemiBold
            color: root.on ? Theme.ink : Theme.inkSoft
        }
        ConsoleButton {
            id: preset
            objectName: "effectPanePreset"
            x: root.small ? title.x + title.width + 6 : title.x - 4
            y: root.small ? (parent.height - height) / 2 : title.height + 1
            width: Math.min(implicitWidth, tools.x - x - 6)
            visible: root.editor.presetsOffered && width > 40
            implicitHeight: Theme.scaled(16)
            leftPadding: 4
            rightPadding: 4
            rounding: 4
            implicitWidth: Math.ceil(words.advanceWidth(text)) + 26
            text: root.editor.openPreset.length === 0 ? qsTr("Presets")
                  : root.editor.openPresetEdited ? qsTr("%1 (changed)").arg(root.editor.openPreset) : root.editor.openPreset
            hint: qsTr("Presets of %1").arg(root.editor.openName)
            ink: hovered ? Theme.ink : Theme.inkSoft
            textSize: Theme.fontCaption
            contentItem: Row {
                spacing: 3
                PlainLabel {
                    width: Math.min(implicitWidth, preset.width - 24)
                    height: preset.height
                    padding: 0
                    tells: false
                    text: preset.text
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: preset.textSize
                    color: preset.ink
                }
                Icon {
                    width: 12
                    height: 12
                    anchors.verticalCenter: parent?.verticalCenter
                    path: Icons.chevronDown
                    color: preset.ink
                }
            }
            FontMetrics {
                id: words
                font.pixelSize: preset.textSize
            }
            onClicked: {
                presets.active = true;
                presets.item.open();
            }
        }
        Row {
            id: tools
            parent: root.wide ? strip : head
            x: parent ? parent.width - width : 0
            anchors.verticalCenter: parent?.verticalCenter
            spacing: 4
            Rectangle {
                visible: root.editor.presetsOffered
                width: sides.width + 4
                height: Theme.scaled(26)
                radius: 7
                color: Theme.bar
                Accessible.role: Accessible.Grouping
                Accessible.name: qsTr("Two settings to compare")
                Row {
                    id: sides
                    x: 2
                    y: 2
                    Repeater {
                        model: ["A", "B"]
                        ConsoleButton {
                            required property string modelData
                            objectName: "effectPaneSide" + modelData
                            width: Theme.scaled(24)
                            height: Theme.scaled(22)
                            implicitHeight: height
                            rounding: 5
                            text: modelData
                            hint: checked ? qsTr("Setting %1 of two").arg(modelData) : qsTr("Switch to setting %1").arg(modelData)
                            ink: Theme.inkSoft
                            inkOn: Theme.ink
                            wash: Theme.pressed
                            checked: root.editor.abSide === modelData
                            onClicked: {
                                if (!checked)
                                    root.editor.switchAB();
                            }
                        }
                    }
                }
            }
            ConsoleButton {
                id: more
                objectName: "effectPaneMore"
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(24)
                height: Theme.scaled(28)
                path: Icons.more
                hint: qsTr("More for %1").arg(root.editor.openName)
                onClicked: {
                    actions.active = true;
                    actions.item.popup(more, 0, more.height + 2);
                }
            }
        }
        Loader {
            id: presets
            active: false
            sourceComponent: EffectPresetPopup {
                parent: preset
                y: preset.height + 2
                editor: root.editor
            }
        }
        Loader {
            id: actions
            active: false
            sourceComponent: AppMenu {
                AppMenuItem {
                    text: qsTr("All its settings")
                    onTriggered: root.fullAsked()
                }
                AppMenuItem {
                    text: root.editor.abSide === "A" ? qsTr("Copy A to B") : qsTr("Copy B to A")
                    shown: root.editor.presetsOffered
                    onTriggered: root.editor.copyAB()
                }
                AppMenuItem {
                    text: qsTr("Reset")
                    enabled: !root.editor.openAtDefaults
                    onTriggered: root.editor.resetOpen()
                }
                AppMenuItem {
                    text: qsTr("Remove")
                    onTriggered: root.removed()
                }
            }
        }
    }

    // ---- What it does ------------------------------------------------------------
    EffectFace {
        id: face
        objectName: "effectPaneFace"
        y: head.height + root.gap
        width: head.width
        height: Math.max(0, root.wide ? root.height - y
                                      : root.height - y - root.gap - controls.height
                                        - (strip.height > 0 ? strip.height + root.gap : 0))
        editor: root.editor
        meters: root.meters
        chainPoint: root.chainPoint
        tint: root.tint
        lit: controls.pointed
    }

    // ---- Its controls ----------------------------------------------------------------
    Item {
        id: strip
        x: root.wide ? root.width - root.split : 0
        y: root.wide ? 0 : face.y + face.height + root.gap
        width: root.wide ? root.split : root.width
        height: root.wide ? head.height : tabs.implicitHeight
        EffectTabs {
            id: tabs
            objectName: "effectPaneTabs"
            y: (parent.height - height) / 2
            width: parent.width - (root.wide ? tools.width + 8 : 0)
            height: implicitHeight
            editor: root.editor
            bands: face.bands
            tint: root.tint
            small: root.small || root.wide
        }
    }
    EffectControls {
        id: controls
        objectName: "effectPaneControls"
        x: strip.x
        y: root.wide ? head.height + Math.max(0, (root.height - head.height - height) / 2) : root.height - height
        width: strip.width
        height: implicitHeight
        opacity: root.on ? 1 : 0.6
        editor: root.editor
        page: tabs.page
        tint: root.tint
        small: root.small
        lit: face.touched
    }
}
