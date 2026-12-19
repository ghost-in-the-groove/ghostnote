// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's tracks: one set of mix controls for the timeline
// and table. Only the table shows the sound, tuning and removal controls.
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
    /// The tuning button was clicked: open Song and track on that track's tuning.
    signal tuningRequested(int track)
    /// Ask the host window to open the Add track dialog.
    signal addTrackRequested()

    required property real position
    required property real speed
    required property bool playing
    required property MeterHub meters
    required property QtObject settings
    signal seekRequested(real seconds)

    readonly property bool timeline: settings.timeline && width >= 460
    readonly property bool folded: timeline && settings.folded
    readonly property int minimum: 272
    readonly property int maximum: Math.max(minimum, Math.min(705, width - 160))
    readonly property int side: !timeline ? width : folded ? 58 : Math.min(maximum, settings.side)
    readonly property bool names: !folded
    readonly property bool showValues: controls && side >= 460
    readonly property bool shortNames: names && side < 380
    readonly property int panWidth: showValues ? 84 : 46
    readonly property bool controls: !folded && side >= 238
    readonly property bool showPan: controls && side >= minimum
    readonly property bool instruments: !timeline && side >= 460
    readonly property int volumeWidth: Math.max(showValues ? 100 : 54, Math.min(196, side
        - (showPan ? panWidth + 5 : 0) - (instruments ? 93 : 0)
        - (shortNames ? 195 : 256)))
    readonly property int minRowHeight: 30
    readonly property int maxRowHeight: 120
    readonly property int defaultRowHeight: 44
    readonly property int rowHeight: {
        const raw = settings && settings.rowHeight !== undefined ? settings.rowHeight : defaultRowHeight;
        return Math.round(Math.max(minRowHeight, Math.min(maxRowHeight, raw)));
    }
    readonly property bool showDetail: rowHeight >= 52
    readonly property int rowIconSize: Math.max(14, Math.min(18, Math.round(rowHeight * 0.38)))
    readonly property int rowButtonSize: Math.max(24, Math.min(Theme.toolSmall, rowHeight - 4))
    readonly property real timelineWidth: timeline ? width - side : 0
    readonly property bool shortPanel: height < columnHeader.height + Theme.scaled(48) + 44
    readonly property int masterHeight: Math.min(
                                            Math.max(Theme.scaled(28), height - columnHeader.height),
                                            folded ? (shortPanel ? Theme.scaled(36) : Theme.scaled(52))
                                                   : (shortPanel ? Theme.scaled(34) : Theme.scaled(48)))
    property real localMasterVolume: 1.0
    readonly property real masterVolume: meters && meters.transport
                                         ? meters.transport.masterVolume
                                         : localMasterVolume

    function setMasterVolume(volume: real) {
        const clamped = Math.max(0.0, Math.min(1.0, volume));
        if (meters && meters.transport)
            meters.transport.masterVolume = clamped;
        else
            localMasterVolume = clamped;
    }

    property real dragStartHeight: defaultRowHeight
    property real dragStartScroll: 0
    property int dragVisibleRows: 1

    function resizeSide(pixels: real) {
        settings.side = Math.round(Math.max(minimum, Math.min(maximum, pixels)));
    }

    function resizeRowHeight(pixels: real) {
        if (!settings)
            return;
        settings.rowHeight = Math.round(Math.max(minRowHeight, Math.min(maxRowHeight, pixels)));
    }

    function resetRowHeight() {
        resizeRowHeight(defaultRowHeight);
    }

    function beginRowResize(rowIndex: int) {
        dragStartHeight = rowHeight;
        dragStartScroll = Math.max(0, tracksView.contentY - tracksView.originY);
        dragVisibleRows = Math.max(1, Math.round(((rowIndex + 1) * dragStartHeight - dragStartScroll)
                                                 / dragStartHeight));
    }

    function updateRowResize(deltaY: real) {
        const next = Math.round(Math.max(minRowHeight,
                                         Math.min(maxRowHeight, dragStartHeight + deltaY / dragVisibleRows)));
        if (next === rowHeight)
            return;
        const anchorTrack = dragStartHeight > 0 ? dragStartScroll / dragStartHeight : 0;
        resizeRowHeight(next);
        if (dragStartScroll > 0 && tracksView.height > 0) {
            const maxScroll = Math.max(0, tracksView.count * next - tracksView.height);
            tracksView.contentY = tracksView.originY + Math.min(maxScroll, anchorTrack * next);
        }
    }

    function ensureActiveVisible() {
        if (activeIndex >= 0 && activeIndex < tracksView.count && tracksView.height > 0)
            tracksView.positionViewAtIndex(activeIndex, ListView.Contain);
    }

    onActiveIndexChanged: ensureActiveVisible()
    onTimelineChanged: ensureActiveVisible()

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
        property bool first: false

        implicitWidth: 24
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
            topLeftRadius: toggle.first ? Theme.radiusSmall : 0
            bottomLeftRadius: topLeftRadius
            topRightRadius: toggle.first ? 0 : Theme.radiusSmall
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

    // Column header band, aligned with the row columns below.
    Rectangle {
        id: columnHeader

        width: parent.width
        height: root.timeline ? Theme.ruler : Theme.scaled(28)
        color: Theme.surface

        RowLayout {
            x: 8
            height: parent.height
            width: Math.max(0, root.side - 18)
            spacing: 5

            Row {
                Layout.fillWidth: true
                Layout.minimumWidth: 34
                spacing: 4
                IconButton {
                    objectName: "tracksFold"
                    visible: root.timeline
                    implicitWidth: 32
                    implicitHeight: 28
                    padding: 5
                    iconPath: Icons.panelLeft
                    checked: root.folded
                    tip: root.folded ? qsTr("Restore track controls") : qsTr("Show track icons only")
                    onClicked: root.settings.folded = !root.settings.folded
                }
                HeaderLabel {
                    visible: root.names || !root.timeline
                    height: 28
                    text: qsTr("Track")
                }
            }
            HeaderLabel {
                visible: root.controls
                Layout.preferredWidth: root.rowButtonSize
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Show")
            }
            HeaderLabel {
                visible: root.controls
                Layout.preferredWidth: 48
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("M / S")
            }
            HeaderLabel {
                visible: root.controls
                horizontalAlignment: Text.AlignHCenter
                Layout.preferredWidth: root.volumeWidth
                text: qsTr("Volume")
            }
            HeaderLabel {
                Layout.preferredWidth: root.panWidth
                horizontalAlignment: Text.AlignHCenter
                visible: root.showPan
                text: qsTr("Pan")
            }
            HeaderLabel {
                visible: root.instruments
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

    Rectangle {
        id: master

        objectName: "tracksMaster"
        anchors.bottom: parent.bottom
        x: 0
        width: root.side
        height: root.masterHeight
        z: 2
        color: Theme.dark ? Qt.tint(Theme.bar, Qt.alpha(Theme.accentInk, 0.08))
                          : Qt.tint(Theme.surface, Qt.alpha(Theme.accentInk, 0.05))
        Accessible.role: Accessible.Grouping
        Accessible.name: qsTr("Master")

        Rectangle {
            anchors.top: parent.top
            width: parent.width
            height: 1
            color: Theme.line
        }

        Rectangle {
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            width: 3
            color: Theme.accentInk
            Accessible.ignored: true
        }

        Row {
            id: masterLabelRow

            x: root.folded ? 5 : 10
            y: root.folded ? 2 : Math.round((parent.height - height) / 2)
            width: root.folded ? Math.max(0, parent.width - 22) : implicitWidth
            height: root.folded ? 11 : implicitHeight
            spacing: 5

            Icon {
                visible: !root.folded && root.side >= 320 && !root.shortPanel
                width: Theme.scaled(16)
                height: Theme.scaled(16)
                path: Icons.sound
                color: Theme.accentInk
                anchors.verticalCenter: parent.verticalCenter
            }

            PlainLabel {
                width: root.folded ? parent.width : implicitWidth
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Master")
                font.pixelSize: root.folded ? 9 : root.shortPanel ? Theme.fontCaption : Theme.fontSmall
                font.weight: Font.DemiBold
                color: Theme.ink
                elide: Text.ElideRight
            }
        }

        AbstractButton {
            id: foldedPeakReset

            objectName: "masterFoldedPeakReset"
            visible: root.folded
            x: parent.width - 17
            y: 2
            width: 13
            height: 11
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Reset master peak %1").arg(masterMeter.peakText)
            ToolTip.visible: hovered || visualFocus
            ToolTip.text: qsTr("Master level %1, peak %2").arg(masterMeter.levelText).arg(masterMeter.peakText)
                          + "\n" + Accessible.name
            onClicked: masterMeter.clearPeak()
            background: Rectangle {
                radius: 2
                color: masterMeter.clipped ? Theme.danger
                                           : foldedPeakReset.hovered || foldedPeakReset.visualFocus
                                             ? Theme.hover : "transparent"
                border.width: foldedPeakReset.visualFocus ? 1 : 0
                border.color: Theme.accentInk
            }
            contentItem: PlainLabel {
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: masterMeter.clipped ? "!" : "×"
                font.pixelSize: 9
                font.weight: Font.DemiBold
                color: masterMeter.clipped ? Theme.tintText : Theme.inkSoft
            }
        }

        Item {
            id: masterVolumeBox

            readonly property bool showPercent: !root.folded && root.side >= 360 && !root.shortPanel

            x: root.folded ? 5 : masterLabelRow.x + masterLabelRow.width + 8
            y: root.folded ? (root.shortPanel ? 13 : 15) : Math.round((parent.height - height) / 2)
            width: root.folded
                   ? Math.max(0, parent.width - 9)
                   : root.side >= 360 ? Math.max(88, Math.min(148, Math.round(root.side * 0.28)))
                                      : Math.max(56, Math.round(root.side * 0.24))
            height: root.folded ? (root.shortPanel ? 11 : 16) : (root.shortPanel ? 20 : 24)

            TrackFader {
                id: masterVolumeControl

                objectName: "masterVolume"
                width: Math.max(0, parent.width - (masterVolumeBox.showPercent ? masterVolumePercentLabel.width + 4 : 0))
                height: parent.height
                tint: Theme.accentInk
                stored: root.masterVolume
                popupObjectName: "masterVolumePopup"
                percentObjectName: "masterVolumePercent"
                percentAccessibleName: qsTr("Master volume (%)")
                tip: qsTr("Master volume %1 %").arg(Math.round(value * 100))
                onPreview: v => root.setMasterVolume(v)
                onCommit: v => root.setMasterVolume(v)
            }

            PlainLabel {
                id: masterVolumePercentLabel

                visible: masterVolumeBox.showPercent
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: visible ? Theme.scaled(32) : 0
                horizontalAlignment: Text.AlignRight
                text: qsTr("%1%").arg(Math.round(masterVolumeControl.value * 100))
                font: Theme.figuresCaption
                color: Theme.inkSoft
                Accessible.ignored: true
            }
        }

        TrackMeter {
            id: masterMeter

            readonly property int foldedY: root.shortPanel ? 24 : 33
            readonly property int unfoldedHeight: Math.min(implicitHeight, parent.height - 2)

            objectName: "tracksMasterMeter"
            x: root.folded ? 5 : masterVolumeBox.x + masterVolumeBox.width + 8
            y: root.folded ? foldedY : Math.round((parent.height - unfoldedHeight) / 2)
            width: Math.max(0, parent.width - x - (root.folded ? 4 : root.timeline ? 54 : 8))
            height: root.folded ? Math.max(10, parent.height - foldedY - 2) : unfoldedHeight
            hub: root.meters
            point: "master"
            showTitle: false
            compact: root.folded || root.shortPanel
            showReset: !root.folded
        }
    }

    ListView {
        id: tracksView

        objectName: "lowerTracksList"
        anchors.top: columnHeader.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: master.top
        clip: true
        cacheBuffer: 0
        boundsBehavior: Flickable.StopAtBounds
        model: root.document ? root.document.trackList : null

        onHeightChanged: root.ensureActiveVisible()
        onCountChanged: root.ensureActiveVisible()

        ScrollBar.vertical: Scroll {
            id: tracksScroll
        }

        Item {
            id: emptyTracksState

            objectName: "emptyTracksState"
            anchors.fill: parent
            z: 3
            visible: tracksView.count === 0

            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - 24, Theme.scaled(260))
                spacing: 8

                PlainLabel {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("No tracks yet")
                    font.pixelSize: Theme.fontBody
                    color: Theme.inkSoft
                    wrapMode: Text.Wrap
                }
                TextButton {
                    objectName: "emptyTracksAddButton"
                    Layout.alignment: Qt.AlignHCenter
                    iconPath: Icons.plus
                    text: qsTr("Add track…")
                    Accessible.name: qsTr("Add track")
                    enabled: root.document !== null
                    onClicked: root.addTrackRequested()
                }
            }
        }

        delegate: Rectangle {
            id: row

            objectName: "lowerTrackRow"

            required property int index
            required property var modelData

            readonly property color hue: Theme.trackHue(index)
            readonly property bool current: root.activeIndex === index
            readonly property var mixLanes: modelData.mixLane ?? ({})
            readonly property bool hasVolumeAuto: mixLanes.volume !== undefined
            readonly property bool hasPanAuto: mixLanes.pan !== undefined
            property bool renaming: false
            property bool editingShort: false
            readonly property string abbreviation: modelData.shortName || MixerStyle.abbreviate(modelData.name)
            readonly property string label: root.shortNames ? abbreviation : modelData.name

            function rename() {
                editingShort = root.shortNames;
                nameField.text = label;
                renaming = true;
                nameField.forceActiveFocus();
                nameField.selectAll();
            }

            width: tracksView.width
            height: root.rowHeight
            activeFocusOnTab: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData.name
            Accessible.checked: current
            color: current ? Qt.alpha(hue, Theme.dark ? 0.14 : 0.09)
                           : rowHover.hovered ? Theme.hover : "transparent"
            border.width: activeFocus ? 2 : 0
            border.color: hue
            Rectangle {
                visible: row.current
                width: 3
                height: parent.height
                color: row.hue
            }

            Keys.onSpacePressed: root.document.focusTrack(index)
            Keys.onReturnPressed: root.document.focusTrack(index)
            Keys.onEnterPressed: root.document.focusTrack(index)
            Keys.onPressed: event => {
                if (event.key === Qt.Key_F2 && root.names && !renaming) {
                    rename();
                    event.accepted = true;
                }
            }

            HoverHandler {
                id: rowHover
            }
            TapHandler {
                enabled: !root.folded
                onTapped: point => {
                    if (point.position.x < root.side)
                        root.document.focusTrack(row.index);
                }
            }

            RowLayout {
                x: 8
                height: parent.height
                width: Math.max(0, root.side - 18)
                spacing: 5

                // The instrument keeps its colour menu even when the name is folded away.
                RowLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 34
                    spacing: 6
                    opacity: row.modelData.audible ? 1.0 : 0.65

                    TrackTile {
                        id: tile

                        objectName: "lowerTrackColourTile"
                        size: Math.max(24, Math.min(34, root.rowHeight - 14))
                        iconSize: Math.max(14, Math.min(22, Math.round(root.rowHeight * 0.45)))
                        Accessible.name: qsTr("Select %1").arg(row.modelData.name)
                        hue: row.hue
                        iconPath: Icons.instrument(row.modelData.icon ?? "")
                        trackName: row.modelData.name
                        ToolTip.text: qsTr("%1 · Right-click to change colour").arg(row.modelData.name)
                        onClicked: root.document.focusTrack(row.index)
                        Keys.onMenuPressed: trackColours.openFor(row.index, tile)
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: trackColours.openFor(row.index, tile)
                        }
                    }

                    Column {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        visible: root.names && !row.renaming
                        spacing: 1
                        Accessible.ignored: true

                        PlainLabel {
                            objectName: "trackNameLabel"
                            width: parent.width
                            text: row.label
                            font.pixelSize: root.rowHeight < 36 ? Theme.fontSmall : Theme.fontBody
                            font.weight: row.current ? Font.DemiBold : Font.Normal
                            color: Theme.ink
                            elide: Text.ElideRight
                            Accessible.ignored: true

                            ToolTip.visible: nameHover.hovered
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: qsTr("%1 · Double-click or press F2 to rename").arg(row.modelData.name)
                            HoverHandler {
                                id: nameHover
                                cursorShape: Qt.IBeamCursor
                            }
                            TapHandler {
                                onTapped: row.forceActiveFocus(Qt.MouseFocusReason)
                                onDoubleTapped: row.rename()
                            }
                        }

                        PlainLabel {
                            objectName: "trackDetailLabel"
                            width: parent.width
                            visible: root.showDetail && (row.modelData.detail ?? "").length > 0
                            text: row.modelData.detail ?? ""
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                            elide: Text.ElideRight
                            Accessible.ignored: true
                        }
                    }

                    Field {
                        id: nameField

                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredHeight: Math.min(Theme.control, Math.max(24, root.rowHeight - 4))
                        visible: root.names && row.renaming
                        objectName: "trackRowNameField"
                        focusTint: row.hue
                        Accessible.name: row.editingShort ? qsTr("Short name") : qsTr("Track name")
                        onEditingFinished: {
                            if (row.renaming) {
                                row.renaming = false;
                                if (text !== (row.editingShort ? row.abbreviation : row.modelData.name))
                                    root.document.setTrackName(row.index, text, row.editingShort);
                            }
                        }
                        Keys.onEscapePressed: row.renaming = false
                    }
                }

                // Score visibility eye: calm and borderless at rest so active rows stand out.
                IconButton {
                    objectName: "trackVisibleButton"
                    visible: root.controls
                    Layout.preferredWidth: root.rowButtonSize
                    Layout.preferredHeight: root.rowButtonSize
                    padding: Math.max(4, Math.round((root.rowButtonSize - root.rowIconSize) / 2))
                    iconPath: row.modelData.visible ? Icons.eye : Icons.eyeOff
                    enabled: !row.modelData.visible || row.modelData.canHide === true
                    opacity: !row.modelData.visible ? 0.55
                             : hovered || visualFocus || row.current ? 0.92 : 0.72
                    tip: row.modelData.visible
                         ? (row.modelData.canHide ? qsTr("Hide from score")
                                                  : qsTr("At least one track stays shown"))
                         : qsTr("Show in score")
                    onClicked: root.document.toggleTrackVisible(row.index)
                }

                // Audio Mute and Solo.
                Row {
                    visible: root.controls
                    Layout.preferredWidth: 48
                    spacing: 0

                    MixToggle {
                        objectName: "trackMuteButton"
                        first: true
                        implicitHeight: Math.max(22, Math.min(26, root.rowHeight - 6))
                        text: qsTr("M", "mute")
                        tip: qsTr("Mute")
                        checked: row.modelData.mute
                        tint: Theme.danger
                        onClicked: root.document.setTrackMix(row.index, volume.value, pan.value,
                                                             !row.modelData.mute, row.modelData.solo)
                    }
                    MixToggle {
                        objectName: "trackSoloButton"
                        implicitHeight: Math.max(22, Math.min(26, root.rowHeight - 6))
                        text: qsTr("S", "solo")
                        tip: qsTr("Solo")
                        checked: row.modelData.solo
                        tint: Theme.solo
                        onClicked: root.document.setTrackMix(row.index, volume.value, pan.value,
                                                             row.modelData.mute, !row.modelData.solo)
                    }
                }

                Item {
                    readonly property int faderHeight: root.rowHeight < 36 ? 26 : root.rowHeight < 42 ? 30 : 34

                    Layout.preferredWidth: root.volumeWidth
                    Layout.preferredHeight: faderHeight
                    visible: root.controls

                    TrackMeterFader {
                        id: volume

                        objectName: "trackVolume"
                        showValue: root.showValues
                        opacity: row.modelData.audible ? 1.0 : 0.6
                        width: parent.width - (row.hasVolumeAuto ? 15 : 0)
                        height: parent.faderHeight
                        tint: row.hue
                        stored: row.modelData.volume
                        hub: root.meters
                        point: "track:" + row.index
                        active: root.controls
                                && row.y < tracksView.contentY + tracksView.height
                                && row.y + row.height > tracksView.contentY
                                && row.modelData.mute !== true
                                && row.modelData.audible !== false
                        tip: row.hasVolumeAuto
                             ? qsTr("Volume at the start %1 %").arg(Math.round(value * 100))
                             : qsTr("Volume %1 %").arg(Math.round(value * 100))
                        onPreview: v => root.document.previewTrackMix(row.index, v, pan.value)
                        onCommit: v => root.document.setTrackMix(row.index, v, pan.value,
                                                                  row.modelData.mute, row.modelData.solo)
                    }
                    AutomationDot {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        visible: row.hasVolumeAuto
                        hue: row.hue
                        tip: qsTr("Edit volume automation in Piano roll")
                        onClicked: root.mixLaneRequested(row.index, "volume")
                    }
                }

                Item {
                    Layout.preferredWidth: root.panWidth
                    Layout.preferredHeight: row.height
                    visible: root.showPan

                    PanDial {
                        id: pan

                        objectName: "trackPan"
                        readonly property bool numbers: root.showValues && MixerStyle.showPanValue
                        width: design === 3 ? parent.width - (row.hasPanAuto ? 15 : 0) : Math.max(24, Math.min(32, root.rowHeight - 12))
                        height: Math.min(32, row.height)
                        opacity: row.modelData.audible ? 1.0 : 0.6
                        anchors.verticalCenter: parent.verticalCenter
                        x: row.hasPanAuto || numbers || design === 3 ? 0 : (parent.width - width) / 2
                        stacked: numbers
                        tint: row.hue
                        stored: row.modelData.pan
                        tip: (row.hasPanAuto ? qsTr("At the start: %1") : "%1").arg(
                                 value < -0.005 ? qsTr("Pan %1 % left").arg(Math.round(-value * 100))
                                                : value > 0.005 ? qsTr("Pan %1 % right").arg(Math.round(value * 100))
                                                                : qsTr("Pan centre"))
                        onPreview: v => root.document.previewTrackMix(row.index, volume.value, v)
                        onCommit: v => root.document.setTrackMix(row.index, volume.value, v,
                                                                  row.modelData.mute, row.modelData.solo)
                    }
                    MixValue {
                        objectName: "trackPanValue"
                        visible: pan.numbers
                        pan: true
                        tint: row.hue
                        value: pan.value
                        width: 36
                        height: pan.design === 3 ? 15 : 24
                        x: pan.design === 3 ? (pan.width - width) / 2 : pan.width + 1
                        y: pan.design === 3 ? parent.height / 2 : (parent.height - height) / 2
                        onCommit: v => pan.commit(v)
                        onMenuRequested: pan.openMenu()
                    }
                    AutomationDot {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        visible: row.hasPanAuto
                        hue: row.hue
                        tip: qsTr("Edit pan automation in Piano roll")
                        onClicked: root.mixLaneRequested(row.index, "pan")
                    }
                }

                Row {
                    visible: root.instruments
                    Layout.preferredWidth: 88
                    layoutDirection: Qt.RightToLeft
                    spacing: 2

                    IconButton {
                        implicitWidth: root.rowButtonSize
                        implicitHeight: root.rowButtonSize
                        padding: Math.max(4, Math.round((root.rowButtonSize - root.rowIconSize) / 2))
                        visible: tracksView.count > 1
                        opacity: rowHover.hovered || hovered || visualFocus || row.current ? 1.0 : 0.45
                        danger: true
                        iconPath: Icons.trash
                        tip: qsTr("Remove track")
                        onClicked: root.document.removeTrack(row.index)
                    }
                    IconButton {
                        implicitWidth: root.rowButtonSize
                        implicitHeight: root.rowButtonSize
                        padding: Math.max(4, Math.round((root.rowButtonSize - root.rowIconSize) / 2))
                        visible: row.modelData.fretted === true
                        opacity: rowHover.hovered || hovered || visualFocus || row.current ? 1.0 : 0.55
                        iconPath: Icons.tuning
                        tip: qsTr("Tuning and capo")
                        onClicked: root.tuningRequested(row.index)
                    }
                    IconButton {
                        id: soundBtn

                        implicitWidth: root.rowButtonSize
                        implicitHeight: root.rowButtonSize
                        padding: Math.max(4, Math.round((root.rowButtonSize - root.rowIconSize) / 2))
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

            MouseArea {
                id: rowEdge

                property real pressedAt: 0

                objectName: "trackRowEdge"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 5
                z: 1
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SizeVerCursor
                Accessible.ignored: true
                onPressed: mouse => {
                    pressedAt = mapToItem(root, mouse.x, mouse.y).y;
                    root.beginRowResize(row.index);
                }
                onPositionChanged: mouse => {
                    if (pressed)
                        root.updateRowResize(mapToItem(root, mouse.x, mouse.y).y - pressedAt);
                }
                onDoubleClicked: root.resetRowHeight()
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: rowEdge.pressed || rowEdge.containsMouse ? 2 : 1
                visible: !row.current || rowEdge.pressed || rowEdge.containsMouse
                color: rowEdge.pressed || rowEdge.containsMouse ? Theme.accentInk : Theme.line
                opacity: rowEdge.pressed || rowEdge.containsMouse ? 1.0 : 0.5
            }
        }
    }

    Loader {
        active: root.timeline
        x: root.side
        width: Math.max(0, root.timelineWidth - 8)
        height: root.height
        sourceComponent: TrackTimeline {
            document: root.document
            position: root.position
            speed: root.speed
            playing: root.playing
            rowHeight: root.rowHeight
            scroll: tracksView.contentY - tracksView.originY
            count: tracksView.count
            header: columnHeader.height
            footerHeight: master.height
            onSeek: (track, seconds) => {
                if (track >= 0)
                    root.document.focusTrack(track);
                root.seekRequested(seconds);
            }
            onRowResizeStarted: rowIndex => root.beginRowResize(rowIndex)
            onRowResizeUpdated: deltaY => root.updateRowResize(deltaY)
            onRowResizeReset: root.resetRowHeight()
        }
    }

    MouseArea {
        id: rowBoundary

        readonly property real scrollOffset: Math.max(0, tracksView.contentY - tracksView.originY)
        readonly property int topRowIndex: root.rowHeight > 0 ? Math.floor(scrollOffset / root.rowHeight) : 0
        readonly property real boundaryY: columnHeader.height + (topRowIndex + 1) * root.rowHeight - scrollOffset
        readonly property bool inViewport: tracksView.count > 0
                                           && boundaryY >= columnHeader.height + 2
                                           && boundaryY <= master.y - 2

        property real pressedAt: 0

        objectName: "trackRowBoundary"
        visible: inViewport
        x: 0
        y: Math.round(boundaryY - height / 2)
        width: Math.max(0, root.width - (tracksScroll.visible ? tracksScroll.width : 0))
        height: 6
        z: 2
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeVerCursor
        activeFocusOnTab: true
        Accessible.role: Accessible.Separator
        Accessible.name: qsTr("Track row height")

        Keys.onUpPressed: root.resizeRowHeight(root.rowHeight - 4)
        Keys.onDownPressed: root.resizeRowHeight(root.rowHeight + 4)
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal) {
                root.resizeRowHeight(root.rowHeight + 4);
                event.accepted = true;
            } else if (event.key === Qt.Key_Minus || event.key === Qt.Key_Underscore) {
                root.resizeRowHeight(root.rowHeight - 4);
                event.accepted = true;
            } else if (event.key === Qt.Key_Home) {
                root.resizeRowHeight(root.minRowHeight);
                event.accepted = true;
            } else if (event.key === Qt.Key_End) {
                root.resizeRowHeight(root.maxRowHeight);
                event.accepted = true;
            } else if (event.key === Qt.Key_0) {
                root.resetRowHeight();
                event.accepted = true;
            }
        }
        onPressed: mouse => {
            pressedAt = mapToItem(root, mouse.x, mouse.y).y;
            root.beginRowResize(topRowIndex);
        }
        onPositionChanged: mouse => {
            if (pressed)
                root.updateRowResize(mapToItem(root, mouse.x, mouse.y).y - pressedAt);
        }
        onDoubleClicked: root.resetRowHeight()

        Rectangle {
            anchors.centerIn: parent
            width: parent.width
            height: rowBoundary.pressed || rowBoundary.activeFocus || rowBoundary.containsMouse ? 2 : 1
            color: height > 1 ? Theme.accentInk : "transparent"
        }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            x: Math.max(8, Math.round(root.side / 2) - width / 2)
            visible: rowBoundary.pressed || rowBoundary.activeFocus || rowBoundary.containsMouse
            width: 28
            height: 3
            radius: 1.5
            color: rowBoundary.activeFocus || rowBoundary.pressed ? Theme.accentInk : Theme.gauge
        }
    }

    MouseArea {
        id: splitter

        objectName: "trackSplitter"
        visible: root.timeline && !root.folded
        x: root.side - width / 2
        width: 10
        height: parent.height
        z: 3
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeHorCursor
        activeFocusOnTab: true
        Accessible.role: Accessible.Separator
        Accessible.name: qsTr("Track controls width")
        onDoubleClicked: root.resizeSide(530)
        Keys.onLeftPressed: root.resizeSide(root.side - 12)
        Keys.onRightPressed: root.resizeSide(root.side + 12)
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                root.resizeSide(event.key === Qt.Key_Home ? root.minimum : root.maximum);
                event.accepted = true;
            }
        }
        onPositionChanged: mouse => {
            if (pressed)
                root.resizeSide(mapToItem(root, mouse.x, 0).x);
        }
        Rectangle {
            anchors.centerIn: parent
            width: splitter.pressed || splitter.activeFocus || splitter.containsMouse ? 2 : 1
            height: parent.height
            color: width > 1 ? Theme.accentInk : Theme.line
        }
        Rectangle {
            anchors.centerIn: parent
            width: 4
            height: 28
            radius: 2
            color: Theme.gauge
        }
    }

    Row {
        visible: root.timeline && !root.folded
        x: root.side - width - 6
        y: Math.round((master.y + master.height / 2) - height / 2)
        spacing: 0
        z: 4
        IconButton {
            objectName: "tracksNarrow"
            implicitWidth: 22
            implicitHeight: 24
            padding: 3
            iconPath: Icons.trackNarrow
            enabled: root.side > root.minimum
            tip: qsTr("Narrow track controls")
            onClicked: root.resizeSide(root.showValues ? 415 : root.shortNames ? root.minimum : 318)
        }
        IconButton {
            objectName: "tracksWiden"
            implicitWidth: 22
            implicitHeight: 24
            padding: 3
            iconPath: Icons.chevronRight
            enabled: root.side < root.maximum
            tip: qsTr("Widen track controls")
            onClicked: root.resizeSide(root.shortNames ? 415 : root.showValues ? root.maximum : 530)
        }
    }

    ProgramMenu {
        id: programMenu

        document: root.document
    }

    TrackColourPopup {
        id: trackColours

        document: root.document
    }
}
