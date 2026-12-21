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
        ConsoleSlider {
            id: control
            required property var modelData
            readonly property int place: modelData.place
            readonly property real stored: local.openValues[place] ?? modelData.initial
            readonly property real shown: pressed ? local.valueAt(place, value) : stored
            readonly property string display: local.formatValue(place, shown)
            objectName: "consoleParameter" + root.strip.channel + "_" + place
            height: 28
            width: root.width
            tint: root.strip.hue
            label: modelData.name
            readoutWidth: amount.width
            origin: modelData.min < 0 && modelData.max > 0 ? local.share(place, 0) : 0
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
            onMenuRequested: {
                const fx = local.document.trackEffectParameters(root.strip.channel)
                    .find(e => e.effectId === root.effectId);
                const p = fx?.parameters[place];
                if (p?.active)
                    root.strip.desk.automate(root.strip.channel, p.name, root.effectId);
            }
            TapHandler { onDoubleTapped: local.commit(control.place, control.modelData.initial) }
            ToolTip.visible: hovered && !pressed
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: Accessible.name
            PlainLabel {
                id: amount
                anchors.right: parent.right
                anchors.rightMargin: control.inset
                width: Math.min(implicitWidth, control.width * 0.52)
                height: control.textHeight
                padding: 0
                text: control.display
                verticalAlignment: Text.AlignVCenter
                horizontalAlignment: Text.AlignRight
                font.pixelSize: Theme.fontCaption
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 9
                color: Theme.ink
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
