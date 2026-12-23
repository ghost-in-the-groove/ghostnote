// SPDX-License-Identifier: AGPL-3.0-or-later
// The tuner, docked at the right of the score where the song panel also
// docks: the note heard, a needle for how far it is from in tune and the
// strings of the instrument. It listens only while it is open.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: root

    /// The score whose shown track the tuner follows; none without one.
    property ScoreDocument document: null
    property AudioController playback: null
    /// Whether it shows: it listens only then.
    property bool opened: false
    /// Keep the reference A4 for the next start (off for checks and
    /// screenshots).
    property bool remember: false

    signal closeRequested

    readonly property TunerController controller: tuner
    readonly property bool manual: tuner.selectedString >= 0
    readonly property int current: manual ? tuner.selectedString : tuner.hasReading ? tuner.stringIndex : -1

    // With a tuning, the nearest string and how far it is from its pitch;
    // chromatic, the nearest note.
    readonly property bool byString: current >= 0 && current < tuner.stringNames.length
    readonly property string target: byString ? tuner.stringNames[current] : ""
    readonly property string shownName: byString ? target.replace(/-?[0-9]+$/, "")
                                                 : tuner.hasReading ? tuner.noteName : ""
    readonly property string shownOctave: byString ? target.replace(/^[^0-9-]+/, "")
                                                   : tuner.hasReading ? String(tuner.octave) : ""
    readonly property real offset: manual && tuner.hasReading && tuner.targetHz > 0
                                   ? 1200 * Math.log2(tuner.frequency / tuner.targetHz)
                                   : byString ? tuner.stringCents : tuner.cents
    // Require steady recent estimates before reporting in-tune or direction,
    // while still showing the note and needle immediately.
    readonly property bool steady: tuner.hasReading && tuner.stable
    readonly property bool inTune: steady && Math.abs(offset) < tuner.inTuneCents
    readonly property bool isFlat: steady && !inTune && offset < 0
    readonly property bool isSharp: steady && !inTune && offset > 0
    readonly property bool unstable: tuner.hasReading && !tuner.stable
    // Shown but not listening: the input did not open, and says why.
    readonly property bool failed: tuner.errorMessage.length > 0
    // Listening and hearing next to nothing; `unheard` once that has lasted,
    // as with an input that opens and gives only silence (a microphone the
    // system keeps to itself).
    readonly property bool quiet: tuner.listening && tuner.level < 0.02
    property bool unheard: false

    readonly property string readingState: {
        if (failed)
            return "missing";
        if (!inputRequested || tuner.opening)
            return "opening";
        if (!tuner.hasReading)
            return unheard ? "silent-hint" : "silent";
        if (unstable)
            return "unstable";
        if (inTune)
            return "in-tune";
        return offset < 0 ? "flat" : "sharp";
    }

    readonly property string readingAnnouncement: {
        if (failed)
            return qsTr("No audio input");
        if (!inputRequested || tuner.opening)
            return qsTr("Opening the input…");
        if (!tuner.hasReading)
            return qsTr("Play a note");
        const note = shownName + shownOctave;
        const cents = signedCents(offset);
        if (inTune)
            return qsTr("%1, %2 cents, in tune").arg(note).arg(cents);
        if (isFlat)
            return qsTr("%1, %2 cents, flat, tune up").arg(note).arg(cents);
        if (isSharp)
            return qsTr("%1, %2 cents, sharp, tune down").arg(note).arg(cents);
        return qsTr("%1, %2 cents, unsteady").arg(note).arg(cents);
    }

    // Wide detached windows place the reading stage beside the controls so
    // both fit comfortably without shrinking the dial into a corner.
    readonly property bool wideLayout: width >= 560 && width >= height * 1.15
    readonly property real contentWidthAvail: Math.max(180, width - 24)
    readonly property real contentHeightAvail: Math.max(140, height - 41 - 24)
    readonly property real controlsWidthAvail: wideLayout ? Math.round(contentWidthAvail * 0.41)
                                                          : contentWidthAvail
    readonly property real readingWidthAvail: wideLayout ? contentWidthAvail - controlsWidthAvail - 24
                                                         : contentWidthAvail
    // The reading grows with either dimension in a detached window (ADR-0290).
    readonly property real grow: Math.max(92, Math.min(290, readingWidthAvail / 2.2,
        contentHeightAvail * (wideLayout ? 0.63 : 0.30))) / 150

    // The track and tuning followed last, so that a tuning picked by hand
    // stays until the track or its tuning changes.
    property string trackIcon: "electric-guitar"
    property string followed
    // Its body is made the first time it opens.
    property bool made: false
    readonly property bool panelReady: contents.status === Loader.Ready
    property bool inputRequested: false

    // JUCE constructs its device manager on the GUI thread. Let the panel
    // finish loading first and ignore an opening cancelled in the meantime.
    function requestInput() {
        inputRequested = opened && panelReady;
    }

    // Tunes to the shown track's strings at the caret's measure (ADR-0201),
    // when it has strings and they changed since the last time.
    function followTrack() {
        if (!document || document.track < 0)
            return;
        const shown = document.tuningAt(document.track, 0, document.caretMeasure);
        if (!shown.fretted)
            return;
        const key = document.track + " " + shown.notes;
        if (key === followed)
            return;
        followed = key;
        trackIcon = document.tracks[document.track]?.icon ?? "electric-guitar";
        tuner.showTuning(shown.notes, document.trackNames[document.track]);
    }

    /// A number with one decimal, written as the language writes it.
    function decimal(value: real): string {
        return Number(value).toLocaleString(Qt.locale(), "f", 1);
    }

    /// Whole cents with their sign: a tenth more would only flicker. Cut
    /// towards zero, so that the figure agrees with in tune: under five
    /// cents reads four at most.
    function signedCents(cents: real): string {
        const whole = Math.trunc(cents);
        return (whole > 0 ? "+" : whole < 0 ? "−" : "")
               + Number(Math.abs(whole)).toLocaleString(Qt.locale(), "f", 0);
    }

    function wake() {
        if (!opened) {
            inputRequested = false;
            if (panelReady) contents.item.dismiss();
            return;
        }
        followTrack();
        made = true;
        if (panelReady)
            Qt.callLater(requestInput);
    }

    color: Theme.bar
    onOpenedChanged: wake()
    onQuietChanged: if (!quiet) unheard = false
    Component.onCompleted: wake()

    TunerController {
        id: tuner

        active: root.inputRequested
        remember: root.remember
    }

    Timer {
        interval: 5000
        running: root.quiet
        onTriggered: root.unheard = true
    }

    Connections {
        target: root.document
        enabled: root.opened

        function onTrackChanged() {
            root.followTrack();
        }
        function onSongChanged() {
            root.followTrack();
        }
        function onCaretChanged() {
            root.followTrack();
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 6
            Layout.preferredHeight: 40
            spacing: 8

            Label {
                text: qsTr("Tuner")
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
            }

            Item {
                Layout.fillWidth: true
            }

            // While it listens, how loud the input is: bars that light from
            // the left, red when it clips. The pointer reads the device.
            Row {
                id: meter

                objectName: "tunerInputLevel"
                Layout.alignment: Qt.AlignVCenter
                Layout.rightMargin: 4
                visible: tuner.listening
                spacing: 2
                Accessible.role: Accessible.Indicator
                Accessible.name: qsTr("Input level")
                Accessible.description: tuner.deviceDescription

                Repeater {
                    model: 5

                    Rectangle {
                        required property int index

                        anchors.bottom: parent.bottom
                        width: 3
                        height: 4 + index * 2.5
                        radius: 1
                        color: tuner.level > 0.97 ? Theme.danger
                                                  : tuner.level * 5 > index ? Theme.accentInk : Theme.faint
                    }
                }

                HoverHandler {
                    id: meterHover
                }

                ToolTip.visible: meterHover.hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("Listening to %1").arg(tuner.deviceDescription)
            }

            IconButton {
                id: gear
                objectName: "tunerGear"
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 5
                iconPath: Icons.gear
                tip: qsTr("Tuner settings")
                enabled: root.panelReady
                onClicked: contents.item.configure()
            }

            IconButton {
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                iconPath: Icons.close
                tip: qsTr("Close")
                keys: KeyMap.labels["view.tuner"] ?? ""
                onClicked: root.closeRequested()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.line
        }

        Label {
            objectName: "tunerPending"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.opened && !root.panelReady
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: qsTr("Opening the input…")
            font.pixelSize: Theme.fontBody
            color: Theme.inkSoft
        }

        Loader {
            id: contents
            Layout.fillWidth: true
            Layout.fillHeight: true
            active: root.made
            visible: root.panelReady
            asynchronous: true
            sourceComponent: body
            onLoaded: Qt.callLater(root.requestInput)
        }
    }

    Rectangle {
        width: 1
        height: parent.height
        color: Theme.line
    }

    component FocusRing: Rectangle {
        anchors.fill: parent
        color: "transparent"
        radius: Theme.radiusCard
        border.color: Theme.accentInk
        visible: parent.activeFocus
    }

    Component {
        id: body

        Flickable {
            id: flick
            contentWidth: width
            contentHeight: Math.max(height, parts.height + 24)
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            ScrollBar.vertical: Scroll {}

            function configure() {
                settings.show(TunerSettings.General, gear, gear.width / 2, gear.height, -1);
            }
            function dismiss() {
                settings.close();
            }

            TunerSettings {
                id: settings
                instrumentIcon: picker.iconPath(tuner.tuning)
                tuner: root.controller
            }

            Item {
                id: parts
                objectName: "tunerParts"
                x: 12
                y: root.wideLayout ? Math.max(12, Math.round((flick.height - height) / 2)) : 12
                width: root.contentWidthAvail
                height: root.wideLayout ? Math.max(stage.height, controls.height)
                                        : stage.height + controls.height + 8

                Item {
                    id: stage
                    objectName: "tunerReadingStage"
                    width: root.readingWidthAvail
                    height: scope.y + (scope.visible ? scope.height : 3)
                    y: root.wideLayout ? (parts.height - height) / 2 : 0
                    Accessible.role: Accessible.Indicator
                    Accessible.name: root.readingAnnouncement
                    readonly property real size: 150 * root.grow

                    TunerDial {
                        id: dial
                        objectName: "tunerDial"
                        activeFocusOnTab: true
                        Accessible.name: settings.labels[TunerSettings.Meter]
                        Accessible.role: Accessible.Button
                        function openMenu() {
                            settings.show(TunerSettings.Meter, dial, width / 2, height / 2, -1);
                        }
                        Accessible.onPressAction: openMenu()
                        Keys.onMenuPressed: openMenu()
                        Keys.onReturnPressed: openMenu()
                        Keys.onSpacePressed: openMenu()
                        FocusRing {}
                        width: parent.width
                        height: stage.size
                        y: Math.max(13, reference.height - stage.size * 0.125)
                        style: settings.visible ? settings.draftDial : settings.dial
                        marks: settings.visible ? settings.draftMarks : settings.marks
                        reading: tuner.hasReading
                        cents: root.offset
                        tuned: root.inTune
                        name: root.shownName
                        octave: root.shownOctave
                        frequency: !(settings.visible ? settings.draftHz : settings.showHz) ? "" : tuner.hasReading
                                   ? qsTr("%1 Hz").arg(root.decimal(tuner.frequency))
                                   : root.manual ? qsTr("Target · %1 Hz").arg(root.decimal(tuner.targetHz)) : ""

                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.RightButton
                            onClicked: mouse => settings.show(TunerSettings.Meter, dial, mouse.x, mouse.y, -1)
                        }
                    }
                    TunerReference {
                        id: reference
                        width: parent.width
                        tuner: root.controller
                        playback: root.playback
                    }
                    Item {
                        id: reading
                        objectName: "tunerReadout"
                        width: parent.width
                        y: dial.y + dial.height + 9
                        height: Math.max(25, stage.size * 0.175)
                        readonly property string message: {
                            if (!tuner.hasReading) return root.readingAnnouncement;
                            if (root.unstable) return qsTr("Unsteady");
                            if (root.inTune) return qsTr("In tune");
                            return root.isFlat ? qsTr("Tune up") : qsTr("Tune down");
                        }
                        Row {
                            anchors.centerIn: parent
                            spacing: 9
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: (root.isFlat ? "↑  " : root.isSharp ? "↓  " : root.inTune ? "✓  " : "") + reading.message
                                color: root.inTune ? Theme.successInk : root.steady ? Theme.accentInk : Theme.inkSoft
                                font.pixelSize: Math.min(Theme.tunerWord, Math.max(14, stage.size * 0.109))
                                font.weight: Font.DemiBold
                                width: Math.min(implicitWidth, stage.width - (tuner.hasReading ? cents.width + 22 : 0))
                                elide: Text.ElideRight
                            }
                            Rectangle {
                                visible: tuner.hasReading
                                anchors.verticalCenter: parent.verticalCenter
                                width: 1
                                height: reading.height * 0.62
                                color: Theme.gauge
                            }
                            Text {
                                id: cents
                                objectName: "tunerCents"
                                visible: tuner.hasReading
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("%1 cents").arg(root.signedCents(root.offset))
                                color: Theme.ink
                                font.pixelSize: Math.min(Theme.tunerWord * 0.8, Math.max(12, stage.size * 0.085))
                            }
                        }
                    }

                    Item {
                        id: scope
                        objectName: "tunerScope"
                        activeFocusOnTab: true
                        Accessible.name: settings.labels[TunerSettings.String]
                        Accessible.role: Accessible.Button
                        function openMenu() {
                            settings.show(TunerSettings.String, scope, width / 2, height / 2, -1);
                        }
                        Accessible.onPressAction: openMenu()
                        Keys.onMenuPressed: openMenu()
                        Keys.onReturnPressed: openMenu()
                        Keys.onSpacePressed: openMenu()
                        FocusRing {}
                        visible: settings.visible ? settings.draftWire : settings.wire
                        width: parent.width * 0.89
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: reading.y + reading.height + 1
                        height: stage.size * 0.247
                        TunerStrings {
                            id: horizontal
                            anchors.fill: parent
                            tuner: root.controller
                            toneHz: reference.toneHz
                            horizontal: true
                            live: true
                            speed: settings.visible ? settings.draftSpeed : settings.speed
                            ink: root.inTune ? Theme.successInk : Theme.accentInk
                            readonly property real midi: 69 + 12 * Math.log2(Math.max(1, tuner.targetHz) / tuner.a4)
                            thickness: Math.max(1, Math.min(5.5, Math.max(1.65, 1.65 + (66 - midi) * 0.092)) * height / 100)
                        }
                        Repeater {
                            model: 2
                            Rectangle {
                                required property int index
                                x: index * scope.width - width / 2
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.max(6, stage.size * 0.042)
                                height: width * 1.4
                                radius: 2
                                gradient: Gradient {
                                    GradientStop { position: 0; color: Theme.gauge }
                                    GradientStop { position: 0.35; color: Theme.inkSoft }
                                    GradientStop { position: 1; color: Theme.gauge }
                                }
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: parent.width * 0.7
                                    height: width
                                    radius: width / 2
                                    color: Theme.bar
                                    border.color: Theme.accentInk
                                }
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.RightButton
                            onClicked: mouse => settings.show(TunerSettings.String, scope, mouse.x, mouse.y, -1)
                        }
                    }
                }

                Rectangle {
                    visible: root.wideLayout
                    x: stage.width + 12
                    width: 1
                    height: parts.height
                    color: Theme.line
                }

                Column {
                    id: controls
                    objectName: "tunerControls"
                    width: root.controlsWidthAvail
                    x: root.wideLayout ? parts.width - width : 0
                    y: root.wideLayout ? (parts.height - height) / 2 : stage.height + 8
                    spacing: 7

                    PlainLabel {
                        objectName: "tunerInputReason"
                        visible: root.failed
                        width: parent.width
                        text: tuner.errorMessage
                        color: Theme.inkSoft
                        font.pixelSize: Theme.fontSmall
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        Accessible.name: text
                        activeFocusOnTab: truncated
                        HoverHandler { id: reasonHover }
                        ToolTip.visible: truncated && (reasonHover.hovered || activeFocus)
                        ToolTip.text: text
                    }
                    TextButton {
                        objectName: "tunerRetryButton"
                        visible: root.failed
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: qsTr("Retry input")
                        kind: "main"
                        Accessible.description: qsTr("Open the microphone again after checking the connection and permissions.")
                        onClicked: tuner.retry()
                    }
                    Item {
                        width: parent.width
                        height: Theme.control + 8

                        Picker {
                            id: picker
                            objectName: "tunerTuningPicker"
                            height: parent.height
                            width: Math.min(Theme.scaled(root.wideLayout ? 236 : 218), parent.width - (autoSwitch.visible ? autoSwitch.width + 6 : 0))
                            filled: true
                            font.weight: Font.DemiBold
                            model: tuner.tuningLabels
                            currentIndex: tuner.tuning
                            readonly property bool compact: width < Theme.scaled(185)
                            leftPadding: compact ? 6 : 10
                            rightPadding: compact ? 24 : 28
                            font.pixelSize: compact ? Theme.fontSmall : Theme.fontBody
                            readonly property string fullLabel: {
                                if (tuner.customized) return qsTr("Custom tuning");
                                return currentText.replace(/, (.)/, (match, initial) => " · " + initial.toLocaleUpperCase());
                            }
                            TextMetrics {
                                id: labelMetrics
                                font: picker.font
                                text: picker.fullLabel
                            }
                            displayText: labelMetrics.advanceWidth <= availableWidth - 22 ? fullLabel
                                         : fullLabel.split(" · ").pop()
                            iconSolid: true
                            icons: tuner.tuningIcons.map(key => Icons.instrument(key || root.trackIcon))
                            onActivated: index => tuner.tuning = index
                            Accessible.name: qsTr("Instrument and tuning")
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: fullLabel
                        }
                        TunerControls {
                            id: autoSwitch
                            objectName: "tunerAuto"
                            visible: tuner.stringNames.length > 0
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.right: parent.right
                            text: qsTr("Auto")
                            checked: !root.manual
                            Accessible.name: qsTr("Automatic string detection")
                            onToggled: tuner.selectedString = checked ? -1 : Math.max(0, root.current)
                        }
                    }
                    TunerHead {
                        id: head
                        objectName: "tunerStrings"
                        activeFocusOnTab: true
                        Accessible.name: settings.labels[TunerSettings.Instrument]
                        Accessible.role: Accessible.Button
                        function openMenu() {
                            settings.show(TunerSettings.Instrument, head, width / 2, height / 2, -1);
                        }
                        Accessible.onPressAction: openMenu()
                        Keys.onMenuPressed: openMenu()
                        Keys.onReturnPressed: openMenu()
                        Keys.onSpacePressed: openMenu()
                        FocusRing {}
                        visible: tuner.stringNames.length > 0
                        width: parent.width
                        readonly property real drawingWidth: Math.min(width, root.wideLayout ? 440 : Math.max(260, Math.min(336, root.height * 0.36)))
                        height: Math.max(136, Math.min(400, bridge ? width * 0.86 : drawingWidth * plateHeight / 440,
                            root.contentHeightAvail - (root.wideLayout ? 0 : stage.height + 8)
                            - picker.height - 29 - (root.failed ? 70 : 0)))
                        tuner: root.controller
                        design: settings.visible ? settings.draftHead : settings.head
                        neck: settings.visible ? settings.draftNeck : settings.neck
                        strum: settings.visible ? settings.draftStrum : settings.strum
                        motion: settings.visible ? settings.draftMotion : settings.motion
                        toneHz: reference.toneHz
                        current: root.current
                        tuned: root.inTune
                        onPicked: index => tuner.selectedString = index
                        onPlucked: index => horizontal.pluck(tuner.stringHz(index))
                        onEdit: index => settings.show(TunerSettings.Notes, head, width / 2, 0, index)
                        MouseArea {
                            z: -1
                            anchors.fill: parent
                            acceptedButtons: Qt.RightButton
                            onClicked: mouse => settings.show(TunerSettings.Instrument, head, mouse.x, mouse.y, -1)
                        }
                    }
                    Label {
                        objectName: "tunerSilentHint"
                        visible: root.unheard && !tuner.hasReading
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Nothing is heard. Check that the microphone is connected and that Ghostnote may use it.")
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                    }
                    PlainLabel {
                        objectName: "tunerDevice"
                        width: parent.width
                        visible: text.length > 0
                        text: tuner.deviceDescription
                        horizontalAlignment: Text.AlignHCenter
                        color: Theme.inkSoft
                        font.pixelSize: Theme.fontCaption
                        elide: Text.ElideRight
                        HoverHandler { id: deviceHover }
                        ToolTip.visible: deviceHover.hovered && truncated
                        ToolTip.delay: Theme.tipDelay
                        ToolTip.text: text
                    }
                }
            }
        }
    }
}
