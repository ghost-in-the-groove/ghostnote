// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import Ghostnote.App

// Only the unfolded insert of a visible strip owns a parameter editor. Its
// identity is independent of the inspector and of the other open tracks.
Column {
    id: root
    required property var strip
    required property int effectId
    required property int row
    objectName: "consoleSideControls" + strip.channel
    function bindEffect() {
        local.pinnedTrack = strip.channel;
        local.openId = effectId;
    }
    Component.onCompleted: bindEffect()
    EffectChainEditor {
        id: local
        document: root.strip.desk.editor.document
    }
    Repeater {
        model: {
            const result = [];
            for (const section of local.openSections) {
                if (!section.expert)
                    result.push(...section.parameters);
            }
            return result.slice(0, 5);
        }
        T.Slider {
            id: control
            required property var modelData
            readonly property int place: modelData.place
            readonly property real stored: local.openValues[place] ?? modelData.initial
            readonly property real shown: pressed ? local.valueAt(place, value) : stored
            readonly property string display: local.formatValue(place, shown)
            objectName: "consoleParameter" + root.strip.channel + "_" + place
            height: 28
            width: root.width
            padding: 0
            focusPolicy: Qt.StrongFocus
            hoverEnabled: true
            Accessible.name: modelData.name + " " + display
            stepSize: modelData.steps > 1 ? 1 / (modelData.steps - 1) : 0.01
            snapMode: modelData.steps > 1 ? T.Slider.SnapAlways : T.Slider.NoSnap
            Binding on value {
                when: !control.pressed
                value: local.share(control.place, control.stored)
                restoreMode: Binding.RestoreNone
            }
            property bool moving: false
            onMoved: {
                const v = local.valueAt(place, value);
                if (pressed) {
                    moving = true;
                    local.preview(place, v);
                } else {
                    local.commit(place, v);
                }
            }
            onPressedChanged: {
                if (!pressed && moving) {
                    moving = false;
                    local.commit(place, local.valueAt(place, value));
                }
            }
            Component.onDestruction: {
                if (moving)
                    local.endPreview(place);
            }
            function automate() {
                const fx = local.document.trackEffectParameters(root.strip.channel)
                    .find(e => e.effectId === root.effectId);
                const p = fx?.parameters[place];
                if (p?.active)
                    root.strip.desk.automate(root.strip.channel, p.name, root.effectId);
            }
            Keys.onMenuPressed: automate()
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: control.automate()
            }
            TapHandler { onDoubleTapped: local.commit(control.place, control.modelData.initial) }
            ToolTip.visible: hovered && !pressed
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: Accessible.name
            handle: Item { width: 0 }
            background: Rectangle {
                color: control.hovered ? Theme.hover : Theme.desk
                border.color: control.visualFocus ? Theme.accentInk : "transparent"
                PlainLabel {
                    x: 5
                    width: Math.max(0, amount.x - 8)
                    height: parent.height - 3
                    padding: 0
                    text: control.modelData.name
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontCaption
                    color: Theme.ink
                }
                PlainLabel {
                    id: amount
                    anchors.right: parent.right
                    anchors.rightMargin: 5
                    width: Math.min(implicitWidth, parent.width * 0.52)
                    height: parent.height - 3
                    padding: 0
                    text: control.display
                    verticalAlignment: Text.AlignVCenter
                    horizontalAlignment: Text.AlignRight
                    font.pixelSize: Theme.fontCaption
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 9
                    color: Theme.ink
                }
                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 3
                    color: Theme.line
                    Rectangle {
                        width: parent.width * control.position
                        height: parent.height
                        color: root.strip.hue
                    }
                }
            }
        }
    }
    ConsoleButton {
        width: parent.width
        small: true
        text: qsTr("Full editor")
        path: Icons.knob
        onClicked: {
            root.strip.desk.inspect(root.strip.channel, root.row);
            root.strip.desk.changeMode(2);
        }
    }
}
