// SPDX-License-Identifier: AGPL-3.0-or-later
// One strip for the caret inspector and every visible mixer row.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

GridLayout {
    id: root

    required property ScoreDocument document
    required property MeterHub meters
    required property int track
    required property var info
    required property color hue
    property int rowHeight: 40
    property int buttonSize: Math.max(24, Math.min(Theme.toolSmall, rowHeight - 4))
    property int volumeWidth: 100
    property int panWidth: showValues ? 84 : 46
    property bool showValues: false
    property bool inspector: false
    property bool showPan: true
    property bool inView: true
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
        if (!volume || !panDial)
            return;
        volume.cancelGesture();
        panDial.cancelGesture();
        if (previewOwner) {
            const saved = previewOwner.tracks[previewTrack];
            if (saved)
                previewOwner.previewTrackMix(previewTrack, saved.volume, saved.pan);
            previewOwner = null;
        }
    }
    onDocumentChanged: cancelGesture()
    onTrackChanged: cancelGesture()

    columns: inspector ? 1 : 2
    rowSpacing: inspector ? 6 : 0
    columnSpacing: 5

    component MixToggle: AbstractButton {
        id: toggle

        property string tip
        property color tint
        property bool segmented: false
        property bool first: false

        implicitWidth: 24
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
            topLeftRadius: !toggle.segmented || toggle.first ? Theme.radiusSmall : 0
            bottomLeftRadius: topLeftRadius
            topRightRadius: !toggle.segmented || !toggle.first ? Theme.radiusSmall : 0
            bottomRightRadius: topRightRadius
            color: toggle.checked ? Qt.alpha(toggle.tint, Theme.dark ? 0.32 : 0.19)
                                  : toggle.hovered ? Theme.pressed : Theme.hover
            border.width: toggle.visualFocus ? 2 : toggle.checked || toggle.hovered ? 1 : 0
            border.color: toggle.tint
        }
        contentItem: Label {
            text: toggle.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
            color: toggle.checked ? Theme.ink : Theme.inkSoft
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

    RowLayout {
        Layout.fillWidth: root.inspector
        Layout.preferredWidth: root.inspector ? -1 : root.buttonSize + 53
        Layout.preferredHeight: root.inspector ? 30 : root.rowHeight
        spacing: root.inspector ? 6 : 5

        // Score visibility eye: calm and borderless at rest so active rows stand out.
        IconButton {
            objectName: root.inspector ? "songTrackVisibleButton" : "trackVisibleButton"
            Layout.preferredWidth: root.inspector ? Theme.toolSmall : root.buttonSize
            Layout.preferredHeight: root.inspector ? Theme.toolSmall : root.buttonSize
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
        RowLayout {
            Layout.fillWidth: root.inspector
            Layout.fillHeight: root.inspector
            Layout.preferredWidth: root.inspector ? -1 : 48
            spacing: root.inspector ? 6 : 0

            MixToggle {
                objectName: root.inspector ? "songTrackMuteButton" : "trackMuteButton"
                Layout.fillWidth: root.inspector
                Layout.fillHeight: root.inspector
                Layout.preferredWidth: root.inspector ? -1 : 24
                Layout.preferredHeight: root.inspector ? -1 : Math.max(22, Math.min(26, root.rowHeight - 6))
                segmented: !root.inspector
                first: true
                text: root.inspector ? qsTranslate("TracksPane", "M", "mute") + "  " + tip
                                     : qsTranslate("TracksPane", "M", "mute")
                tip: qsTranslate("TracksPane", "Mute")
                checked: root.info.mute === true
                tint: Theme.danger
                onClicked: root.document.setTrackMix(root.track, volume.value, panDial.value,
                                                     !root.info.mute, root.info.solo)
            }
            MixToggle {
                objectName: root.inspector ? "songTrackSoloButton" : "trackSoloButton"
                Layout.fillWidth: root.inspector
                Layout.fillHeight: root.inspector
                Layout.preferredWidth: root.inspector ? -1 : 24
                Layout.preferredHeight: root.inspector ? -1 : Math.max(22, Math.min(26, root.rowHeight - 6))
                segmented: !root.inspector
                text: root.inspector ? qsTranslate("TracksPane", "S", "solo") + "  " + tip
                                     : qsTranslate("TracksPane", "S", "solo")
                tip: qsTranslate("TracksPane", "Solo")
                checked: root.info.solo === true
                tint: Theme.solo
                onClicked: root.document.setTrackMix(root.track, volume.value, panDial.value,
                                                     root.info.mute, !root.info.solo)
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.preferredHeight: root.inspector ? -1 : root.rowHeight
        spacing: root.inspector ? 8 : 5

        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: root.inspector ? -1 : root.volumeWidth
            spacing: root.inspector ? 1 : 0

            Loader {
                Layout.fillWidth: true
                active: root.inspector
                visible: active

                sourceComponent: RowLayout {
                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTranslate("TracksPane", "Volume")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                    }
                    MixValue {
                        objectName: "songVolumeValue"
                        Layout.preferredWidth: 44
                        Layout.preferredHeight: 22
                        tint: root.hue
                        value: volume.value
                        onCommit: v => volume.commitStep(v)
                        onMenuRequested: volume.openMenu()
                    }
                }
            }

            Item {
                readonly property int faderHeight: root.inspector
                                                   ? volume.implicitHeight
                                                   : (root.rowHeight < 36 ? 26 : root.rowHeight < 42 ? 30 : 34)

                Layout.fillWidth: true
                Layout.minimumWidth: root.inspector ? 60 : 0
                Layout.preferredHeight: faderHeight

                TrackMeterFader {
                    id: volume

                    objectName: root.inspector ? "songTrackVolume" : "trackVolume"
                    popupObjectName: root.inspector ? "songTrackVolumePopup" : "trackVolumePopup"
                    percentObjectName: root.inspector ? "songTrackVolumePercent" : "trackVolumePercent"
                    showValue: !root.inspector && root.showValues
                    opacity: root.info.audible === false ? 0.6 : 1.0
                    width: parent.width - (root.hasVolumeAuto ? 15 : 0)
                    height: parent.faderHeight
                    tint: root.hue
                    stored: root.info.volume ?? 0.8
                    hub: root.meters
                    point: root.track >= 0 ? "track:" + root.track : ""
                    active: root.visible && root.inView && root.track >= 0
                            && root.info.mute !== true
                            && root.info.audible !== false
                    tip: root.hasVolumeAuto
                         ? qsTranslate("TracksPane", "Volume at the start %1 %").arg(Math.round(value * 100))
                         : qsTranslate("TracksPane", "Volume %1 %").arg(Math.round(value * 100))
                    onPreview: v => root.preview(v, panDial.value)
                    onCommit: v => root.commit(v, panDial.value)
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
        }

        Rectangle {
            Layout.preferredWidth: 1
            Layout.preferredHeight: 38
            visible: root.inspector
            color: Theme.line
        }

        Item {
            id: panItem

            Layout.preferredWidth: root.inspector
                                   ? (panDial.design === 3 ? 52 : 30) + (root.hasPanAuto ? 15 : 0)
                                   : root.panWidth
            Layout.preferredHeight: root.inspector ? 30 : root.rowHeight
            visible: root.inspector || root.showPan

            PanDial {
                id: panDial

                objectName: root.inspector ? "songTrackPan" : "trackPan"
                readonly property bool numbers: !root.inspector && root.showValues && MixerStyle.showPanValue
                width: root.inspector
                       ? (design === 3 ? 52 : 30)
                       : (design === 3 ? parent.width - (root.hasPanAuto ? 15 : 0)
                                       : Math.max(24, Math.min(32, root.rowHeight - 12)))
                height: root.inspector ? 30 : Math.min(32, root.rowHeight)
                opacity: root.info.audible === false ? 0.6 : 1.0
                anchors.verticalCenter: parent.verticalCenter
                x: root.inspector || root.hasPanAuto || numbers || design === 3 ? 0 : (parent.width - width) / 2
                stacked: numbers
                tint: root.hue
                stored: root.info.pan ?? 0
                tip: (root.hasPanAuto ? qsTranslate("TracksPane", "At the start: %1") : "%1").arg(
                         value < -0.005 ? qsTranslate("TracksPane", "Pan %1 % left").arg(Math.round(-value * 100))
                                        : value > 0.005 ? qsTranslate("TracksPane", "Pan %1 % right").arg(Math.round(value * 100))
                                                        : qsTranslate("TracksPane", "Pan centre"))
                onPreview: v => root.preview(volume.value, v)
                onCommit: v => root.commit(volume.value, v)
            }
            Loader {
                active: !root.inspector && panDial.numbers
                visible: active
                width: 36
                height: panDial.design === 3 ? 15 : 24
                x: panDial.design === 3 ? (panDial.width - width) / 2 : panDial.width + 1
                y: panDial.design === 3 ? panItem.height / 2 : (panItem.height - height) / 2
                sourceComponent: MixValue {
                    objectName: "trackPanValue"
                    pan: true
                    tint: root.hue
                    value: panDial.value
                    onCommit: v => panDial.commit(v)
                    onMenuRequested: panDial.openMenu()
                }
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

        Loader {
            active: root.inspector
            visible: active

            sourceComponent: ColumnLayout {
                spacing: 1
                PlainLabel {
                    text: qsTranslate("TracksPane", "Pan")
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                }
                MixValue {
                    objectName: "songPanValue"
                    visible: MixerStyle.showPanValue
                    pan: true
                    tint: root.hue
                    value: panDial.value
                    Layout.preferredWidth: 36
                    Layout.preferredHeight: 24
                    onCommit: v => panDial.commit(v)
                    onMenuRequested: panDial.openMenu()
                }
            }
        }
    }
}
