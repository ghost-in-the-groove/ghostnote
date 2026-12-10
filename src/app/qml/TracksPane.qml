// SPDX-License-Identifier: AGPL-3.0-or-later
// The tracks table inside the lower panel: lists every track in aligned
// columns for fast scanning, separates score visibility (the eye) from audio
// Mute/Solo, and gives direct access to start Volume, Pan, automation, sound
// and tuning.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document

    /// A mix automation indicator was clicked: open Piano roll on that track
    /// and lane ("volume" or "pan").
    signal mixLaneRequested(int track, string parameter)
    /// The tuning button was clicked: open Song and tracks on that track's tuning.
    signal tuningRequested(int track)

    readonly property bool showPan: width >= 540
    readonly property int activeIndex: {
        if (!document)
            return -1;
        return document.multiTrack ? document.caretTrack : document.track;
    }

    component HeaderLabel: PlainLabel {
        font.pixelSize: Theme.fontCaption
        font.weight: Font.DemiBold
        color: Theme.inkSoft
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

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
        ToolTip.visible: hovered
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

    // Column header band, aligned with the row columns below.
    Rectangle {
        id: columnHeader

        width: parent.width
        height: 24
        color: Theme.surface

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 14
            spacing: 8

            HeaderLabel {
                Layout.fillWidth: true
                text: qsTr("Track")
            }
            HeaderLabel {
                Layout.preferredWidth: 28
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Show")
            }
            HeaderLabel {
                Layout.preferredWidth: 48
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Mix")
            }
            HeaderLabel {
                Layout.preferredWidth: 110
                text: qsTr("Volume")
            }
            HeaderLabel {
                Layout.preferredWidth: 84
                visible: root.showPan
                text: qsTr("Pan")
            }
            HeaderLabel {
                Layout.preferredWidth: 88
                horizontalAlignment: Text.AlignRight
                text: qsTr("Instrument")
            }
        }

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.line
        }
    }

    ListView {
        id: tracksView

        objectName: "lowerTracksList"
        anchors.top: columnHeader.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: root.document ? root.document.trackList : null

        ScrollBar.vertical: Scroll {}

        delegate: Rectangle {
            id: row

            objectName: "lowerTrackRow"

            required property int index
            required property var modelData

            readonly property color hue: Theme.trackHue(index)
            readonly property bool current: root.activeIndex === index
            readonly property bool hiddenFromScore: !modelData.visible
            readonly property var mixLanes: modelData.mixLane ?? ({})
            readonly property bool hasVolumeAuto: mixLanes.volume !== undefined
            readonly property bool hasPanAuto: mixLanes.pan !== undefined
            property bool renaming: false

            function rename() {
                nameField.text = modelData.name;
                renaming = true;
                nameField.forceActiveFocus();
                nameField.selectAll();
            }

            width: tracksView.width
            height: 36
            activeFocusOnTab: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData.name
            Accessible.checked: current
            color: current ? Qt.alpha(hue, Theme.dark ? 0.14 : 0.09)
                           : rowHover.hovered ? Theme.hover : "transparent"
            border.width: activeFocus ? 2 : current ? 1 : 0
            border.color: activeFocus ? Theme.accentInk : current ? Qt.alpha(hue, 0.55) : "transparent"

            Keys.onSpacePressed: root.document.focusTrack(index)
            Keys.onReturnPressed: root.document.focusTrack(index)
            Keys.onEnterPressed: root.document.focusTrack(index)
            Keys.onPressed: event => {
                if (event.key === Qt.Key_F2 && !renaming) {
                    rename();
                    event.accepted = true;
                }
            }

            HoverHandler {
                id: rowHover
            }
            TapHandler {
                onTapped: root.document.focusTrack(row.index)
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 14
                spacing: 8

                // Track identity: icon + ordinal + name (dimmed when hidden from score).
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    opacity: row.hiddenFromScore ? 0.48 : (row.modelData.audible ? 1.0 : 0.65)

                    Rectangle {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        radius: Theme.radiusSmall
                        color: Qt.alpha(row.hue, Theme.dark ? 0.22 : 0.14)

                        Icon {
                            anchors.centerIn: parent
                            width: 16
                            height: 16
                            solid: true
                            path: Icons.instrument(row.modelData.icon ?? "")
                            color: row.hue
                        }
                    }

                    PlainLabel {
                        text: (row.index + 1) + "."
                        font.pixelSize: Theme.fontCaption
                        font.features: {
                            "tnum": 1
                        }
                        color: Theme.inkSoft
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        visible: !row.renaming
                        text: row.modelData.name
                        font.pixelSize: Theme.fontBody
                        font.weight: row.current ? Font.DemiBold : Font.Normal
                        color: Theme.ink
                        elide: Text.ElideRight
                        Accessible.ignored: true

                        TapHandler {
                            onDoubleTapped: row.rename()
                        }
                    }

                    Field {
                        id: nameField

                        Layout.fillWidth: true
                        visible: row.renaming
                        Accessible.name: qsTr("Track name")
                        onEditingFinished: {
                            if (row.renaming) {
                                row.renaming = false;
                                root.document.setTrackName(row.index, text);
                            }
                        }
                        Keys.onEscapePressed: row.renaming = false
                    }
                }

                // Score visibility eye: calm and borderless at rest so active rows stand out.
                IconButton {
                    objectName: "trackVisibleButton"
                    Layout.preferredWidth: 28
                    Layout.preferredHeight: 28
                    padding: 6
                    iconPath: row.modelData.visible ? Icons.eye : Icons.eyeOff
                    enabled: !row.modelData.visible || row.modelData.canHide === true
                    opacity: !row.modelData.visible ? 0.55
                             : hovered || visualFocus || row.shown ? 0.92 : 0.72
                    tip: row.modelData.visible
                         ? (row.modelData.canHide ? qsTr("Hide from score")
                                                  : qsTr("At least one track stays shown"))
                         : qsTr("Show in score")
                    onClicked: root.document.toggleTrackVisible(row.index)
                }

                // Audio Mute and Solo.
                Row {
                    Layout.preferredWidth: 48
                    spacing: 4
                    opacity: row.hiddenFromScore ? 0.65 : 1.0

                    MixToggle {
                        text: qsTr("M", "mute")
                        tip: qsTr("Mute")
                        checked: row.modelData.mute
                        tint: Theme.danger
                        onClicked: root.document.setTrackMix(row.index, volume.value, pan.value,
                                                             !row.modelData.mute, row.modelData.solo)
                    }
                    MixToggle {
                        text: qsTr("S", "solo")
                        tip: qsTr("Solo")
                        checked: row.modelData.solo
                        tint: Theme.solo
                        onClicked: root.document.setTrackMix(row.index, volume.value, pan.value,
                                                             row.modelData.mute, !row.modelData.solo)
                    }
                }

                // Start volume + subtle automation dot.
                Row {
                    Layout.preferredWidth: 110
                    spacing: 2
                    opacity: row.hiddenFromScore ? 0.65 : 1.0

                    Fader {
                        id: volume

                        width: 94
                        anchors.verticalCenter: parent.verticalCenter
                        tint: row.hue
                        from: 0
                        to: 1
                        value: row.modelData.volume
                        tip: row.hasVolumeAuto
                             ? qsTr("Volume at the start %1 %").arg(Math.round(value * 100))
                             : qsTr("Volume %1 %").arg(Math.round(value * 100))
                        onMoved: root.document.previewTrackMix(row.index, value, pan.value)
                        onReleased: root.document.setTrackMix(row.index, value, pan.value,
                                                              row.modelData.mute, row.modelData.solo)
                    }
                    AutomationDot {
                        visible: row.hasVolumeAuto
                        hue: row.hue
                        tip: qsTr("Edit volume automation in Piano roll")
                        onClicked: root.mixLaneRequested(row.index, "volume")
                    }
                    Item {
                        width: 14
                        height: 1
                        visible: !row.hasVolumeAuto
                    }
                }

                // Start pan + subtle automation dot.
                Row {
                    Layout.preferredWidth: 84
                    visible: root.showPan
                    spacing: 2
                    opacity: row.hiddenFromScore ? 0.65 : 1.0

                    Fader {
                        id: pan

                        width: 68
                        anchors.verticalCenter: parent.verticalCenter
                        tint: row.hue
                        centred: true
                        from: -1
                        to: 1
                        value: row.modelData.pan
                        tip: (row.hasPanAuto ? qsTr("At the start: %1") : "%1").arg(
                                 value < -0.005 ? qsTr("Pan %1 % left").arg(Math.round(-value * 100))
                                                : value > 0.005 ? qsTr("Pan %1 % right").arg(Math.round(value * 100))
                                                                : qsTr("Pan centre"))
                        onMoved: root.document.previewTrackMix(row.index, volume.value, value)
                        onReleased: root.document.setTrackMix(row.index, volume.value, value,
                                                              row.modelData.mute, row.modelData.solo)
                    }
                    AutomationDot {
                        visible: row.hasPanAuto
                        hue: row.hue
                        tip: qsTr("Edit pan automation in Piano roll")
                        onClicked: root.mixLaneRequested(row.index, "pan")
                    }
                    Item {
                        width: 14
                        height: 1
                        visible: !row.hasPanAuto
                    }
                }

                // Sound, tuning and remove buttons.
                Row {
                    Layout.preferredWidth: 88
                    layoutDirection: Qt.RightToLeft
                    spacing: 2

                    IconButton {
                        implicitWidth: Theme.toolSmall
                        implicitHeight: Theme.toolSmall
                        padding: 5
                        visible: tracksView.count > 1
                        opacity: rowHover.hovered || hovered || visualFocus || row.current ? 1.0 : 0.45
                        danger: true
                        iconPath: Icons.trash
                        tip: qsTr("Remove track")
                        onClicked: root.document.removeTrack(row.index)
                    }
                    IconButton {
                        implicitWidth: Theme.toolSmall
                        implicitHeight: Theme.toolSmall
                        padding: 5
                        visible: row.modelData.fretted === true
                        opacity: rowHover.hovered || hovered || visualFocus || row.current ? 1.0 : 0.55
                        iconPath: Icons.tuning
                        tip: qsTr("Tuning and capo")
                        onClicked: root.tuningRequested(row.index)
                    }
                    IconButton {
                        id: soundBtn

                        implicitWidth: Theme.toolSmall
                        implicitHeight: Theme.toolSmall
                        padding: 5
                        visible: row.modelData.program >= 0
                        opacity: rowHover.hovered || hovered || visualFocus || row.current
                                 || (programMenu.opened && programMenu.track === row.index)
                                 ? 1.0 : 0.55
                        iconPath: Icons.sound
                        tip: qsTr("Sound: %1").arg(row.modelData.sound)
                        onClicked: {
                            programMenu.track = row.index;
                            programMenu.popup(soundBtn, 0, soundBtn.height + 4);
                        }
                    }
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                visible: !row.current
                color: Theme.line
                opacity: 0.5
            }
        }
    }

    ProgramMenu {
        id: programMenu

        document: root.document
    }
}
