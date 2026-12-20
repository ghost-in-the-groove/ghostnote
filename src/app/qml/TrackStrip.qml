// SPDX-License-Identifier: AGPL-3.0-or-later
// One strip for the caret inspector and every visible mixer row.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

RowLayout {
    id: root

    required property ScoreDocument document
    required property MeterHub meters
    required property int track
    required property var info
    required property color hue
    property int rowHeight: 40
    property bool inspector: false
    property bool showPan: true
    property bool inView: true
    readonly property int buttonSize: Math.max(24, Math.min(28, rowHeight - 4))
    readonly property bool hasVolumeAuto: info.mixLane?.volume !== undefined
    readonly property bool hasPanAuto: info.mixLane?.pan !== undefined
    signal laneRequested(string parameter)

    // A held pointer or a delayed click must never edit the next channel.
    property ScoreDocument previewOwner: null
    property int previewTrack: -1
    function preview(v: real, p: real) {
        previewOwner = document;
        previewTrack = track;
        document.previewTrackMix(track, v, p);
    }
    function commit(v: real, p: real) {
        previewOwner = null;
        document.setTrackMix(track, v, p, info.mute, info.solo);
    }
    function cancelGesture() {
        if (!volume || !pan)
            return;
        volume.cancelGesture();
        pan.cancelGesture();
        if (previewOwner) {
            const saved = previewOwner.tracks[previewTrack];
            if (saved)
                previewOwner.previewTrackMix(previewTrack, saved.volume, saved.pan);
            previewOwner = null;
        }
    }
    onDocumentChanged: cancelGesture()
    onTrackChanged: cancelGesture()

    spacing: 5

    component MixToggle: AbstractButton {
        id: toggle

        property string tip
        property color tint

        implicitWidth: 22
        implicitHeight: 22
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.CheckBox
        Accessible.name: tip
        Accessible.checked: checked
        ToolTip.visible: hovered || visualFocus
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: tip

        background: Rectangle {
            radius: Theme.radiusSmall - 1
            color: toggle.checked ? toggle.tint : toggle.hovered ? Theme.pressed : Theme.hover
            border.width: toggle.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }
        contentItem: Label {
            text: toggle.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
            color: toggle.checked ? Theme.accentText : Theme.inkSoft
        }
    }

    component AutomationDot: AbstractButton {
        id: dot

        property color hue
        property string tip

        implicitWidth: 14
        implicitHeight: 22
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.Button
        Accessible.name: tip
        ToolTip.visible: hovered || visualFocus
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: tip

        background: Rectangle {
            anchors.centerIn: parent
            width: dot.hovered || dot.visualFocus ? 9 : 6
            height: width
            radius: width / 2
            color: dot.hue
            border.width: dot.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }

    // Score visibility eye: calm and borderless at rest so active rows stand out.
    IconButton {
        objectName: root.inspector ? "songTrackVisibleButton" : "trackVisibleButton"
        Layout.preferredWidth: root.buttonSize
        Layout.preferredHeight: root.buttonSize
        padding: 5
        iconPath: root.info.visible ? Icons.eye : Icons.eyeOff
        enabled: !root.info.visible || root.info.canHide === true
        opacity: !root.info.visible ? 0.55
                 : hovered || visualFocus || root.inspector ? 0.92 : 0.72
        tip: root.info.visible
             ? (root.info.canHide ? qsTranslate("TracksPane", "Hide from score")
                                      : qsTranslate("TracksPane", "At least one track stays shown"))
             : qsTranslate("TracksPane", "Show in score")
        onClicked: root.document.toggleTrackVisible(root.track)
    }

    // Audio Mute and Solo.
    Row {
        Layout.preferredWidth: 48
        spacing: 4

        MixToggle {
            objectName: root.inspector ? "songTrackMuteButton" : "trackMuteButton"
            implicitHeight: Math.max(22, Math.min(26, root.rowHeight - 6))
            text: qsTranslate("TracksPane", "M", "mute")
            tip: qsTranslate("TracksPane", "Mute")
            checked: root.info.mute === true
            tint: Theme.danger
            onClicked: root.document.setTrackMix(root.track, volume.value, pan.value,
                                                 !root.info.mute, root.info.solo)
        }
        MixToggle {
            objectName: root.inspector ? "songTrackSoloButton" : "trackSoloButton"
            implicitHeight: Math.max(22, Math.min(26, root.rowHeight - 6))
            text: qsTranslate("TracksPane", "S", "solo")
            tip: qsTranslate("TracksPane", "Solo")
            checked: root.info.solo === true
            tint: Theme.solo
            onClicked: root.document.setTrackMix(root.track, volume.value, pan.value,
                                                 root.info.mute, !root.info.solo)
        }
    }

    Item {
        readonly property int faderHeight: root.rowHeight < 36 ? 26 : root.rowHeight < 42 ? 30 : 34

        Layout.fillWidth: true
        Layout.preferredHeight: faderHeight

        TrackMeterFader {
            id: volume

            objectName: root.inspector ? "songTrackVolume" : "trackVolume"
            popupObjectName: root.inspector ? "songTrackVolumePopup" : "trackVolumePopup"
            percentObjectName: root.inspector ? "songTrackVolumePercent" : "trackVolumePercent"
            width: parent.width - (root.hasVolumeAuto ? 15 : 0)
            height: parent.faderHeight
            tint: root.hue
            stored: root.info.volume ?? 0.8
            hub: root.meters
            point: "track:" + root.track
            active: root.visible && root.inView && root.track >= 0
                    && root.info.mute !== true
                    && root.info.audible !== false
            tip: root.hasVolumeAuto
                 ? qsTranslate("TracksPane", "Volume at the start %1 %").arg(Math.round(value * 100))
                 : qsTranslate("TracksPane", "Volume %1 %").arg(Math.round(value * 100))
            onPreview: v => root.preview(v, pan.value)
            onCommit: v => root.commit(v, pan.value)
        }
        AutomationDot {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            visible: root.hasVolumeAuto
            hue: root.hue
            tip: qsTranslate("TracksPane", "Edit volume automation in Piano roll")
            onClicked: root.laneRequested("volume")
        }
    }

    Item {
        Layout.preferredWidth: 54
        Layout.preferredHeight: root.rowHeight
        visible: root.showPan

        PanDial {
            id: pan

            objectName: root.inspector ? "songTrackPan" : "trackPan"
            width: Math.max(24, Math.min(40, root.rowHeight - 12))
            height: width
            anchors.verticalCenter: parent.verticalCenter
            x: root.hasPanAuto ? 0 : (parent.width - width) / 2
            tint: root.hue
            stored: root.info.pan ?? 0
            tip: (root.hasPanAuto ? qsTranslate("TracksPane", "At the start: %1") : "%1").arg(
                     value < -0.005 ? qsTranslate("TracksPane", "Pan %1 % left").arg(Math.round(-value * 100))
                                    : value > 0.005 ? qsTranslate("TracksPane", "Pan %1 % right").arg(Math.round(value * 100))
                                                    : qsTranslate("TracksPane", "Pan centre"))
            onPreview: v => root.preview(volume.value, v)
            onCommit: v => root.commit(volume.value, v)
        }
        AutomationDot {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            visible: root.hasPanAuto
            hue: root.hue
            tip: qsTranslate("TracksPane", "Edit pan automation in Piano roll")
            onClicked: root.laneRequested("pan")
        }
    }
}
