// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's sound at a glance, in the song panel (ADR-0413): a small curve of
// its equalisers, the gain its dynamics take off, and what it sends to the
// reverb and delay buses. Each is a door: the curve opens its equaliser in the
// Effects tab, the meter the effect that reduces most, a send the control of
// that bus. A track with none of these shows nothing and takes no room.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    /// The track whose card it is; one card follows the track shown, so that
    /// no card is made for each track.
    required property int track
    required property color hue
    /// The window's meters; none, no meter reads.
    property MeterHub meters: null
    /// Whether it is in sight: its panel open and its tab shown. Shut, it
    /// reads nothing, asks the meters for nothing and costs nothing.
    property bool open: true

    /// An effect of the track's chain was asked for.
    signal effectRequested(int effectId)
    /// A send of the track was asked for: "reverb" or "delay".
    signal sendRequested(string bus)

    readonly property bool shows: reader.shows
    /// The curve and the meter, with their doors, and the sends under them.
    readonly property bool hasTop: reader.hasCurve || reader.hasDynamics
    readonly property bool hasSends: reader.reverbSend > 0 || reader.delaySend > 0
    /// The effect the meter's door opens: the one that reduces most, or the
    /// first dynamics effect while none has.
    readonly property int reducingId: reduction.lead !== 0 ? reduction.lead : reader.dynamicsId

    implicitHeight: shows ? column.implicitHeight : 0
    height: implicitHeight
    // A track with nothing to show takes no room in the column it is in.
    visible: reader.shows

    TrackCardReader {
        id: reader

        objectName: "trackCardReader"
        document: root.document
        track: root.track
        active: root.open
    }

    component Door: AbstractButton {
        id: door

        implicitHeight: 40
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.Button

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: Qt.alpha(root.hue, door.hovered || door.pressed ? (Theme.dark ? 0.30 : 0.20)
                                                                   : (Theme.dark ? 0.16 : 0.10))
            border.width: door.visualFocus ? 2 : door.hovered ? 1 : 0
            border.color: door.visualFocus ? Theme.accentInk : Qt.alpha(root.hue, 0.7)
            Behavior on color {
                ColorAnimation {
                    duration: Theme.quick
                }
            }
        }
    }

    ColumnLayout {
        id: column

        width: parent.width
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            visible: root.hasTop
            spacing: 6

            // The equalisers added up.
            Door {
                id: curveDoor

                objectName: "trackCardCurve"
                visible: reader.hasCurve
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Accessible.name: qsTr("%1. Open the equaliser").arg(reader.curveWords)
                ToolTip.text: qsTr("Equaliser: open it in the Effects tab")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                onClicked: root.effectRequested(reader.equaliserId)

                PlainLabel {
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("EQ", "equaliser")
                    font.pixelSize: Theme.fontCaption
                    font.weight: Font.DemiBold
                    color: Theme.inkSoft
                    Accessible.ignored: true
                }
                TrackCurve {
                    objectName: "trackCardCurveDisplay"
                    x: 34
                    y: 6
                    width: parent.width - 42
                    height: parent.height - 12
                    card: reader
                    grid: Qt.alpha(Theme.inkSoft, 0.5)
                    curve: root.hue
                    area: Qt.alpha(root.hue, 0.28)
                }
            }

            // What the dynamics take off together.
            Door {
                id: reductionDoor

                objectName: "trackCardReduction"
                visible: reader.hasDynamics
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Accessible.name: reduction.reduction > 0.05
                                 ? qsTr("Gain reduction %1 dB. Open the effect that reduces most")
                                   .arg(reduction.reduction.toFixed(1))
                                 : qsTr("No gain reduction. Open the effect that reduces most")
                ToolTip.text: qsTr("Gain reduction: open the effect that reduces most")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                onClicked: root.effectRequested(root.reducingId)

                PlainLabel {
                    x: 8
                    y: 4
                    text: qsTr("Reduction")
                    font.pixelSize: Theme.fontCaption
                    font.weight: Font.DemiBold
                    color: Theme.inkSoft
                    Accessible.ignored: true
                }
                PlainLabel {
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    y: 4
                    text: qsTr("%1 dB").arg(reduction.reduction.toFixed(1))
                    font: Theme.figuresCaption
                    color: Theme.inkSoft
                    Accessible.ignored: true
                }
                ChainReduction {
                    id: reduction

                    objectName: "trackCardReductionMeter"
                    x: 8
                    y: parent.height - height - 7
                    width: parent.width - 16
                    height: 8
                    hub: root.meters
                    point: reader.reductionPoint
                    active: root.open
                    colour: root.hue
                    track: Qt.alpha(Theme.inkSoft, 0.28)
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.hasSends
            spacing: 6

            Door {
                objectName: "trackCardReverbSend"
                visible: reader.reverbSend > 0
                implicitHeight: 28
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Accessible.name: qsTr("Reverb send %1 percent. Open it").arg(Math.round(reader.reverbSend * 100))
                onClicked: root.sendRequested("reverb")

                PlainLabel {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Reverb %1 %").arg(Math.round(reader.reverbSend * 100))
                    font: Theme.figuresSmall
                    color: Theme.inkSoft
                    elide: Text.ElideRight
                    Accessible.ignored: true
                }
            }
            Door {
                objectName: "trackCardDelaySend"
                visible: reader.delaySend > 0
                implicitHeight: 28
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Accessible.name: qsTr("Delay send %1 percent. Open it").arg(Math.round(reader.delaySend * 100))
                onClicked: root.sendRequested("delay")

                PlainLabel {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Delay %1 %").arg(Math.round(reader.delaySend * 100))
                    font: Theme.figuresSmall
                    color: Theme.inkSoft
                    elide: Text.ElideRight
                    Accessible.ignored: true
                }
            }
        }
    }
}
