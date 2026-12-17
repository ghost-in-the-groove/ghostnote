// SPDX-License-Identifier: AGPL-3.0-or-later
// Combined track volume fader with a live peak meter behind its stationary
// value thumb, a held peak marker and a clickable clip/reset badge.
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import Ghostnote.App

Item {
    id: root

    required property real stored
    required property MeterHub hub
    required property string point
    property bool active: true
    property bool example: false
    property bool stereo: point === "master" || MixerStyle.stereo
    property color tint: Theme.accent
    property real from: 0
    property real to: 1
    property real stepSize: 0.01
    property string tip
    property string popupObjectName: "trackVolumePopup"
    property string percentObjectName: "trackVolumePercent"
    property string percentAccessibleName: qsTr("Track volume (%)")
    property bool showReset: true
    readonly property real value: slider.value
    readonly property bool clipped: bars.peak >= 0
    readonly property string peakText: isFinite(bars.peak) ? qsTr("%1 dBFS").arg(bars.peak.toFixed(1)) : "–"
    readonly property string levelText: isFinite(bars.level) ? qsTr("%1 dBFS").arg(bars.level.toFixed(1)) : "–"
    readonly property string volumeSummary: root.tip.length > 0
                                          ? root.tip
                                          : qsTr("Volume %1 %").arg(Math.round(slider.value * 100))
    readonly property string meterSummary: !bars.live && !isFinite(bars.peak)
                                         ? qsTr("silent")
                                         : (root.clipped
                                            ? qsTr("level %1, peak %2, clipped").arg(root.levelText).arg(root.peakText)
                                            : qsTr("level %1, peak %2").arg(root.levelText).arg(root.peakText))

    signal preview(real volume)
    signal commit(real volume)

    function clearPeak() {
        bars.clearPeak();
    }

    implicitWidth: 120
    implicitHeight: 26

    T.Slider {
        id: slider

        objectName: "trackMeterFaderSlider"
        x: 0
        y: 0
        width: Math.max(0, root.width - (reset.visible ? reset.width + 4 : 0))
        height: root.height
        from: root.from
        to: root.to
        stepSize: root.stepSize
        value: drag.pressed ? drag.shown : root.stored
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        opacity: root.enabled ? 1.0 : 0.38
        Accessible.name: qsTr("%1, %2").arg(root.volumeSummary).arg(root.meterSummary)

        // Keyboard steps commit one step at a time (ADR-0235).
        onMoved: {
            root.preview(value);
            if (!pressed)
                root.commit(value);
        }
        onPressedChanged: {
            if (!pressed)
                root.commit(value);
        }
        Keys.onReturnPressed: entry.open()
        Keys.onEnterPressed: entry.open()
        Keys.onPressed: event => {
            if (event.key === Qt.Key_F2) {
                event.accepted = true;
                entry.open();
            }
        }

        ToolTip.visible: !entry.visible && (drag.pressed || slider.hovered || slider.visualFocus)
        ToolTip.delay: drag.pressed ? 0 : Theme.tipDelay
        ToolTip.text: root.volumeSummary

        background: Item {
            x: slider.leftPadding
            y: slider.topPadding
            width: slider.availableWidth
            height: slider.availableHeight

            Rectangle {
                id: frame

                x: 0
                y: Math.round((parent.height - height) / 2)
                width: parent.width
                height: Math.max(12, parent.height - 4)
                radius: 3
                color: Theme.bar
                border.width: slider.visualFocus ? 2 : 1
                border.color: slider.visualFocus ? Theme.accentInk : Theme.line

                TrackPeak {
                    id: bars

                    objectName: "trackMeterFaderPeak"
                    x: 2
                    y: 2
                    width: Math.max(0, parent.width - 4)
                    height: Math.max(6, parent.height - 8)
                    stereo: root.stereo
                    dots: false
                    Component.onCompleted: {
                        if (root.example)
                            preview();
                    }
                    hub: root.hub
                    point: root.point
                    active: root.active
                    track: Theme.faint
                    colour: Theme.success
                    warning: Theme.solo
                    hot: Theme.danger
                    marker: root.clipped ? Theme.dangerInk : Theme.ink
                }

                // Separate stationary value rail so the set volume span remains
                // legible by position and geometry even when loud signal fills behind it.
                Rectangle {
                    id: valueRail

                    x: 2
                    y: parent.height - 5
                    width: Math.max(0, parent.width - 4)
                    height: 3
                    radius: 1.5
                    color: Theme.faint

                    Rectangle {
                        width: Math.max(0, Math.min(parent.width, slider.visualPosition * parent.width))
                        height: parent.height
                        radius: parent.radius
                        color: root.tint
                    }
                }
            }
        }

        // Protruding haloed thumb with centre notch: readable against any meter
        // colour without relying on hue.
        handle: Rectangle {
            id: thumb

            objectName: "trackMeterFaderThumb"
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
            y: slider.topPadding + (slider.availableHeight - height) / 2
            width: 10
            height: Math.min(28, Math.max(14, slider.height))
            radius: 3
            color: Theme.ink
            border.color: Theme.surface
            border.width: 2

            Rectangle {
                width: 2
                height: Math.max(4, parent.height - 8)
                anchors.centerIn: parent
                radius: 1
                color: Theme.surface
            }
        }

        MouseArea {
            id: drag

            property real shown: root.stored
            property real origin: root.stored
            property real start: 0
            property bool dragged: false

            anchors.fill: parent
            cursorShape: Qt.SizeHorCursor
            onPressed: mouse => {
                origin = root.stored;
                shown = origin;
                start = mouse.x;
                dragged = false;
            }
            onPositionChanged: mouse => {
                if (!pressed || (!dragged && Math.abs(mouse.x - start) < 2))
                    return;
                dragged = true;
                const pos = (mouse.x - slider.handle.width / 2) / Math.max(1, width - slider.handle.width);
                shown = slider.valueAt(Math.max(0, Math.min(1, pos)));
                root.preview(shown);
            }
            onReleased: {
                if (dragged)
                    root.commit(shown);
                else
                    entry.open();
            }
            onCanceled: {
                root.preview(origin);
            }
        }

        Popup {
            id: entry

            objectName: root.popupObjectName
            x: parent.width >= width ? (parent.width - width) * slider.position : 0
            y: -height
            margins: 4
            padding: 2
            focus: true
            onOpened: {
                amount.text = Math.round(slider.value * 100).toString();
                amount.forceActiveFocus();
                amount.selectAll();
            }
            background: Rectangle {
                color: Theme.surface
                radius: Theme.radiusSmall
                border.color: root.tint
            }
            contentItem: Field {
                id: amount

                objectName: root.percentObjectName
                implicitWidth: Theme.scaled(78)
                maximumLength: 3
                validator: IntValidator { bottom: 0; top: 100 }
                Accessible.name: root.percentAccessibleName
                onAccepted: {
                    root.commit(Number.fromLocaleString(Qt.locale(), text) / 100);
                    entry.close();
                }
                Keys.onEscapePressed: entry.close()
                PlainLabel {
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: "%"
                    color: Theme.inkSoft
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
    }

    AbstractButton {
        id: reset

        objectName: "trackMeterFaderReset"
        visible: root.showReset
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: 16
        height: Math.max(20, root.height - 2)
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.Button
        Accessible.name: root.clipped
                         ? qsTr("Clipped at %1, reset peak").arg(root.peakText)
                         : qsTr("Reset peak %1").arg(root.peakText)
        ToolTip.visible: hovered || visualFocus
        ToolTip.text: qsTr("Level %1, peak %2").arg(root.levelText).arg(root.peakText) + "\n" + Accessible.name
        onClicked: root.clearPeak()

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: 3
            color: root.clipped ? Theme.danger : Theme.faint
            border.width: root.clipped ? 2 : (reset.visualFocus || reset.hovered ? 1 : 0)
            border.color: root.clipped ? Theme.dangerInk : (reset.visualFocus ? Theme.accentInk : Theme.ink)
        }
        contentItem: PlainLabel {
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: root.clipped ? "!" : (root.hub && root.hub.running && !bars.live ? "–" : "")
            color: root.clipped ? Theme.tintText : Theme.ink
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
        }
    }
}
