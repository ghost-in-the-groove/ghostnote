// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: root

    required property MeterHub hub
    required property string point
    property bool active: true
    property bool example: false
    readonly property bool master: point === "master"
    property bool stereo: master || MixerStyle.stereo
    property int design: master ? 0 : MixerStyle.meter
    property bool showTitle: true
    property bool compact: false
    property bool showReset: true
    function clearPeak() {
        bars.clearPeak();
    }
    Component { id: menu; MixerMenu {} }
    TapHandler {
        enabled: !root.master && !root.example
        acceptedButtons: Qt.RightButton
        onTapped: root.openMenu()
    }
    readonly property bool clipped: bars.peak >= 0
    readonly property string peakText: isFinite(bars.peak) ? qsTr("%1 dBFS").arg(bars.peak.toFixed(1)) : "–"
    readonly property string levelText: isFinite(bars.level) ? qsTr("%1 dBFS").arg(bars.level.toFixed(1)) : "–"

    implicitHeight: master ? (compact ? Theme.scaled(22) : Theme.scaled(40)) : 14
    Accessible.ignored: example
    activeFocusOnTab: !example && !master
    Accessible.role: master ? Accessible.Indicator : Accessible.Button
    /// Under it for the keyboard (`under`), at the pointer for the mouse.
    function openMenu(under = false) {
        if (master || example)
            return;
        const opened = menu.createObject(root, { dial: false });
        if (under)
            opened.popup(root, 0, root.height);
        else
            opened.popup();
    }
    Keys.onSpacePressed: openMenu(true)
    Keys.onReturnPressed: openMenu(true)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu) {
            openMenu(true);
            event.accepted = true;
        }
    }
    Accessible.onPressAction: openMenu(true)
    Rectangle {
        anchors.fill: parent
        visible: root.activeFocus
        color: "transparent"
        border.color: Theme.accentInk
        radius: 3
    }
    Accessible.name: root.master
                     ? qsTr("Master level %1, peak %2").arg(levelText).arg(peakText)
                     : qsTr("Level %1, peak %2").arg(levelText).arg(peakText)

    Loader {
        id: title

        active: root.master && root.showTitle
        anchors.verticalCenter: parent.verticalCenter
        sourceComponent: Row {
            spacing: 6
            Icon {
                visible: root.width >= 460
                path: Icons.sound
                color: Theme.accentInk
                anchors.verticalCenter: parent.verticalCenter
            }
            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Master")
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: Theme.ink
            }
        }
    }

    TrackPeak {
        id: bars

        objectName: root.master ? "tracksMasterPeak" : "trackPeak"
        x: root.master ? (title.width > 0 ? title.width + 24 : 14) : 0
        y: root.master ? (root.compact ? Math.round((root.height - height) / 2) : 4) : (root.height - height) / 2
        width: Math.max(0, (reset.visible ? reset.x : root.width) - x - (root.master ? (reset.visible ? 8 : 2) : 5))
        height: root.master ? (root.compact ? Math.min(14, Math.max(10, root.height - 4)) : 18) : Math.min(10, Math.max(6, root.height - 2))
        stereo: root.stereo
        dots: root.design === 1
        Component.onCompleted: {
            if (root.example)
                preview();
        }
        opacity: dots ? 0 : 1
        hub: root.hub
        point: root.point
        active: root.active
        track: Theme.faint
        colour: Theme.success
        warning: Theme.solo
        hot: Theme.danger
        marker: root.clipped ? Theme.dangerInk : Theme.ink
    }

    Loader {
        active: bars.dots
        x: bars.x
        y: bars.y
        width: bars.width
        height: bars.height
        sourceComponent: Item {
            Repeater {
                model: root.stereo ? 2 : 1
                delegate: Item {
                    id: strip

                    required property int index
                    width: parent.width
                    height: root.stereo ? parent.height / 2 : parent.height
                    y: index * height
                    readonly property real level: !root.stereo ? Math.max(bars.leftLevel, bars.rightLevel)
                                                             : index ? bars.rightLevel : bars.leftLevel
                    readonly property real peak: !root.stereo ? Math.max(bars.heldLeft, bars.heldRight)
                                                            : index ? bars.heldRight : bars.heldLeft
                    readonly property int count: Math.max(4, Math.floor(width / 6))
                    Repeater {
                        model: strip.count
                        Rectangle {
                            required property int index
                            readonly property real db: -60 + 66 * (index + 0.5) / strip.count
                            width: root.stereo ? 4 : 5
                            height: width
                            radius: width / 2
                            y: (parent.height - height) / 2
                            x: index * (parent.width - width) / (strip.count - 1)
                            color: index === Math.min(strip.count - 1, Math.floor((strip.peak + 60) * strip.count / 66))
                                   ? bars.marker : db > strip.level ? bars.track
                                   : db >= 0 ? bars.hot : db >= -6 ? bars.warning : bars.colour
                        }
                    }
                }
            }
        }
    }

    Loader {
        active: root.master
        x: bars.x
        y: bars.y
        width: bars.width
        height: bars.height
        sourceComponent: Item {
            Shape {
                anchors.fill: parent
                visible: width > 128 && !root.compact
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeWidth: 18
                    strokeColor: Theme.bar
                    strokeStyle: ShapePath.DashLine
                    capStyle: ShapePath.FlatCap
                    dashPattern: [1 / 18, Math.max(1, bars.width / 64 - 1) / 18]
                    startX: 0
                    startY: 9
                    PathLine { x: bars.width; y: 9 }
                }
            }
            Column {
                anchors.right: parent.left
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                Repeater {
                    model: [qsTr("L"), qsTr("R")]
                    PlainLabel {
                        required property string modelData
                        text: modelData
                        font.pixelSize: root.compact ? 8 : 9
                        color: Theme.inkSoft
                    }
                }
            }
            Repeater {
                model: parent.width >= 320 ? [-60, -48, -36, -24, -18, -12, -6, 0, 6]
                                           : parent.width >= 150 ? [-60, -36, -12, 0, 6] : [-60, 0]
                PlainLabel {
                    required property int modelData
                    visible: parent.width > 54 && !root.compact && root.height >= 34
                    x: (modelData + 60) / 66 * parent.width - width / 2
                    y: parent.height + 1
                    text: modelData > 0 ? "+" + modelData : modelData
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                }
            }
        }
    }

    AbstractButton {
        id: reset

        objectName: root.master ? "masterPeakReset" : ""
        visible: root.showReset
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: root.master
               ? (root.width >= 260 ? Theme.scaled(118)
                                    : root.width >= 140 ? Theme.scaled(72) : Theme.scaled(46))
               : 16
        height: root.master ? (root.compact ? Math.min(Theme.control, root.height - 2) : Theme.control) : root.height
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.name: qsTr("Reset peak %1").arg(root.peakText)
        ToolTip.visible: hovered || visualFocus
        ToolTip.text: qsTr("Level %1, peak %2").arg(root.levelText).arg(root.peakText) + "\n" + Accessible.name
        onClicked: bars.clearPeak()
        background: Rectangle {
            radius: 3
            color: root.clipped ? Theme.danger : root.master ? Theme.surface : Theme.faint
            border.width: reset.visualFocus || reset.hovered ? 1 : 0
            border.color: Theme.ink
        }
        contentItem: PlainLabel {
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: root.master
                  ? (root.clipped ? "! " : "") + (root.width >= 260
                        ? qsTr("Peak %1").arg(root.peakText) + "  ×"
                        : root.width >= 140 ? root.peakText
                                            : (isFinite(bars.peak) ? bars.peak.toFixed(1) : "–"))
                  : root.clipped ? "!" : root.hub && root.hub.running && !bars.live ? "–" : ""
            color: root.clipped ? Theme.tintText : Theme.ink
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
        }
    }
}
