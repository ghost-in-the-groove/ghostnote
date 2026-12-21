// SPDX-License-Identifier: AGPL-3.0-or-later
// The tuner, docked at the right of the score where the song panel also
// docks: the note heard, a needle for how far it is from in tune and the
// strings of the instrument. It listens only while it is open.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import Ghostnote.App

Rectangle {
    id: root

    /// The score whose shown track the tuner follows; none without one.
    property ScoreDocument document: null
    /// Whether it shows: it listens only then.
    property bool opened: false
    /// Keep the reference A4 for the next start (off for checks and
    /// screenshots).
    property bool remember: false

    signal closeRequested

    // With a tuning, the nearest string and how far it is from its pitch;
    // chromatic, the nearest note.
    readonly property bool byString: tuner.hasReading && tuner.stringIndex >= 0
                                     && tuner.stringIndex < tuner.stringNames.length
    readonly property string target: byString ? tuner.stringNames[tuner.stringIndex] : ""
    readonly property string shownName: byString ? target.replace(/-?[0-9]+$/, "")
                                                 : tuner.hasReading ? tuner.noteName : ""
    readonly property string shownOctave: byString ? target.replace(/^[^0-9-]+/, "")
                                                   : tuner.hasReading ? String(tuner.octave) : ""
    readonly property real offset: byString ? tuner.stringCents : tuner.cents
    readonly property real clampedOffset: Math.max(-50, Math.min(50, offset))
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
    readonly property real sidePanelWidth: Math.min(280, Math.max(210, Math.round(contentWidthAvail * 0.38)))
    readonly property real readingWidthAvail: wideLayout
                                              ? Math.max(200, contentWidthAvail - sidePanelWidth - 16)
                                              : contentWidthAvail
    readonly property real controlsWidthAvail: wideLayout ? sidePanelWidth : contentWidthAvail
    readonly property real widthScale: Math.max(0.6, (readingWidthAvail - 16) / 280)
    readonly property real readingHeightBudget: wideLayout
                                                ? contentHeightAvail
                                                : contentHeightAvail - (tuner.stringNames.length > 0 ? 194 : 148)
    readonly property real heightScale: height > 120
                                        ? Math.max(0.6, readingHeightBudget / 286)
                                        : widthScale
    /// How much larger or smaller than its 320 px baseline the reading is
    /// drawn, bounded by both width and height (ADR-0290).
    readonly property real grow: Math.max(0.6, Math.min(1.85, widthScale, heightScale))

    // The track and tuning followed last, so that a tuning picked by hand
    // stays until the track or its tuning changes.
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
        tuner.showTuning(shown.notes, document.trackNames[document.track]);
    }

    /// A size of the reading from Theme, grown with the pane.
    function sized(size: real): int {
        return Math.round(size * grow);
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

    Component {
        id: body

        Flickable {
            id: flick

            contentWidth: width
            contentHeight: parts.implicitHeight + 24
            boundsBehavior: Flickable.StopAtBounds
            clip: true

            ScrollBar.vertical: Scroll {}

            GridLayout {
                id: parts

                objectName: "tunerParts"
                x: 12
                y: root.wideLayout ? Math.max(12, Math.round((flick.height - implicitHeight) / 2)) : 12
                width: flick.width - 24
                columns: root.wideLayout ? 2 : 1
                columnSpacing: 16
                rowSpacing: 12

                // Zone 1: the reading stage — arc, target zone, note, direction
                // arrows, cents and unambiguous state pill.
                Rectangle {
                    id: readingStage

                    objectName: "tunerReadingStage"
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    implicitHeight: stageColumn.implicitHeight + 16
                    radius: 12
                    color: root.inTune ? Theme.successWash : "transparent"
                    border.width: root.inTune ? 2 : 1
                    border.color: root.inTune ? Theme.success : Theme.line
                    Accessible.role: Accessible.StaticText
                    Accessible.name: root.readingAnnouncement

                    Behavior on color {
                        ColorAnimation {
                            duration: Theme.calm
                        }
                    }

                    ColumnLayout {
                        id: stageColumn

                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 8
                        spacing: 6

                        // The reading, made to be read from a metre: an arc from ♭ to
                        // ♯ over -50 to +50 cents with the marker on it, and in it the
                        // note between two arrows.
                        Item {
                            id: gauge

                            objectName: "tunerGauge"
                            readonly property real radius: 124 * root.grow
                            readonly property real centerY: radius + 16 * root.grow
                            readonly property real degreesPerCent: 1.2
                            readonly property real noteBaseline: 136 * root.grow
                            // The arrows, level with the middle of the note's capitals.
                            readonly property real arrowX: 88 * root.grow
                            readonly property real arrowY: noteBaseline - root.sized(Theme.tunerNote) * 0.36

                            Layout.fillWidth: true
                            Layout.preferredHeight: noteBaseline + 12 * root.grow

                            // The scale, faded while there is no input to read.
                            Item {
                                anchors.fill: parent
                                opacity: root.failed ? 0.38 : 1

                                Shape {
                                    anchors.fill: parent
                                    preferredRendererType: Shape.CurveRenderer

                                    ShapePath {
                                        strokeColor: Theme.gauge
                                        strokeWidth: 5 * root.grow
                                        fillColor: "transparent"
                                        capStyle: ShapePath.RoundCap

                                        PathAngleArc {
                                            centerX: gauge.width / 2
                                            centerY: gauge.centerY
                                            radiusX: gauge.radius
                                            radiusY: gauge.radius
                                            startAngle: -150
                                            sweepAngle: 120
                                        }
                                    }
                                    ShapePath {
                                        strokeColor: Theme.success
                                        strokeWidth: 5 * root.grow
                                        fillColor: "transparent"
                                        capStyle: ShapePath.RoundCap

                                        PathAngleArc {
                                            centerX: gauge.width / 2
                                            centerY: gauge.centerY
                                            radiusX: gauge.radius
                                            radiusY: gauge.radius
                                            startAngle: -90 - tuner.inTuneCents * gauge.degreesPerCent
                                            sweepAngle: 2 * tuner.inTuneCents * gauge.degreesPerCent
                                        }
                                    }
                                }

                                // Directional offset arc from top center to the note's cents.
                                Shape {
                                    anchors.fill: parent
                                    visible: tuner.hasReading && !root.inTune
                                             && Math.abs(root.clampedOffset) > 0.5
                                    preferredRendererType: Shape.CurveRenderer

                                    ShapePath {
                                        strokeColor: root.unstable ? Theme.inkSoft : Theme.accentInk
                                        strokeWidth: 7 * root.grow
                                        fillColor: "transparent"
                                        capStyle: ShapePath.RoundCap

                                        PathAngleArc {
                                            centerX: gauge.width / 2
                                            centerY: gauge.centerY
                                            radiusX: gauge.radius
                                            radiusY: gauge.radius
                                            startAngle: -90
                                            sweepAngle: root.clampedOffset * gauge.degreesPerCent
                                        }
                                    }
                                }

                                Shape {
                                    anchors.fill: parent
                                    visible: root.inTune
                                    preferredRendererType: Shape.CurveRenderer

                                    ShapePath {
                                        strokeColor: Theme.success
                                        strokeWidth: 9 * root.grow
                                        fillColor: "transparent"
                                        capStyle: ShapePath.RoundCap

                                        // What counts as in tune, either side of the top:
                                        // thicker while the note is in it.
                                        PathAngleArc {
                                            centerX: gauge.width / 2
                                            centerY: gauge.centerY
                                            radiusX: gauge.radius
                                            radiusY: gauge.radius
                                            startAngle: -90 - tuner.inTuneCents * gauge.degreesPerCent
                                            sweepAngle: 2 * tuner.inTuneCents * gauge.degreesPerCent
                                        }
                                    }
                                }

                                Repeater {
                                    model: 21

                                    Rectangle {
                                        required property int index

                                        Accessible.ignored: true
                                        x: gauge.width / 2 - width / 2
                                        y: gauge.centerY - gauge.radius + 10 * root.grow
                                        width: Math.round(2 * root.grow)
                                        height: (index % 5 === 0 ? 11 : 6) * root.grow
                                        radius: 1
                                        color: Theme.gauge
                                        antialiasing: true
                                        transform: Rotation {
                                            origin.x: width / 2
                                            origin.y: gauge.radius - 10 * root.grow
                                            angle: (index - 10) * 5 * gauge.degreesPerCent
                                        }
                                    }
                                }

                                // ♭ and ♯ above the ends of the arc, from the music font;
                                // the active side stands out in full contrast.
                                Repeater {
                                    model: 2

                                    MusicSymbol {
                                        required property int index
                                        readonly property int side: index === 0 ? -1 : 1
                                        readonly property bool activeSide: side < 0 ? root.isFlat : root.isSharp
                                        readonly property bool passed: tuner.hasReading && root.offset * side > 50

                                        Accessible.ignored: true
                                        x: Math.max(2, Math.min(gauge.width - width - 2,
                                                                gauge.width / 2 + side * gauge.radius * 0.86 - width / 2))
                                        y: gauge.centerY - gauge.radius * 0.78 - height / 2
                                        symbol: side < 0 ? "\uE260" : "\uE262"
                                        size: Theme.tunerSign * root.grow
                                        color: activeSide || passed ? Theme.ink : Theme.inkSoft
                                        scale: passed ? 1.25 : 1

                                        Behavior on scale {
                                            NumberAnimation {
                                                duration: Theme.calm
                                            }
                                        }
                                    }
                                }
                            }

                            // The note, inside the arc; before one is heard, what to do.
                            Row {
                                id: noteRow

                                objectName: "tunerNoteRow"
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: gauge.noteBaseline - noteName.baselineOffset
                                visible: tuner.hasReading
                                spacing: 2

                                Text {
                                    id: noteName

                                    objectName: "tunerNoteName"
                                    text: root.shownName
                                    textFormat: Text.PlainText
                                    font.pixelSize: root.sized(Theme.tunerNote)
                                    font.weight: Font.Bold
                                    color: root.inTune ? Theme.successInk : Theme.ink

                                    Behavior on color {
                                        ColorAnimation {
                                            duration: Theme.calm
                                        }
                                    }
                                }
                                Text {
                                    id: noteOctave

                                    objectName: "tunerNoteOctave"
                                    y: noteName.baselineOffset - noteOctave.baselineOffset
                                    text: root.shownOctave
                                    textFormat: Text.PlainText
                                    font.pixelSize: root.sized(Theme.tunerOctave)
                                    font.weight: Font.DemiBold
                                    color: root.inTune ? Theme.successInk : Theme.ink

                                    Behavior on color {
                                        ColorAnimation {
                                            duration: Theme.calm
                                        }
                                    }
                                }
                            }
                            Label {
                                objectName: "tunerPrompt"
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: gauge.arrowY - height / 2
                                width: Math.min(implicitWidth, Math.max(40, gauge.width - 16))
                                visible: !tuner.hasReading && !root.failed
                                horizontalAlignment: Text.AlignHCenter
                                elide: Text.ElideRight
                                // The input opens on a worker: a moment, longer for
                                // a device that wakes up.
                                text: !root.inputRequested || tuner.opening ? qsTr("Opening the input…") : qsTr("Play a note")
                                font.pixelSize: root.sized(Theme.tunerWord)
                                font.weight: Font.DemiBold
                                color: Theme.inkSoft
                            }

                            Icon {
                                objectName: "tunerNoInputIcon"
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: gauge.arrowY - height / 2
                                width: root.sized(Theme.tunerArrow)
                                height: root.sized(Theme.tunerArrow)
                                visible: root.failed
                                path: Icons.noInput
                                color: Theme.ink
                            }

                            // An arrow either side of the note, pointing to the
                            // middle: the one on the side the note is on lights up,
                            // and in tune both do, in green.
                            Repeater {
                                model: 2

                                Icon {
                                    required property int index
                                    readonly property int side: index === 0 ? -1 : 1
                                    readonly property bool activeDirection: (side < 0 && root.isFlat)
                                                                            || (side > 0 && root.isSharp)
                                    readonly property real arrowDistance: Math.min(
                                        gauge.width / 2 - width / 2 - 2,
                                        Math.max(gauge.arrowX, noteRow.width / 2 + width / 2 + 8 * root.grow))

                                    objectName: side < 0 ? "tunerArrowLeft" : "tunerArrowRight"
                                    x: gauge.width / 2 + side * arrowDistance - width / 2
                                    y: gauge.arrowY - height / 2
                                    width: root.sized(Theme.tunerArrow)
                                    height: root.sized(Theme.tunerArrow)
                                    visible: tuner.hasReading
                                    rotation: side < 0 ? 0 : 180
                                    path: Icons.towards
                                    filled: true
                                    color: root.inTune ? Theme.success
                                                       : activeDirection ? Theme.accentInk : Theme.faint

                                    Behavior on color {
                                        ColorAnimation {
                                            duration: Theme.quick
                                        }
                                    }
                                }
                            }

                            // The marker slides along the arc, and shows only while a
                            // note is heard: out of tune a ring, in tune a green disc
                            // with a tick, unstable a muted ring.
                            Item {
                                x: gauge.width / 2
                                y: gauge.centerY - gauge.radius
                                width: 0
                                height: gauge.radius
                                visible: tuner.hasReading
                                transformOrigin: Item.Bottom
                                rotation: tuner.hasReading ? root.clampedOffset * gauge.degreesPerCent : 0

                                Behavior on rotation {
                                    SpringAnimation {
                                        spring: 3.5
                                        damping: 0.32
                                        epsilon: 0.05
                                    }
                                }

                                Rectangle {
                                    readonly property real size: (root.inTune ? 30 : 24) * root.grow

                                    x: -width / 2
                                    y: -height / 2
                                    width: size
                                    height: size
                                    radius: size / 2
                                    color: root.inTune ? Theme.success : Theme.bar
                                    border.color: root.inTune ? Theme.bar
                                                              : root.unstable ? Theme.inkSoft : Theme.accentInk
                                    border.width: 3 * root.grow

                                    Icon {
                                        anchors.centerIn: parent
                                        width: 20 * root.grow
                                        height: 20 * root.grow
                                        visible: root.inTune
                                        path: Icons.check
                                        lineWidth: 3
                                        color: Theme.bar
                                    }
                                }
                                Rectangle {
                                    x: -width / 2
                                    y: 16 * root.grow
                                    width: 2 * root.grow
                                    height: 18 * root.grow
                                    radius: 1
                                    color: root.inTune ? Theme.success
                                                       : root.unstable ? Theme.inkSoft : Theme.accentInk
                                }
                            }
                        }

                        // How far, in whole cents in a cell of fixed width, and an
                        // explicit state pill; they keep their room while nothing
                        // is heard, where a hint shows once the input stays silent.
                        Item {
                            objectName: "tunerReadout"
                            Layout.fillWidth: true
                            Layout.preferredHeight: reading.implicitHeight
                            visible: !root.failed

                            ColumnLayout {
                                id: reading

                                width: parent.width
                                spacing: 4
                                opacity: tuner.hasReading ? 1 : 0

                                RowLayout {
                                    Layout.alignment: Qt.AlignHCenter
                                    Layout.maximumWidth: reading.width
                                    spacing: 6

                                    Label {
                                        id: centsFigure

                                        objectName: "tunerCents"
                                        Layout.preferredWidth: Math.ceil(widestCents.advanceWidth)
                                        Layout.alignment: Qt.AlignBaseline
                                        horizontalAlignment: Text.AlignRight
                                        text: root.signedCents(root.offset)
                                        textFormat: Text.PlainText
                                        font.pixelSize: root.sized(Theme.tunerCents)
                                        font.weight: Font.DemiBold
                                        font.preferShaping: false
                                        font.features: {
                                            "tnum": 1
                                        }
                                        color: root.inTune ? Theme.successInk
                                                           : root.unstable ? Theme.inkSoft : Theme.ink

                                        TextMetrics {
                                            id: widestCents

                                            font: centsFigure.font
                                            text: "−888"
                                        }
                                    }
                                    Label {
                                        Layout.alignment: Qt.AlignBaseline
                                        text: qsTr("cents")
                                        font.pixelSize: root.sized(Theme.fontTitle)
                                        color: Theme.inkSoft
                                    }
                                }

                                Rectangle {
                                    id: stateBadge

                                    objectName: "tunerStateBadge"
                                    Layout.alignment: Qt.AlignHCenter
                                    Layout.maximumWidth: Math.max(80, reading.width - 8)
                                    implicitWidth: Math.min(Layout.maximumWidth, badgeRow.implicitWidth + 24)
                                    implicitHeight: badgeRow.implicitHeight + 10
                                    radius: implicitHeight / 2
                                    color: root.inTune ? Theme.successWash
                                                       : (root.isFlat || root.isSharp) ? Theme.accentWash
                                                                                       : "transparent"
                                    border.width: root.inTune ? 1.5 : 1
                                    border.color: root.inTune ? Theme.success
                                                              : (root.isFlat || root.isSharp) ? Theme.accentInk
                                                                                              : Theme.gauge

                                    RowLayout {
                                        id: badgeRow

                                        anchors.centerIn: parent
                                        spacing: 6

                                        Icon {
                                            Layout.preferredWidth: root.sized(Theme.tunerWord)
                                            Layout.preferredHeight: root.sized(Theme.tunerWord)
                                            visible: root.inTune
                                            path: Icons.check
                                            lineWidth: 2.6
                                            color: Theme.successInk
                                        }
                                        Label {
                                            objectName: "tunerStateLabel"
                                            Layout.maximumWidth: Math.max(40, reading.width - 44)
                                            text: root.inTune ? qsTr("In tune")
                                                  : root.isFlat ? qsTr("Flat · Tune up")
                                                  : root.isSharp ? qsTr("Sharp · Tune down")
                                                  : qsTr("Unsteady")
                                            font.pixelSize: root.sized(Theme.tunerWord)
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                            color: root.inTune ? Theme.successInk
                                                               : (root.isFlat || root.isSharp) ? Theme.accentInk
                                                                                               : Theme.inkSoft
                                        }
                                    }
                                }

                                Label {
                                    objectName: "tunerDetail"
                                    Layout.fillWidth: true
                                    Layout.topMargin: 2
                                    horizontalAlignment: Text.AlignHCenter
                                    elide: Text.ElideRight
                                    // Chromatic, the note is the one heard.
                                    text: root.unstable
                                          ? qsTr("Hold the note steady")
                                          : root.byString
                                            ? qsTr("Heard %1%2 · %3 Hz").arg(tuner.noteName).arg(tuner.octave)
                                              .arg(root.decimal(tuner.frequency))
                                            : qsTr("%1 Hz").arg(root.decimal(tuner.frequency))
                                    textFormat: Text.PlainText
                                    font.pixelSize: Theme.fontSmall
                                    font.preferShaping: false
                                    color: Theme.inkSoft
                                }
                            }

                            Label {
                                objectName: "tunerSilentHint"
                                anchors.centerIn: parent
                                width: parent.width
                                visible: root.unheard && !tuner.hasReading
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("Nothing is heard. Check that the microphone is connected and that Ghostnote may use it.")
                                font.pixelSize: Theme.fontBody
                                color: Theme.inkSoft
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }

                // Zone 2: retry prompt (when failed), string chips, tuning picker,
                // reference A4 and device label — always separate from the stage.
                ColumnLayout {
                    id: controls

                    objectName: "tunerControls"
                    Layout.fillWidth: !root.wideLayout
                    Layout.preferredWidth: root.wideLayout ? root.sidePanelWidth : -1
                    Layout.maximumWidth: root.wideLayout ? root.sidePanelWidth : Number.POSITIVE_INFINITY
                    Layout.alignment: root.wideLayout ? Qt.AlignVCenter : Qt.AlignTop
                    spacing: 10

                    // No input: what is wrong, what to do about it, the system's
                    // reason and a way to try again.
                    ColumnLayout {
                        objectName: "tunerRetrySection"
                        Layout.fillWidth: true
                        visible: root.failed
                        spacing: 6

                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("No audio input")
                            font.pixelSize: root.sized(Theme.tunerWord)
                            font.weight: Font.DemiBold
                            color: Theme.ink
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("Connect a microphone, or let Ghostnote use it in the system's privacy settings.")
                            font.pixelSize: Theme.fontBody
                            color: Theme.ink
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            objectName: "tunerInputReason"
                            text: tuner.errorMessage
                            textFormat: Text.PlainText
                            Accessible.name: text
                            activeFocusOnTab: truncated
                            HoverHandler { id: reasonHover }
                            ToolTip.visible: truncated && (reasonHover.hovered || activeFocus)
                            ToolTip.text: text
                            font.pixelSize: Theme.fontSmall
                            color: Theme.inkSoft
                            wrapMode: Text.Wrap
                            elide: Text.ElideRight
                            maximumLineCount: 2
                        }
                        TextButton {
                            objectName: "tunerRetryButton"
                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: 4
                            kind: "main"
                            text: qsTr("Retry input")
                            Accessible.description: qsTr("Open the microphone again after checking the connection and permissions.")
                            onClicked: tuner.retry()
                        }
                    }

                    // The strings, lowest first: the one heard wears the chosen
                    // state, green once it is in tune. Chips size from the
                    // controls column so eight fit even in narrow or side-by-side panels.
                    RowLayout {
                        id: strings

                        objectName: "tunerStrings"
                        readonly property int count: tuner.stringNames.length
                        readonly property real availableWidth: Math.max(120, root.controlsWidthAvail)
                        readonly property int chipSpacing: count > 6 || availableWidth < 260 ? 4 : 6
                        readonly property real size: Math.max(
                            18, Math.min(Math.round(34 * root.grow),
                                         Math.floor((availableWidth - chipSpacing * Math.max(0, count - 1))
                                                    / Math.max(1, count))))

                        Layout.alignment: Qt.AlignHCenter
                        Layout.maximumWidth: root.controlsWidthAvail
                        Layout.topMargin: 4
                        visible: count > 0
                        spacing: chipSpacing

                        Repeater {
                            model: tuner.stringNames

                            Rectangle {
                                id: chip

                                required property int index
                                required property string modelData
                                readonly property bool current: root.byString && index === tuner.stringIndex
                                readonly property bool tuned: current && root.inTune

                                Layout.preferredWidth: strings.size
                                Layout.preferredHeight: strings.size
                                radius: strings.size / 2
                                color: tuned ? Theme.successWash : current ? Theme.accentWash : "transparent"
                                border.color: tuned ? Theme.success : current ? Theme.accentInk : Theme.gauge
                                border.width: current ? 2 : 1

                                Label {
                                    anchors.centerIn: parent
                                    width: parent.width - 2
                                    horizontalAlignment: Text.AlignHCenter
                                    elide: Text.ElideRight
                                    text: chip.modelData.replace(/-?[0-9]+$/, "")
                                    font.pixelSize: Math.min(root.sized(Theme.fontTitle),
                                                             Math.max(10, Math.floor(strings.size * 0.48)))
                                    font.weight: Font.DemiBold
                                    color: chip.current && !chip.tuned ? Theme.accentInk : Theme.ink
                                }

                                // Only the pointer reads the string's number and
                                // octave; the big letter names the one heard.
                                HoverHandler {
                                    id: chipHover
                                }

                                ToolTip.visible: chipHover.hovered
                                ToolTip.delay: Theme.tipDelay
                                ToolTip.text: qsTr("String %1: %2").arg(tuner.stringNames.length - index)
                                              .arg(modelData)
                            }
                        }
                    }

                    // Its name above it, and the whole width under it, so that
                    // long names ("Guitarra, medio tono abajo") are not cut.
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        spacing: 4

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Instrument and tuning")
                            font.pixelSize: Theme.fontSmall
                            color: Theme.inkSoft
                            elide: Text.ElideRight
                        }
                        Picker {
                            objectName: "tunerTuningPicker"
                            Layout.fillWidth: true
                            model: tuner.tuningLabels
                            currentIndex: tuner.tuning
                            onActivated: index => tuner.tuning = index
                            Accessible.name: qsTr("Instrument and tuning")
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Reference A4")
                            font.pixelSize: Theme.fontSmall
                            color: Theme.inkSoft
                            elide: Text.ElideRight
                        }

                        Stepper {
                            objectName: "tunerA4Stepper"
                            Layout.preferredWidth: Math.min(140, Math.round(root.controlsWidthAvail * 0.56))
                            Accessible.name: qsTr("Reference A4")
                            from: 400
                            to: 480
                            value: tuner.a4
                            textFromValue: (value, locale) => qsTr("%1 Hz").arg(value)
                            valueFromText: (text, locale) => parseInt(text.replace(/[^0-9]/g, ""))
                            onValueModified: tuner.a4 = value
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tipDelay
                            ToolTip.text: qsTr("Reference pitch of A4")
                        }
                    }

                    // The device it listens to, on one line; the pointer reads
                    // the whole of it.
                    PlainLabel {
                        objectName: "tunerDevice"
                        Layout.fillWidth: true
                        Layout.topMargin: 2
                        visible: text.length > 0
                        text: tuner.deviceDescription
                        color: Theme.inkSoft
                        font.pixelSize: Theme.fontCaption
                        elide: Text.ElideRight

                        HoverHandler {
                            id: deviceHover
                        }

                        ToolTip.visible: deviceHover.hovered && truncated
                        ToolTip.delay: Theme.tipDelay
                        ToolTip.text: text
                    }
                }
            }
        }
    }
}
