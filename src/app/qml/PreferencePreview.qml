// SPDX-License-Identifier: AGPL-3.0-or-later
// What an option of Settings does, drawn with a value (ADR-0490): the one it
// has or the one pointed at, in the colours the window would have. Scores are
// laid out by the program's own engraving, the mixer's controls are the
// mixer's; the rest are sketches. Only the one on show exists.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Ghostnote.App

Loader {
    id: root

    /// The option and the value drawn: show() changes them together.
    property var entry: null
    property var value: undefined
    required property PreferenceValues values
    /// Which of the mouse's gestures is told, for "mouseGestures".
    property int gesture: 0

    readonly property string prefId: entry?.prefId ?? ""
    readonly property real em: Theme.fontBody
    readonly property bool moving: !Theme.reduceMotion || prefId === "reduceMotion"
    readonly property var c: look.colours
    readonly property PreviewLook look: PreviewLook {
        values: root.values
        prefId: root.prefId
        value: root.value
    }

    readonly property var drawings: ({
            language: language,
            startWith: startWith,
            checkUpdatesAtStart: updates,
            panelLayout: panelLayout,
            appearance: appearance,
            lightTheme: wholeWindow,
            darkTheme: wholeWindow,
            themePalette: wholeWindow,
            lightThemePage: nearWindow,
            darkThemePage: nearWindow,
            interfaceScale: interfaceScale,
            reduceMotion: reduceMotion,
            rowDensity: rowDensity,
            secondDigit: secondDigit,
            insertMode: insertMode,
            hearOnEntry: hearOnEntry,
            mouseWriting: writing,
            writingHelp: writing,
            writingPreview: writing,
            writingKeys: writing,
            writingNotices: writing,
            noteDrag: writing,
            stringProposal: writing,
            takenString: writing,
            overChord: writing,
            staffDigits: writing,
            writingAdvance: writing,
            extendOnWriteAdvance: extendSong,
            fillOnWriteAdvance: gaps,
            showVoiceGaps: gaps,
            keyPreset: keyPreset,
            keyboardShortcuts: shortcuts,
            mouseGestures: gestures,
            scoreStyle: engraving,
            staffStroke: engraving,
            symbols: symbols,
            measureWidth: measures,
            continuous: pages,
            horizontalReading: pages,
            scoreView: scoreView,
            dimInactiveVoices: voices,
            voiceColours: voices,
            caretVoiceName: writing,
            caretLook: marks,
            markMeasure: marks,
            markCaret: marks,
            markSelection: marks,
            markPlayback: marks,
            marksReset: marks,
            zoomFit: zoom,
            scoreZoom: zoom,
            noteTechniques: techniques,
            playedStrokes: playedStrokes,
            layoutMarks: layoutMarks,
            lowerTabStyle: lowerTabs,
            lowerFoldButton: lowerFold,
            lowerPanelFullWidth: lowerPanel,
            masterPosition: master,
            leftHanded: neck,
            mixerMeter: mixer,
            mixerStereo: mixer,
            mixerHandle: mixer,
            mixerFilled: mixer,
            mixerStrength: mixer,
            mixerDial: mixer,
            panSensitivity: mixer,
            panSnap: mixer,
            panValue: mixer,
            panTicks: mixer,
            timelineMode: timeline,
            timelineLabels: timeline,
            timelineCompact: timeline,
            timelinePlayed: timeline,
            a4: tuning,
            metronome: metronome,
            metronomeVolume: clickVolume,
            countIn: countIn,
            playbackSpeed: speed,
            playbackLoop: loop,
            followPlayback: follow,
            midiPedal: pedal,
            outputDevice: output,
            bufferSize: buffer,
            soundFont: route,
            guitarSfz: route,
            bassSfz: route,
            drumSfz: route,
            autoGp: route,
            soundLibraries: libraries,
            audioFormat: formats,
            crashRecovery: recovery,
            atomicSaving: saving,
            layoutCache: cache,
            audioEngine: engine,
            graphicsBackend: graphics,
            buildUpdates: version,
            diagnosticPaths: details,
            resetAll: changes
        })
    /// Every option has its drawing: what a test asks.
    function draws(entry: var): bool {
        return entry.symbol !== undefined || drawings[entry.prefId] !== undefined;
    }

    /// Draws `next` with `worth`. The drawing of another option goes first: it
    /// would read a value that is not its own.
    function show(next: var, worth: var) {
        if (next?.prefId !== entry?.prefId) {
            active = false;
            value = undefined;
        }
        entry = next;
        value = worth;
        active = true;
    }

    sourceComponent: !entry ? null : entry.symbol ? symbol : drawings[prefId] ?? null

    // ------------------------------------------------------------- pieces
    component Words: PlainLabel {
        tells: false
        font.pixelSize: root.em
        color: root.c.ink
        elide: Text.ElideRight
    }

    component Caption: Label {
        width: parent?.width ?? 0
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontSmall
        color: root.c.inkSoft
    }

    component Card: Rectangle {
        default property alias lines: list.data
        property alias lineGap: list.spacing

        width: parent?.width ?? 0
        implicitHeight: list.height + 1.8 * root.em
        radius: 9
        color: root.c.surface
        border.color: root.c.line

        Column {
            id: list

            x: 1.1 * root.em
            y: 0.9 * root.em
            width: parent.width - 2 * x
        }
    }

    // A drawing over a caption, or only the drawing.
    component Drawing: Column {
        width: root.width
        spacing: 0.9 * root.em
    }

    // The keys of a command as the platform writes them.
    component Cap: Rectangle {
        property alias text: capText.text

        visible: text.length > 0
        implicitWidth: capText.implicitWidth + 0.9 * root.em
        implicitHeight: 1.5 * root.em
        radius: 4
        color: root.c.surface
        border.color: root.c.line

        Words {
            id: capText

            anchors.centerIn: parent
            font.pixelSize: Theme.fontCaption
        }
    }

    // Steps joined by arrows; "x" where the program stops.
    component Chain: Row {
        id: chain

        required property var steps
        readonly property int boxes: steps.filter(step => typeof step !== "string").length

        width: root.width
        spacing: 0.5 * root.em

        Repeater {
            model: chain.steps

            Item {
                id: step

                required property var modelData
                readonly property bool box: typeof modelData !== "string"

                width: box ? (chain.width - (chain.steps.length - chain.boxes) * 1.6 * root.em
                              - (chain.steps.length - 1) * chain.spacing) / chain.boxes : 1.6 * root.em
                height: 7.4 * root.em

                Rectangle {
                    visible: step.box
                    anchors.fill: parent
                    radius: 9
                    color: root.c.surface
                    border.color: step.box && step.modelData[2] ? root.c.accentInk : root.c.line

                    Column {
                        anchors.centerIn: parent
                        width: parent.width - 1.2 * root.em
                        spacing: 0.6 * root.em

                        Icon {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 2 * root.em
                            height: width
                            path: step.box ? step.modelData[0] : ""
                            color: step.box && step.modelData[2] ? root.c.accentInk : root.c.inkSoft
                        }
                        Words {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            text: step.box ? step.modelData[1] : ""
                        }
                    }
                }
                Icon {
                    visible: step.modelData === ">"
                    anchors.centerIn: parent
                    width: 1.4 * root.em
                    height: width
                    path: Icons.chevronRight
                    color: root.c.faint
                }
                Rectangle {
                    visible: step.modelData === "x"
                    anchors.centerIn: parent
                    width: 2
                    height: 4.4 * root.em
                    color: root.c.danger
                }
            }
        }
    }

    // A desk with pages of a song on it.
    component Desk: Rectangle {
        width: root.width
        implicitHeight: 18 * root.em
        radius: 6
        clip: true
        color: Qt.tint(root.c.desk, Qt.alpha(root.c.ink, 0.1))
        border.color: root.c.line
    }

    component Page: Rectangle {
        id: page

        property alias score: pageScore
        default property alias over: pageLayer.data

        height: pageScore.height
        radius: 2
        color: root.look.page.paper

        ScoreSample {
            id: pageScore

            width: Math.floor(page.width)
            height: Math.ceil(width * ratio)
            sample: "page"
            engraving: root.look.now("scoreStyle")
            stroke: root.look.now("staffStroke")
            drawings: root.values.windowSettings.symbolDrawings
            measureWidth: root.values.windowSettings.measureWidth
            colours: root.values.windowSettings.symbolColours
            paper: root.look.page.paper
            ink: root.look.page.ink
            staff: root.look.page.staff
        }
        Item {
            id: pageLayer

            readonly property real space: pageScore.width / Math.max(1, pageScore.area.width)
        }
        Rectangle {
            anchors.fill: parent
            color: root.look.veil
        }
    }

    component Beats: Row {
        property int count: 4
        property bool lit: true
        property int beat: -1

        spacing: 0.6 * root.em

        Repeater {
            model: parent.count

            Rectangle {
                required property int index

                anchors.verticalCenter: parent.verticalCenter
                width: (index % 4 === 0 ? 1.5 : 1.1) * root.em
                height: width
                radius: width / 2
                color: parent.beat < 0 ? (parent.lit ? root.c.accentInk : root.c.faint)
                                       : parent.beat === index ? root.c.accentInk : root.c.faint
            }
        }
    }

    // ------------------------------------------------------------ general
    Component {
        id: language

        Drawing {
            id: spoken

            readonly property bool spanish: root.value === "es" || (root.value === "system" && Qt.locale().name.startsWith("es"))
            // As each language writes it, whichever the window is in.
            readonly property var titles: spanish
                ? ["Archivo", "Edición", "Ver", "Nota", "Compás", "Pista", "Formato", "Sonido", "Ayuda"]
                : ["File", "Edit", "View", "Note", "Measure", "Track", "Layout", "Sound", "Help"]
            readonly property var words: spanish
                ? ["¿Guardar los cambios de «Marea baja»?", "No guardar", "Guardar"]
                : ["Save the changes to “Marea baja”?", "Don't save", "Save"]

            Caption {
                visible: root.value === "system"
                text: spoken.spanish ? qsTr("Your computer is in Spanish, so Ghostnote is too.")
                                     : qsTr("Your computer is not in Spanish, so Ghostnote is in English.")
            }
            Rectangle {
                width: parent.width
                height: menus.height + question.height + 4.4 * root.em
                radius: 8
                color: root.c.bar
                border.color: root.c.line

                Flow {
                    id: menus

                    x: 0.8 * root.em
                    y: 0.5 * root.em
                    width: parent.width - 2 * x
                    spacing: 1.2 * root.em
                    Repeater {
                        model: spoken.titles
                        Words {
                            required property string modelData
                            text: modelData
                        }
                    }
                }
                Rectangle {
                    y: menus.y + menus.height + 0.4 * root.em
                    width: parent.width
                    height: 1
                    color: root.c.line
                }
                Rectangle {
                    id: question

                    x: 1.8 * root.em
                    y: menus.y + menus.height + 2.1 * root.em
                    width: parent.width - 2 * x
                    height: ask.height + 2.2 * root.em
                    radius: 9
                    color: root.c.surface
                    border.color: root.c.line

                    Column {
                        id: ask

                        x: 1.1 * root.em
                        y: 1.1 * root.em
                        width: parent.width - 2 * x
                        spacing: root.em
                        Words {
                            width: parent.width
                            text: spoken.words[0]
                            wrapMode: Text.Wrap
                            font.weight: Font.DemiBold
                        }
                        Row {
                            anchors.right: parent.right
                            spacing: 0.5 * root.em
                            Repeater {
                                model: spoken.words.slice(1)
                                Rectangle {
                                    required property int index
                                    required property string modelData
                                    width: said.implicitWidth + 1.8 * root.em
                                    height: 1.9 * root.em
                                    radius: 7
                                    color: index ? root.c.accent : "transparent"
                                    border.color: index ? root.c.accent : root.c.line
                                    Words {
                                        id: said
                                        anchors.centerIn: parent
                                        text: parent.modelData
                                        color: parent.index ? root.c.accentText : root.c.ink
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: startWith

        PreviewWindow {
            look: root.look
            leftPanel: root.value !== "welcome"
            rightPanel: root.value !== "welcome"
            caret: root.value === "last"
            main: root.value === "welcome" ? welcome : root.value === "new" ? empty : null
        }
    }
    Component {
        id: welcome

        Item {
            Rectangle {
                anchors.centerIn: parent
                width: Math.max(0.44 * parent.width, starts.width + 1.6 * root.em)
                height: inside.height + 1.6 * root.em
                radius: 7
                color: root.c.surface
                border.color: root.c.line

                Column {
                    id: inside

                    x: 0.8 * root.em
                    y: 0.8 * root.em
                    width: parent.width - 2 * x
                    spacing: 0.5 * root.em
                    Words {
                        text: "Ghostnote"
                        font.weight: Font.DemiBold
                    }
                    Row {
                        id: starts

                        spacing: 0.5 * root.em
                        Repeater {
                            model: [qsTr("New song"), qsTr("Open…")]
                            Rectangle {
                                required property int index
                                required property string modelData
                                width: does.implicitWidth + 1.2 * root.em
                                height: 1.6 * root.em
                                radius: 5
                                color: index ? "transparent" : root.c.accent
                                border.color: index ? root.c.line : root.c.accent
                                Words {
                                    id: does
                                    anchors.centerIn: parent
                                    font.pixelSize: Theme.fontCaption
                                    text: parent.modelData
                                    color: parent.index ? root.c.ink : root.c.accentText
                                }
                            }
                        }
                    }
                    Repeater {
                        model: ["Marea baja", qsTr("Tuesday's rehearsal"), qsTr("Blues in A")]
                        Column {
                            required property string modelData
                            width: inside.width
                            spacing: 0.35 * root.em
                            Rectangle {
                                width: parent.width
                                height: 1
                                color: root.c.line
                            }
                            Words {
                                text: parent.modelData
                                font.pixelSize: Theme.fontCaption
                            }
                        }
                    }
                }
            }
        }
    }
    Component {
        id: empty

        Item {
            Rectangle {
                x: 0.12 * parent.width
                y: 0.7 * root.em
                width: parent.width - 2 * x
                height: parent.height
                color: root.look.page.paper

                Column {
                    x: 0.08 * parent.width
                    y: 0.12 * parent.width
                    width: parent.width - 2 * x
                    spacing: 1.3 * root.em
                    Repeater {
                        model: 3
                        Column {
                            spacing: 0.24 * root.em
                            Repeater {
                                model: 5
                                Rectangle {
                                    width: 0.84 * parent.parent.parent.width
                                    height: 1
                                    color: root.look.page.staff
                                }
                            }
                        }
                    }
                }
                Rectangle {
                    anchors.fill: parent
                    color: root.look.veil
                }
            }
        }
    }

    Component {
        id: updates

        PreviewWindow {
            id: updated

            look: root.look
            leftPanel: false
            rightPanel: false

            Rectangle {
                visible: root.value === true
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 0.7 * root.em
                width: news.width + 1.6 * root.em
                height: news.height + root.em
                radius: 7
                color: root.c.night

                Column {
                    id: news

                    anchors.centerIn: parent
                    Words {
                        text: qsTr("There is a newer version")
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        color: root.c.pearl
                    }
                    Words {
                        text: qsTr("See what it brings")
                        font.pixelSize: Theme.fontSmall
                        color: root.c.lilac
                    }
                }
            }
        }
    }
    Component {
        id: panelLayout

        PreviewWindow {
            look: root.look
            lowerPanel: true
            drifting: true
        }
    }

    // --------------------------------------------------------- appearance
    Component {
        id: appearance

        Item {
            implicitHeight: root.value === "system" ? both.height : one.height

            PreviewWindow {
                id: one

                visible: root.value !== "system"
                look: root.look
            }
            Row {
                id: both

                visible: root.value === "system"
                width: parent.width
                spacing: 0.6 * root.em
                Repeater {
                    model: [false, true]
                    Column {
                        id: half

                        required property bool modelData

                        width: (both.width - both.spacing) / 2
                        spacing: 0.6 * root.em
                        PreviewWindow {
                            height: width / 1.1
                            rightPanel: false
                            look: PreviewLook {
                                values: root.values
                                dark: half.modelData
                            }
                        }
                        Caption { text: half.modelData ? qsTr("By night") : qsTr("By day") }
                    }
                }
            }
        }
    }
    Component {
        id: wholeWindow

        PreviewWindow {
            look: root.look
            lowerPanel: true
        }
    }
    Component {
        id: nearWindow

        PreviewWindow {
            look: root.look
            near: true
        }
    }
    Component {
        id: interfaceScale

        Drawing {
            Repeater {
                model: 2
                Rectangle {
                    id: bar

                    required property int index
                    readonly property int scaled: index ? 100 : root.value ?? 100
                    readonly property real em: 13 * scaled / 100

                    width: parent.width
                    height: 3.1 * em
                    radius: 8
                    opacity: index ? 0.55 : 1
                    color: root.c.bar
                    border.color: root.c.line

                    Row {
                        x: 0.8 * bar.em
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 0.6 * bar.em
                        Repeater {
                            model: [Icons.open, Icons.save, Icons.undo]
                            Icon {
                                required property string modelData
                                anchors.verticalCenter: parent?.verticalCenter
                                width: 1.35 * bar.em
                                height: width
                                path: modelData
                                color: root.c.inkSoft
                            }
                        }
                        Rectangle {
                            width: save.implicitWidth + 1.6 * bar.em
                            height: 2 * bar.em
                            radius: 6
                            color: root.c.surface
                            border.color: root.c.line
                            Words {
                                id: save
                                anchors.centerIn: parent
                                text: qsTr("Save as…")
                                font.pixelSize: bar.em
                            }
                        }
                    }
                    Words {
                        anchors.right: parent.right
                        anchors.rightMargin: 0.8 * bar.em
                        anchors.verticalCenter: parent.verticalCenter
                        text: bar.index ? qsTr("At 100 %") : qsTr("At %1 %").arg(bar.scaled)
                        font.pixelSize: bar.em
                        color: root.c.inkSoft
                    }
                }
            }
            PreviewSheet {
                look: root.look
                most: 6 * root.em
                score.sample: "style"
                score.view: "standard"
            }
        }
    }
    Component {
        id: reduceMotion

        Rectangle {
            id: stage

            width: root.width
            implicitHeight: 12 * root.em
            radius: 8
            clip: true
            color: root.c.surface
            border.color: root.c.line

            Words {
                x: root.em
                y: root.em
                text: qsTr("Score")
                color: root.c.inkSoft
            }
            Rectangle {
                id: slidden

                property real out

                x: parent.width - width * (1 - out)
                width: 0.42 * parent.width
                height: parent.height
                topRightRadius: stage.radius
                bottomRightRadius: stage.radius
                color: Qt.tint(root.c.surface, root.look.wash)

                Words {
                    x: root.em
                    y: root.em
                    text: qsTr("Panel")
                    color: root.c.accentInk
                }
                SequentialAnimation on out {
                    loops: Animation.Infinite
                    PauseAnimation { duration: 1400 }
                    NumberAnimation { to: 1; duration: root.value ? 0 : 450; easing.type: Easing.InCubic }
                    PauseAnimation { duration: 600 }
                    NumberAnimation { to: 0; duration: root.value ? 0 : 450; easing.type: Easing.OutCubic }
                }
            }
        }
    }
    Component {
        id: rowDensity

        // As high for either: how many rows fit in it is what changes.
        Card {
            implicitHeight: 15 * root.em
            clip: true

            Repeater {
                model: [qsTr("Interface language"), qsTr("Light theme"), qsTr("Metronome"), qsTr("Count-in"),
                        qsTr("Speed"), qsTr("MIDI pedal")]
                Item {
                    required property int index
                    required property string modelData

                    width: parent.width
                    height: (root.value ? 2.1 : 3.1) * root.em
                    Behavior on height { NumberAnimation { duration: Theme.calm } }
                    Words {
                        anchors.verticalCenter: parent.verticalCenter
                        text: parent.modelData
                    }
                    Rectangle {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: 2.2 * root.em
                        height: 1.2 * root.em
                        radius: height / 2
                        color: parent.index % 2 ? root.c.faint : root.c.accent
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------- editor
    Component {
        id: secondDigit

        Drawing {
            id: typing

            // The second digit is typed a second after the first.
            readonly property real wait: root.value > 0 ? root.value / 1000 : 2.25
            readonly property bool inTime: wait >= 1
            readonly property real unit: width / 100

            Item {
                width: parent.width
                height: 28 * typing.unit

                Words {
                    x: 8 * typing.unit
                    width: typing.wait * 38 * typing.unit
                    horizontalAlignment: Text.AlignHCenter
                    text: root.value > 0 ? qsTr("waits %1 s").arg((root.value / 1000).toLocaleString(Qt.locale(), "f", 1))
                                         : qsTr("waits for another key")
                    font.pixelSize: Theme.fontSmall
                }
                Rectangle {
                    x: 8 * typing.unit
                    y: 6.5 * typing.unit
                    width: typing.wait * 38 * typing.unit
                    height: 8 * typing.unit
                    radius: 1.5 * typing.unit
                    color: root.look.wash
                    border.color: root.c.accentInk
                    Behavior on width { NumberAnimation { duration: Theme.calm } }
                }
                Rectangle {
                    x: 8 * typing.unit
                    y: 14.5 * typing.unit
                    width: 88 * typing.unit
                    height: 1
                    color: root.c.faint
                }
                Repeater {
                    model: 2
                    Rectangle {
                        required property int index
                        x: (4 + index * 38) * typing.unit
                        y: 18 * typing.unit
                        width: 8 * typing.unit
                        height: width
                        radius: 1.6 * typing.unit
                        color: root.c.surface
                        border.color: root.c.faint
                        Words {
                            anchors.centerIn: parent
                            text: parent.index + 1
                        }
                    }
                }
                Words {
                    x: 54 * typing.unit
                    y: 22 * typing.unit - height / 2
                    text: qsTr("1 s later")
                    font.pixelSize: Theme.fontSmall
                    color: root.c.inkSoft
                }
                Rectangle {
                    id: head
                    y: 4.5 * typing.unit
                    x: 8 * typing.unit
                    width: 2
                    height: 12 * typing.unit
                    color: root.c.accentInk
                    NumberAnimation on x {
                        running: root.moving
                        loops: Animation.Infinite
                        from: 8 * typing.unit
                        to: 94 * typing.unit
                        duration: 2300
                    }
                }
            }
            PreviewTab {
                look: root.look
                most: 5.4 * root.em
                length: 12
                notes: [[6, 2, typing.inTime ? "12" : "2"]]
                caret: [6, 2]
            }
            Caption {
                text: typing.inTime ? qsTr("Fret 12 is written.") : qsTr("The 1 was finished already: the 2 replaces it.")
            }
        }
    }
    Component {
        id: insertMode

        Drawing {
            spacing: 0.5 * root.em

            Caption { text: qsTr("Before"); horizontalAlignment: Text.AlignLeft }
            PreviewTab {
                look: root.look
                most: 6.6 * root.em
                notes: [[5, 3, "5"], [12, 3, "7"], [19, 3, "8"]]
                caret: [12, 3]
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 0.5 * root.em
                Words {
                    text: qsTr("You type")
                    color: root.c.inkSoft
                }
                Cap { text: "3" }
            }
            Caption { text: qsTr("After"); horizontalAlignment: Text.AlignLeft }
            PreviewTab {
                look: root.look
                most: 6.6 * root.em
                notes: root.value ? [[5, 3, "5"], [11, 3, "3", true], [17, 3, "7"], [23, 3, "8"]]
                                  : [[5, 3, "5"], [12, 3, "3", true], [19, 3, "8"]]
                caret: [root.value ? 11 : 12, 3]
            }
        }
    }
    Component {
        id: hearOnEntry

        Row {
            width: root.width
            spacing: root.em

            Cap {
                id: pressed
                anchors.verticalCenter: parent.verticalCenter
                text: "7"
            }
            PreviewTab {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - pressed.width - struck.width - 2 * parent.spacing
                look: root.look
                length: 18
                ended: false
                notes: [[5, 3, "5"], [12, 3, "7", true]]
                caret: [12, 3]
            }
            Row {
                id: struck

                anchors.verticalCenter: parent.verticalCenter
                width: 5 * root.em
                spacing: 0.35 * root.em
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 2 * root.em
                    height: width
                    path: Icons.sound
                    color: root.value ? root.c.accentInk : root.c.faint
                }
                Repeater {
                    model: root.value ? 3 : 0
                    Rectangle {
                        id: wave
                        required property int index
                        anchors.verticalCenter: parent.verticalCenter
                        width: 0.27 * root.em
                        height: 1.2 * root.em
                        radius: width / 2
                        color: root.c.accentInk
                        SequentialAnimation on height {
                            running: root.moving
                            loops: Animation.Infinite
                            PauseAnimation { duration: wave.index * 90 }
                            NumberAnimation { to: 0.4 * root.em; duration: 350 }
                            NumberAnimation { to: 1.2 * root.em; duration: 350 }
                        }
                    }
                }
            }
        }
    }
    // A tablature with a note marked on the staff over it: the number it would
    // have, what is said beside it and the keys told (ADR-0503).
    readonly property var writingSketch: {
        const line = [[4, 3, "5"], [9, 2, "5"]];
        const chord = [[14, 3, "5"], [14, 4, "7"]];
        const enter = [qsTr("Enter"), "Ctrl + ↓", "1–6"];
        switch (prefId) {
        case "mouseWriting":
            return { notes: value ? [...line, [14, 1, "3"]] : line, keys: [value ? qsTr("Click") : qsTr("Enter")] };
        case "caretVoiceName":
            return { notes: [...line, [14, 1, "3"]], keys: value ? ["V2"] : [] };
        case "writingHelp":
            return { notes: value === "free" ? line : [...line, [14, 1, "3", true]], keys: value === "guided" ? enter : [],
                     tag: value === "guided" ? qsTr("The other voice is on this string") : "" };
        case "writingPreview":
            return { notes: value ? [...line, [14, 1, "3", true]] : line };
        case "writingKeys":
            return { notes: [...line, [14, 1, "3", true]], keys: value ? enter : [] };
        case "writingNotices":
            return { notes: [...line, [14, 1, "3", true]],
                     tag: value === "all" ? qsTr("A stretch of %1 frets").arg(7)
                        : value === "important" ? qsTr("Too low for string %1").arg(1) : "",
                     refused: value === "important" };
        case "noteDrag":
            return { notes: value === "never" ? [...line, [14, 1, "3"]] : [...line, [14, 1, "3"], [19, 1, "5", true]],
                     keys: value === "chosen" ? [qsTr("Click"), qsTr("Drag")] : [qsTr("Drag")] };
        case "stringProposal":
            return { notes: [...line, value === "hand" ? [14, 2, "8", true] : [14, 1, "3", true]] };
        case "takenString":
            return { notes: value === "avoid" ? [...line, ...chord, [14, 2, "3", true]]
                          : value === "regroup" ? [...line, [14, 4, "10", true], [14, 5, "12", true], [14, 3, "8", true]]
                          : [...line, [14, 4, "7"], [14, 3, "8", true]] };
        case "overChord":
            return { notes: value === "replace" ? [...line, [14, 2, "6", true]] : [...line, ...chord, [14, 2, "6", true]],
                     keys: value === "point" ? [qsTr("Enter")] : [] };
        case "staffDigits":
            return { notes: [...line, value === "string" ? [14, 2, "8", true] : [14, 1, "2", true]], keys: ["2"] };
        }
        return { notes: [...line, [14, 1, "3"]], at: value ? 19 : 14 };
    }
    Component {
        id: writing

        Drawing {
            PreviewTab {
                look: root.look
                notes: root.writingSketch.notes
                caret: [root.writingSketch.at ?? 14, 1]
            }
            Words {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: text.length > 0
                text: root.writingSketch.tag ?? ""
                font.weight: Font.DemiBold
                color: root.writingSketch.refused ? root.c.dangerInk : root.c.warning
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 0.5 * root.em
                Repeater {
                    model: root.writingSketch.keys ?? []
                    Cap {
                        required property string modelData
                        text: modelData
                    }
                }
            }
        }
    }
    Component {
        id: extendSong

        Drawing {
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 0.5 * root.em
                Words {
                    text: qsTr("On the last beat you press")
                    color: root.c.inkSoft
                }
                Cap { text: "→" }
            }
            PreviewTab {
                id: grown

                look: root.look
                length: root.value ? 34 : 18
                bars: root.value ? [18] : []
                notes: [[4, 3, "5"], [8, 3, "7"], [12, 2, "5"], [16, 2, "8", !root.value]]
                caret: [root.value ? 22 : 16, 2]

                Rectangle {
                    visible: root.value === true
                    x: 18 * grown.space
                    width: 16 * grown.space
                    height: 7.5 * grown.space
                    color: Qt.alpha(root.look.page.accent, 0.13)
                }
            }
            Caption { text: root.value ? qsTr("A new measure appears and you go on.") : qsTr("The cursor stays where it is.") }
        }
    }
    Component {
        id: gaps

        PreviewSheet {
            id: short

            readonly property bool filled: root.look.now("fillOnWriteAdvance") === true && root.prefId === "fillOnWriteAdvance"
            readonly property rect gap: score.gap

            look: root.look
            score.sample: "gaps"

            Rectangle {
                visible: !short.filled && root.look.now("showVoiceGaps") === true
                x: short.gap.x
                y: short.gap.y
                width: short.gap.width
                height: short.gap.height
                color: Qt.alpha(root.look.page.warning, 0.24)
                border.width: 0.12
                border.color: root.look.page.warning
            }
            // The rest that fills it, on the staff.
            MusicSymbol {
                visible: short.filled
                x: short.gap.x + short.gap.width / 2 - width / 2
                y: 2 - height / 2
                size: 4
                symbol: "\ue4e5"
                color: root.look.page.accentInk
            }
        }
    }
    Component {
        id: keyPreset

        Card {
            readonly property bool own: root.value === KeyMap.presets()[0]

            Repeater {
                model: KeyMap.presetKeys(root.value ?? "")
                Item {
                    id: change

                    required property var modelData

                    width: parent.width
                    height: 2.1 * root.em
                    Words {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - change.children[1].width - root.em
                        text: root.commandName(change.modelData.command)
                    }
                    Row {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 0.8 * root.em
                        Cap {
                            visible: change.modelData.own !== change.modelData.keys
                            opacity: 0.45
                            text: change.modelData.own
                            Rectangle {
                                anchors.centerIn: parent
                                width: parent.width
                                height: 1
                                color: root.c.ink
                            }
                        }
                        Cap { text: change.modelData.keys }
                    }
                }
            }
        }
    }

    function commandName(command: string): string {
        return values.commandItem(command)?.text ?? command;
    }

    Component {
        id: shortcuts

        Card {
            Repeater {
                model: ["sound.metronome", "sound.loop", "edit.insertMode", "view.tuner", "help.findCommand"]
                Rectangle {
                    id: listed

                    required property int index
                    required property string modelData
                    readonly property string keys: KeyMap.labels[modelData] ?? ""

                    x: -0.5 * root.em
                    width: parent.width + root.em
                    height: 2.3 * root.em
                    radius: 6
                    color: index === 1 ? root.look.wash : "transparent"
                    Words {
                        x: 0.5 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 12 * root.em
                        text: root.commandName(listed.modelData)
                    }
                    Words {
                        anchors.right: parent.right
                        anchors.rightMargin: 0.5 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        visible: listed.index === 1 || listed.keys.length === 0
                        text: listed.index === 1 ? qsTr("Press the keys…") : qsTr("No key")
                        color: listed.index === 1 ? root.c.accentInk : root.c.inkSoft
                    }
                    Cap {
                        anchors.right: parent.right
                        anchors.rightMargin: 0.5 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        visible: listed.index !== 1 && listed.keys.length > 0
                        text: listed.keys
                    }
                }
            }
        }
    }

    /// Where, with what, and what it does; and what of the mouse lights up:
    /// the left or the right button, the wheel, or the left one as it moves.
    readonly property bool mouseWrites: values.windowSettings.mouseWriting
    readonly property var mouseGestures: [
        [qsTr("Score"), qsTr("Click"), qsTr("Takes the cursor to that beat and that string. On a symbol, it edits it."), "left"],
        mouseWrites ? [qsTr("Staff"), qsTr("Click, and click again"), qsTr("Marks the note there, and then writes it, as Enter or its letter does. A letter with Shift joins the chord."), "left"]
                    : [qsTr("Staff"), qsTr("Click"), qsTr("Marks the note there, for Enter or its letter to write it. A letter with Shift joins the chord."), "left"],
        [qsTr("Score"), qsTr("Drag"), qsTr("From a staff or its tablature, selects the beats it goes over, and Play loops them. From outside, or with Shift, it draws a box round the notes."), "drag"],
        [qsTr("Score"), qsTr("Right click"), qsTr("Selects the beat and opens the menu of the measure."), "right"],
        [qsTr("Score"), qsTr("Ctrl + wheel"), qsTr("Brings it nearer or takes it further. The wheel alone moves the pages."), "wheel"],
        [qsTr("Score, with “Layout adjustments”"), qsTr("Drag a handle"), qsTr("Moves the barline or the gap. With a double click you type the exact value."), "drag"],
        [qsTr("Neck of the Instrument panel"), qsTr("Click on a fret"), qsTr("Puts the note at the cursor or takes it away, and you hear it."), "left"],
        [qsTr("Piano roll"), qsTr("Drag a note"), mouseWrites ? qsTr("Moves it. By its right edge it gets longer; a click on a gap makes one.")
                                                              : qsTr("Moves it. By its right edge it gets longer."), "drag"],
        [qsTr("Dynamics and mix"), qsTr("Shift + drag"), qsTr("Draws a ramp in Dynamics or adjusts finely in Mix."), "drag"],
        [qsTr("Tracks"), qsTr("Shift + wheel"), qsTr("Goes along the time. With Ctrl it brings it nearer, and the wheel alone changes track."), "wheel"],
        [qsTr("Timeline"), qsTr("Click or drag"), qsTr("Jumps to that moment of the song."), "left"]
    ]
    Component {
        id: gestures

        Row {
            id: told

            readonly property var gesture: root.mouseGestures[root.gesture % root.mouseGestures.length]
            readonly property string lit: gesture[3]

            width: root.width
            spacing: 1.6 * root.em

            Shape {
                id: mouse

                width: 6.5 * root.em
                height: width * 84 / 60
                preferredRendererType: Shape.CurveRenderer
                readonly property real unit: width / 60

                component Part: ShapePath {
                    id: part

                    property string drawn
                    property bool on: false

                    strokeColor: root.c.inkSoft
                    strokeWidth: 1.4
                    fillColor: on ? root.c.accent : root.c.surface
                    scale: Qt.size(mouse.unit, mouse.unit)
                    PathSvg { path: part.drawn }
                }
                Part { drawn: "M6 28A24 24 0 0 1 54 28V56A24 24 0 0 1 6 56Z" }
                Part { drawn: "M30 4A24 24 0 0 0 6 28V36H30Z"; on: told.lit === "left" || told.lit === "drag" }
                Part { drawn: "M30 4A24 24 0 0 1 54 28V36H30Z"; on: told.lit === "right" }
                Part { drawn: "M26 18a4 4 0 0 1 8 0v7a4 4 0 0 1 -8 0z"; on: told.lit === "wheel" }

                transform: Translate { id: dragged }
                SequentialAnimation {
                    running: root.moving && told.lit === "drag"
                    loops: Animation.Infinite
                    onStopped: dragged.x = 0
                    NumberAnimation { target: dragged; property: "x"; from: -0.4 * root.em; to: 0.6 * root.em; duration: 1800; easing.type: Easing.InOutSine }
                    NumberAnimation { target: dragged; property: "x"; from: 0.6 * root.em; to: -0.4 * root.em; duration: 1800; easing.type: Easing.InOutSine }
                }
            }
            Column {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - mouse.width - parent.spacing
                spacing: 0.6 * root.em
                Caption {
                    text: told.gesture[0]
                    horizontalAlignment: Text.AlignLeft
                }
                Cap {
                    implicitHeight: 1.8 * root.em
                    text: told.gesture[1]
                }
                Words {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: told.gesture[2]
                }
                Caption {
                    text: qsTr("%1 of %2").arg(root.gesture % root.mouseGestures.length + 1).arg(root.mouseGestures.length)
                    horizontalAlignment: Text.AlignLeft
                }
            }
        }
    }

    // -------------------------------------------------------------- score
    Component {
        id: engraving

        PreviewSheet {
            look: root.look
            most: 18 * root.em
            // The lines of both staves, close.
            shown: root.prefId === "staffStroke" ? Math.min(1, (width - 2 * margin) * score.ratio / most) : 1
            score.sample: "style"
            score.view: root.prefId === "staffStroke" ? "both" : "standard"
        }
    }
    Component {
        id: symbols

        PreviewSheet {
            look: root.look
            score.sample: "symbols"
            score.view: "tab"
            score.colours: root.values.symbols.colouring(root.value ?? "") || root.values.windowSettings.symbolColours
        }
    }
    Component {
        id: symbol

        PreviewSheet {
            look: root.look
            score.sample: root.entry.symbol
            score.view: "tab"
            score.drawing: root.value ?? ""
        }
    }
    Component {
        id: scoreView

        PreviewSheet {
            look: root.look
            score.sample: "style"
            score.view: root.value || "both"
        }
    }
    Component {
        id: marks

        PreviewTab {
            readonly property string mark: root.entry?.mark ?? ""

            look: root.look
            length: 30
            bars: [15]
            notes: [[3.5, 3, "5"], [7.5, 2, "3"], [11.5, 3, "7"], [18.5, 4, "7"], [22.5, 3, "5"], [26.5, 2, "8"]]
            caret: [7.5, 2]
            measure: [0, 15]
            marked: root.prefId === "caretLook" ? null : [16.5, 24.5]
            sounding: root.prefId === "caretLook" ? -1 : 2
            chosen: mark.length > 0 && root.value !== undefined
                    ? root.values.marksWith(mark, root.value, look.look.pageDark)
                    : root.values.windowSettings.scoreMarks
        }
    }
    Component {
        id: voices

        PreviewSheet {
            look: root.look
            score.sample: "voices"
            score.view: "standard"
            score.activeVoice: root.prefId === "dimInactiveVoices" && root.value ? 1 : 0
            score.voiceInks: root.prefId === "voiceColours" && !root.value
                             ? [] : [2, 3, 4].map(voice => Theme.voiceHue(voice, true))
        }
    }
    Component {
        id: pages

        Desk {
            id: read

            readonly property bool joined: root.prefId === "continuous" && root.value === true
            readonly property bool sideways: root.prefId === "horizontalReading" && root.value === true
            readonly property real pageWidth: (joined ? 0.66 : 0.46) * width
            property real gone: 0

            Grid {
                id: run

                x: read.sideways ? 0.8 * root.em - read.gone * Math.max(0, width - read.width + 1.6 * root.em)
                                 : (read.width - width) / 2
                y: read.sideways ? 0.8 * root.em : 0.8 * root.em - read.gone * 9 * root.em
                columns: read.sideways ? 3 : 1
                spacing: read.joined ? 0 : 0.9 * root.em
                Repeater {
                    model: 3
                    Item {
                        id: slot

                        required property int index
                        // A page that goes on in the next has no margins there.
                        readonly property real cut: read.joined && index > 0 ? 0.13 * leaf.height : 0

                        width: read.pageWidth
                        height: leaf.height - cut - (read.joined && index < 2 ? 0.06 * leaf.height : 0)
                        clip: read.joined
                        Page {
                            id: leaf
                            y: -slot.cut
                            width: parent.width
                        }
                    }
                }
            }
            SequentialAnimation on gone {
                running: root.moving
                loops: Animation.Infinite
                PauseAnimation { duration: 700 }
                NumberAnimation { to: 1; duration: 3600; easing.type: Easing.InOutSine }
                PauseAnimation { duration: 900 }
                NumberAnimation { to: 0; duration: 3600; easing.type: Easing.InOutSine }
            }
        }
    }
    Component {
        id: measures

        Desk {
            Rectangle {
                anchors.fill: parent
                anchors.margins: 0.8 * root.em
                radius: 2
                clip: true
                color: root.look.page.paper

                // A line without its end: on a page every width fills it.
                ScoreSample {
                    x: 0.6 * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.ceil(0.42 * root.em * area.width)
                    height: Math.ceil(width * ratio)
                    sample: "width"
                    engraving: root.look.now("scoreStyle")
                    stroke: root.look.now("staffStroke")
                    measureWidth: root.values.windowSettings.measureWidth
                    paper: root.look.page.paper
                    ink: root.look.page.ink
                    staff: root.look.page.staff
                }
                Rectangle {
                    anchors.fill: parent
                    color: root.look.veil
                }
            }
        }
    }
    Component {
        id: zoom

        Desk {
            Page {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 0.8 * root.em
                width: root.prefId === "scoreZoom" ? 0.008 * (root.value ?? 100) * parent.width
                     : root.value === "width" ? parent.width - 1.6 * root.em
                     : (parent.height - 1.6 * root.em) / Math.max(0.1, score.ratio)
                Behavior on width { NumberAnimation { duration: Theme.calm } }
            }
        }
    }
    Component {
        id: techniques

        Item {
            implicitHeight: touched.height + 2.4 * root.em

            PreviewTab {
                id: touched

                y: 2.4 * root.em
                look: root.look
                length: 23
                notes: [[4, 3, "5"], [11, 2, "8", true], [19, 3, "7"]]
                caret: [11, 2]

                Rectangle {
                    visible: root.value === true
                    x: 13.8 * touched.space
                    y: -1.2 * touched.space
                    width: 1.1 * touched.space
                    height: width
                    radius: width / 2
                    color: root.look.page.paper
                    border.width: Math.max(1, 0.24 * touched.space)
                    border.color: root.look.page.accent
                }
                Shape {
                    visible: root.value === true
                    preferredRendererType: Shape.CurveRenderer
                    ShapePath {
                        strokeColor: root.look.page.accent
                        strokeWidth: Math.max(1, 0.2 * touched.space)
                        fillColor: "transparent"
                        startX: 12.2 * touched.space
                        startY: 1.4 * touched.space
                        PathQuad {
                            x: 14.35 * touched.space
                            y: -0.1 * touched.space
                            controlX: 14.3 * touched.space
                            controlY: 1.3 * touched.space
                        }
                    }
                }
            }
            Rectangle {
                visible: root.value === true
                x: 0.32 * parent.width
                width: tools.width + 1.4 * root.em
                height: 2.5 * root.em
                radius: 8
                color: root.c.night
                Elevation { radius: parent.radius }
                Row {
                    id: tools
                    anchors.centerIn: parent
                    spacing: 0.7 * root.em
                    Repeater {
                        model: [Icons.bend, Icons.vibrato, Icons.slide, Icons.harmonic, Icons.letRing, Icons.more]
                        Icon {
                            required property string modelData
                            width: 1.5 * root.em
                            height: width
                            path: modelData
                            color: root.c.pearl
                        }
                    }
                }
            }
        }
    }
    Component {
        id: playedStrokes

        Item {
            implicitHeight: struck.height + 2.4 * root.em

            PreviewTab {
                id: struck

                y: 2.4 * root.em
                look: root.look
                length: 23
                notes: [[3, 4, "5"], [8.5, 4, "7"], [14, 3, "5"], [19.5, 3, "7"]]

                Repeater {
                    model: root.value === true ? struck.notes : []

                    MusicSymbol {
                        required property int index
                        required property var modelData

                        x: modelData[0] * struck.space - width / 2
                        y: -1.4 * struck.space - height
                        size: 5 * struck.space
                        symbol: index % 2 === 0 ? "\ue610" : "\ue612"
                        color: root.look.page.staff
                    }
                }
            }
        }
    }
    Component {
        id: layoutMarks

        PreviewSheet {
            id: laid

            look: root.look
            score.sample: "style"
            score.view: "both"

            Repeater {
                model: root.value ? laid.score.measures : []
                Item {
                    required property rect modelData
                    x: modelData.x + modelData.width
                    y: laid.score.area.y
                    Repeater {
                        model: Math.floor(laid.score.area.height / 0.9)
                        Rectangle {
                            required property int index
                            x: -0.06
                            y: index * 0.9
                            width: 0.12
                            height: 0.5
                            color: root.look.page.accent
                        }
                    }
                    Rectangle {
                        x: -1.5
                        width: 3
                        height: 2
                        radius: 0.5
                        color: root.look.page.accent
                        Repeater {
                            model: 3
                            Rectangle {
                                required property int index
                                x: 0.75 + index * 0.6
                                y: 0.5
                                width: 0.2
                                height: 1
                                color: root.look.page.accentText
                            }
                        }
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------- panels
    readonly property var tracks: [[qsTr("Guitar"), "#e8a04a"], [qsTr("Bass"), "#5cc0de"], [qsTr("Drums"), "#5fcb8d"]]

    Component {
        id: lowerPanel

        PreviewWindow {
            look: root.look
            lowerPanel: true
            lowerFull: root.value === true
        }
    }
    Component {
        id: lowerTabs

        PreviewLowerPanel {
            width: root.width
            height: Theme.scaled(130)
            tabLook: root.value ?? "line"
            kinds: ["tracks", "piano-roll", "fretboard", "rig", "effects"]
        }
    }
    // It folds and unfolds, as the button does it.
    Component {
        id: lowerFold

        PreviewLowerPanel {
            id: folding

            width: root.width
            height: Theme.scaled(130)
            tabLook: "line"
            foldLook: root.value ?? "panel"

            Timer {
                running: root.moving
                repeat: true
                interval: 1600
                onTriggered: folding.folded = !folding.folded
            }
        }
    }
    Component {
        id: master

        Card {
            id: mixed

            component Line: Rectangle {
                id: line

                property bool main: false
                property string name
                property color hue: root.c.accentInk

                x: main ? -0.6 * root.em : 0
                width: parent.width - 2 * x
                height: 2.7 * root.em
                radius: 6
                color: main ? root.look.wash : "transparent"
                Words {
                    x: line.main ? 0.6 * root.em : 0
                    anchors.verticalCenter: parent.verticalCenter
                    width: 6 * root.em
                    text: line.name
                    font.weight: line.main ? Font.DemiBold : Font.Normal
                    color: line.main ? root.c.accentInk : root.c.ink
                }
                Rectangle {
                    x: (line.main ? 8 : 7.4) * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - x - (line.main ? 0.6 * root.em : 0)
                    height: 0.6 * root.em
                    radius: height / 2
                    color: root.c.faint
                    Rectangle {
                        width: 0.68 * parent.width
                        height: parent.height
                        radius: height / 2
                        color: line.hue
                    }
                }
            }
            Item {
                width: parent.width
                height: 2.6 * root.em
                Words {
                    text: qsTr("Tracks")
                    font.weight: Font.DemiBold
                    anchors.verticalCenter: parent.verticalCenter
                }
                Rectangle {
                    visible: root.value === "header" || root.value === "button"
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: root.value === "header" ? 12 * root.em : 2 * root.em
                    height: 2 * root.em
                    radius: 6
                    color: root.look.wash
                    Words {
                        visible: root.value === "header"
                        x: 0.6 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Master")
                        font.weight: Font.DemiBold
                        color: root.c.accentInk
                    }
                    Rectangle {
                        visible: root.value === "header"
                        anchors.right: parent.right
                        anchors.rightMargin: 0.6 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        width: 5.4 * root.em
                        height: 0.5 * root.em
                        radius: height / 2
                        color: root.c.accentInk
                    }
                    Icon {
                        visible: root.value === "button"
                        anchors.centerIn: parent
                        width: 1.4 * root.em
                        height: width
                        path: Icons.effectSliders
                        color: root.c.accentInk
                    }
                }
                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 1
                    color: root.c.line
                }
            }
            Line {
                visible: root.value === "top" || root.value === "corner"
                width: root.value === "corner" ? 0.6 * parent.width : parent.width - 2 * x
                main: true
                name: qsTr("Master")
            }
            Repeater {
                model: root.tracks
                Line {
                    required property var modelData
                    name: modelData[0]
                    hue: modelData[1]
                }
            }
            Line {
                visible: root.value === "bottom"
                main: true
                name: qsTr("Master")
            }
        }
    }
    Component {
        id: neck

        Drawing {
            Item {
                id: board

                readonly property real unit: width / 104
                /// Where a fret is, as they get closer up the neck.
                function fret(i: real): real {
                    return 8 + 88 * (1 - Math.pow(2, -i / 12)) / (1 - Math.pow(2, -7 / 12));
                }
                function between(i: int): real {
                    return (fret(i) + fret(i - 1)) / 2;
                }

                width: parent.width
                height: 44 * unit
                transform: Scale {
                    origin.x: board.width / 2
                    xScale: root.value ? -1 : 1
                    Behavior on xScale { NumberAnimation { duration: Theme.motion(350) } }
                }

                Rectangle {
                    x: 8 * board.unit
                    y: 6 * board.unit
                    width: 96 * board.unit
                    height: 32 * board.unit
                    color: "#5b3f2c"
                }
                Rectangle {
                    x: 5 * board.unit
                    y: 6 * board.unit
                    width: 3 * board.unit
                    height: 32 * board.unit
                    color: "#eee6d2"
                }
                Repeater {
                    model: 7
                    Rectangle {
                        required property int index
                        x: board.fret(index + 1) * board.unit
                        y: 6 * board.unit
                        width: Math.max(1, 0.8 * board.unit)
                        height: 32 * board.unit
                        color: "#c9c4bb"
                    }
                }
                Repeater {
                    model: [3, 5, 7]
                    Rectangle {
                        required property int modelData
                        width: 3.4 * board.unit
                        height: width
                        radius: width / 2
                        x: board.between(modelData) * board.unit - width / 2
                        y: 22 * board.unit - height / 2
                        opacity: 0.55
                        color: "#e9e1cc"
                    }
                }
                Repeater {
                    model: 6
                    Rectangle {
                        required property int index
                        x: 5 * board.unit
                        y: (9 + index * 5.2) * board.unit - height / 2
                        width: 99 * board.unit
                        height: Math.max(1, (0.25 + index * 0.12) * board.unit)
                        color: "#ddd6c6"
                    }
                }
                Repeater {
                    model: [[1, 1], [2, 3], [2, 2]]
                    Rectangle {
                        required property var modelData
                        width: 5.2 * board.unit
                        height: width
                        radius: width / 2
                        x: board.between(modelData[0]) * board.unit - width / 2
                        y: (9 + modelData[1] * 5.2) * board.unit - height / 2
                        color: root.c.accent
                        border.color: "#ffffff"
                    }
                }
            }
            Caption {
                text: root.value ? qsTr("The chord of A minor as a left-handed player sees it.")
                                 : qsTr("The chord of A minor as a right-handed player sees it.")
            }
        }
    }
    Component {
        id: mixer

        Drawing {
            id: strips

            readonly property bool panning: ["mixerDial", "panSensitivity", "panSnap", "panValue", "panTicks"].includes(root.prefId)
            property var pans: [-0.35, 0.5]

            Card {
                lineGap: 0.4 * root.em
                Repeater {
                    model: [[root.tracks[0], 0.74], [root.tracks[1], 0.62]]
                    Item {
                        id: strip

                        required property int index
                        required property var modelData
                        readonly property color hue: modelData[0][1]

                        width: parent.width
                        height: 4.8 * root.em

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 0.6 * root.em
                            height: width
                            radius: width / 2
                            color: strip.hue
                        }
                        Words {
                            x: 1.15 * root.em
                            anchors.verticalCenter: parent.verticalCenter
                            text: strip.modelData[0][0]
                        }
                        Column {
                            x: 5.6 * root.em
                            anchors.verticalCenter: parent.verticalCenter
                            width: 5.2 * root.em
                            opacity: strips.panning ? 1 : 0.55
                            PanDial {
                                id: pan

                                anchors.horizontalCenter: parent.horizontalCenter
                                width: linearDial ? 5 * root.em : height
                                height: 3 * root.em
                                enabled: strips.panning
                                stored: strips.pans[strip.index]
                                example: true
                                design: root.look.now("mixerDial")
                                showTicks: root.look.now("panTicks")
                                snapToCentre: root.look.now("panSnap")
                                dragSensitivity: root.look.now("panSensitivity")
                                tint: strip.hue
                                tip: qsTr("Pan")
                                onCommit: amount => strips.pans = strips.pans.map((pan, i) => i === strip.index ? amount : pan)
                            }
                            Caption {
                                visible: root.look.now("panValue")
                                text: {
                                    const cent = Math.round(Math.abs(pan.value) * 100);
                                    return cent === 0 ? qsTr("C", "centre") : cent + " "
                                        + (pan.value < 0 ? qsTr("L", "left") : qsTr("R", "right"));
                                }
                            }
                        }
                        TrackMeterFader {
                            x: 11.6 * root.em
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - x
                            height: Theme.scaled(36)
                            enabled: false
                            opacity: strips.panning ? 0.55 : 1
                            hub: null
                            point: ""
                            stored: strip.modelData[1]
                            example: true
                            active: false
                            showReset: false
                            tint: strip.hue
                            design: root.look.now("mixerMeter")
                            stereo: root.look.now("mixerStereo")
                            handleStyle: root.look.now("mixerHandle")
                            handleFilled: root.look.now("mixerFilled")
                            handleStrength: root.look.now("mixerStrength")
                        }
                    }
                }
            }
            Caption {
                visible: strips.panning
                text: root.prefId === "panSensitivity"
                      ? qsTr("From end to end: %1 pixels of drag. Try it on “Guitar”.").arg([330, 160, 95][root.value ?? 1])
                      : root.prefId === "panSnap"
                        ? (root.value ? qsTr("Drag “Guitar” through the centre: it stays at C.")
                                      : qsTr("Drag “Guitar” through the centre: it goes past."))
                        : qsTr("Drag the control of “Guitar” to try it.")
            }
        }
    }
    Component {
        id: timeline

        PreviewTimeline {
            width: root.width
            mode: root.look.now("timelineMode")
            labels: root.look.now("timelineLabels")
            compact: root.look.now("timelineCompact")
            played: root.look.now("timelinePlayed")
        }
    }
    Component {
        id: tuning

        Card {
            lineGap: 0.6 * root.em
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 0.4 * root.em
                Words {
                    id: hertz
                    text: root.value ?? ""
                    font: Theme.figures(2.4 * root.em)
                }
                Words {
                    anchors.baseline: hertz.baseline
                    text: "Hz"
                    color: root.c.inkSoft
                }
            }
            Row {
                width: parent.width
                Repeater {
                    model: [[qsTr("E"), -29], [qsTr("A"), -24], [qsTr("D"), -19], [qsTr("G"), -14], [qsTr("B"), -10], [qsTr("E"), -5]]
                    Column {
                        id: tuned

                        required property int index
                        required property var modelData

                        width: parent.width / 6
                        Words {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: tuned.modelData[0]
                            font.weight: Font.DemiBold
                        }
                        Words {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: (root.value * Math.pow(2, tuned.modelData[1] / 12)).toLocaleString(Qt.locale(), "f", 1)
                            font: Theme.figures(Theme.fontSmall)
                        }
                        Words {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: 6 - tuned.index
                            font.pixelSize: Theme.fontCaption
                            color: root.c.inkSoft
                        }
                    }
                }
            }
        }
    }

    // ----------------------------------------------------------- playback
    Component {
        id: metronome

        Row {
            id: ticking

            property int beat: 0

            width: root.width
            spacing: 1.6 * root.em
            opacity: root.value ? 1 : 0.45

            Timer {
                running: root.value === true && root.moving
                repeat: true
                interval: 500
                onTriggered: ticking.beat = (ticking.beat + 1) % 4
            }
            Shape {
                id: box

                readonly property real unit: width / 60

                width: 9 * root.em
                height: width
                preferredRendererType: Shape.CurveRenderer

                component Wood: ShapePath {
                    id: wood
                    property string drawn
                    strokeColor: root.c.inkSoft
                    strokeWidth: 1.4
                    joinStyle: ShapePath.RoundJoin
                    fillColor: root.c.surface
                    scale: Qt.size(box.unit, box.unit)
                    PathSvg { path: wood.drawn }
                }
                Wood { drawn: "M20 8H40L50 54H10Z" }
                Wood { drawn: "M12.6 42H47.4L50 54H10Z"; fillColor: root.c.line }

                Item {
                    x: 30 * box.unit
                    y: 48 * box.unit
                    transformOrigin: Item.TopLeft
                    Rectangle {
                        x: -width / 2
                        y: -36 * box.unit
                        width: 1.6 * box.unit
                        height: 36 * box.unit
                        color: root.c.accentInk
                    }
                    Rectangle {
                        x: -width / 2
                        y: -28 * box.unit
                        width: 7 * box.unit
                        height: 6 * box.unit
                        radius: 1.2 * box.unit
                        color: root.c.accent
                    }
                    SequentialAnimation on rotation {
                        running: root.value === true && root.moving
                        loops: Animation.Infinite
                        NumberAnimation { from: -20; to: 20; duration: 500; easing.type: Easing.InOutSine }
                        NumberAnimation { from: 20; to: -20; duration: 500; easing.type: Easing.InOutSine }
                    }
                }
            }
            Beats {
                anchors.verticalCenter: parent.verticalCenter
                beat: root.value ? ticking.beat : 99
            }
        }
    }
    Component {
        id: clickVolume

        Drawing {
            Repeater {
                model: 2
                Item {
                    id: heard

                    required property int index
                    width: parent.width
                    height: 2 * root.em
                    Words {
                        anchors.verticalCenter: parent.verticalCenter
                        text: heard.index ? qsTr("Click") : qsTr("Music")
                    }
                    Rectangle {
                        x: 5 * root.em
                        width: Math.max(0, (heard.index ? (root.value ?? 0) * 0.009 : 0.62) * (parent.width - x))
                        height: parent.height
                        radius: 5
                        opacity: 0.85
                        color: heard.index ? root.c.accentInk : root.tracks[0][1]
                    }
                }
            }
            Caption {
                text: root.value === 0 ? qsTr("The click cannot be heard.")
                    : root.value < 45 ? qsTr("The click stays under the music.")
                    : root.value > 80 ? qsTr("The click stands over the music.")
                    : qsTr("The click is heard without covering the music.")
            }
        }
    }
    Component {
        id: countIn

        Drawing {
            Rectangle {
                id: before

                readonly property real clicks: 4 * (root.value ?? 0)

                width: parent.width
                height: 4.4 * root.em
                radius: 8
                clip: true
                color: root.c.surface
                border.color: root.c.line
                Beats {
                    x: (music.x - width) / 2
                    anchors.verticalCenter: parent.verticalCenter
                    count: before.clicks
                    scale: Math.min(1, music.x / Math.max(1, width + root.em))
                }
                Rectangle {
                    id: music

                    x: parent.width * before.clicks / (before.clicks + 8)
                    width: parent.width - x
                    height: parent.height
                    color: root.look.wash
                    Behavior on x { NumberAnimation { duration: Theme.calm } }
                    Row {
                        x: root.em
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 0.6 * root.em
                        Icon {
                            width: 1.35 * root.em
                            height: width
                            path: Icons.play
                            color: root.c.accentInk
                        }
                        Words {
                            text: qsTr("Music")
                            font.weight: Font.DemiBold
                            color: root.c.accentInk
                        }
                    }
                }
            }
            Caption {
                text: before.clicks > 0 ? qsTr("%1 clicks and the music comes in.").arg(before.clicks)
                                        : qsTr("The music comes in at once.")
            }
        }
    }
    Component {
        id: speed

        Drawing {
            id: paced

            readonly property real written: 17.14
            readonly property real longest: Math.max(1, 100 / (root.value ?? 100))
            function clock(seconds: real): string {
                const whole = Math.round(seconds);
                return Math.floor(whole / 60) + ":" + String(whole % 60).padStart(2, "0");
            }

            Repeater {
                model: 2
                Column {
                    id: pace

                    required property int index
                    readonly property int speed: index ? root.value ?? 100 : 100

                    width: parent.width
                    spacing: 0.3 * root.em
                    Words {
                        text: qsTr("At %1 %").arg(pace.speed)
                        font.weight: Font.DemiBold
                    }
                    Rectangle {
                        width: 100 / pace.speed / paced.longest * parent.width
                        height: 1.7 * root.em
                        radius: 5
                        color: pace.index ? root.c.accent : root.c.faint
                        Behavior on width { NumberAnimation { duration: Theme.calm } }
                    }
                    Words {
                        text: paced.clock(100 * paced.written / pace.speed) + " · ♩ = " + Math.round(1.12 * pace.speed)
                        font: Theme.figures(root.em)
                        color: root.c.inkSoft
                    }
                }
            }
        }
    }
    Component {
        id: loop

        Drawing {
            Item {
                id: passage

                width: parent.width
                height: 6 * root.em
                Row {
                    y: 2 * root.em
                    spacing: 2
                    Repeater {
                        model: 8
                        Rectangle {
                            width: (passage.width - 14) / 8
                            height: 3 * root.em
                            radius: 4
                            color: root.c.surface
                            border.color: root.c.line
                        }
                    }
                }
                Rectangle {
                    id: repeated

                    x: 0.25 * parent.width
                    y: 2 * root.em
                    width: 0.375 * parent.width
                    height: 3 * root.em
                    radius: 4
                    color: root.look.wash
                    border.width: 2
                    border.color: root.c.accentInk
                    Words {
                        y: -1.6 * root.em
                        text: "A"
                        font.weight: Font.DemiBold
                        color: root.c.accentInk
                    }
                    Words {
                        anchors.right: parent.right
                        y: -1.6 * root.em
                        text: "B"
                        font.weight: Font.DemiBold
                        color: root.c.accentInk
                    }
                    Rectangle {
                        width: 2
                        height: parent.height
                        color: root.c.ink
                        NumberAnimation on x {
                            running: root.moving
                            loops: Animation.Infinite
                            from: 0
                            to: repeated.width - 2
                            duration: 2400
                        }
                    }
                }
            }
            Caption { text: qsTr("As it reaches B it goes back to A.") }
        }
    }
    Component {
        id: follow

        Desk {
            id: followed

            // How far the song has played, in systems.
            property real played: 0
            readonly property int system: Math.min(Math.floor(played), Math.max(0, song.score.systems.length - 1))
            readonly property rect at: song.score.systems[system] ?? Qt.rect(0, 0, 1, 1)
            readonly property real space: song.score.width / Math.max(1, song.score.area.width)

            Page {
                id: song

                readonly property real wanted: (followed.at.y - score.area.y) * followed.space

                anchors.horizontalCenter: parent.horizontalCenter
                width: 0.92 * parent.width
                y: root.value ? Math.max(followed.height - height - root.em, Math.min(0.8 * root.em, 0.3 * followed.height - wanted))
                              : 0.8 * root.em
                Behavior on y { NumberAnimation { duration: 450; easing.type: Easing.InOutCubic } }
                Rectangle {
                    x: (followed.at.x - song.score.area.x + (followed.played % 1) * followed.at.width) * followed.space
                    y: (followed.at.y - song.score.area.y) * followed.space
                    width: 3 * followed.space
                    height: followed.at.height * followed.space
                    radius: followed.space
                    color: Qt.alpha(root.look.page.accent, 0.4)
                }
            }
            NumberAnimation on played {
                running: root.moving
                loops: Animation.Infinite
                from: 0
                to: Math.max(1, song.score.systems.length) - 0.01
                duration: 3000 * Math.max(1, song.score.systems.length)
            }
        }
    }
    Component {
        id: pedal

        Rectangle {
            id: foot

            property int down: 0

            width: root.width
            implicitHeight: 10 * root.em
            radius: 12
            color: "#2b2933"
            Timer {
                running: root.moving
                repeat: true
                interval: 1200
                onTriggered: foot.down = (foot.down + 1) % 3
            }
            Row {
                x: root.em
                y: 1.3 * root.em
                width: parent.width - 2 * x
                Repeater {
                    model: [[Icons.play, qsTr("Play")], [Icons.pageView, qsTr("Turn the page")], [Icons.rig, qsTr("Change the sound")]]
                    Column {
                        id: button

                        required property int index
                        required property var modelData

                        width: parent.width / 3
                        spacing: 0.5 * root.em
                        Icon {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 1.35 * root.em
                            height: width
                            path: button.modelData[0]
                            color: "#e9e6f0"
                        }
                        Words {
                            width: parent.width
                            height: 1.6 * root.em
                            horizontalAlignment: Text.AlignHCenter
                            text: button.modelData[1]
                            color: "#e9e6f0"
                        }
                        Rectangle {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 3.2 * root.em
                            height: width
                            radius: width / 2
                            scale: foot.down === button.index ? 0.88 : 1
                            border.width: 3
                            border.color: foot.down === button.index ? root.c.accent : "#57535f"
                            gradient: Gradient {
                                GradientStop { position: 0; color: "#dcd8e4" }
                                GradientStop { position: 1; color: "#8d8996" }
                            }
                        }
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------- audio
    Component {
        id: output

        Chain {
            steps: [[Icons.notation, "Ghostnote"], ">",
                [Icons.sound, root.values.label(root.entry, root.value), true]]
        }
    }
    Component {
        id: buffer

        Drawing {
            id: late

            readonly property int frames: root.value > 0 ? root.value : 480
            readonly property real wait: frames / 48
            readonly property real risk: Math.min(1, 160 / frames)

            Rectangle {
                width: parent.width
                height: 2.9 * root.em
                radius: 8
                color: root.c.surface
                border.color: root.c.line
                Row {
                    x: 0.8 * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 0.6 * root.em
                    Words { id: played; text: qsTr("You play") }
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(late.width - 13 * root.em, Math.max(6, late.wait * 0.03 * late.width))
                        height: 0.5 * root.em
                        radius: height / 2
                        color: root.c.accent
                        Behavior on width { NumberAnimation { duration: Theme.calm } }
                    }
                    Words {
                        text: qsTr("It sounds")
                        font.weight: Font.DemiBold
                        color: root.c.accentInk
                    }
                }
            }
            Item {
                width: parent.width
                height: 1.4 * root.em
                Words {
                    text: qsTr("Delay for each block")
                    color: root.c.inkSoft
                }
                Words {
                    x: 14 * root.em
                    text: (root.value > 0 ? qsTr("%1 ms") : qsTr("some %1 ms")).arg(late.wait.toLocaleString(Qt.locale(), "f", 1))
                    font.weight: Font.DemiBold
                }
            }
            Item {
                width: parent.width
                height: 1.4 * root.em
                Words {
                    text: qsTr("Risk of crackling")
                    color: root.c.inkSoft
                }
                Rectangle {
                    x: 14 * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - x
                    height: 0.7 * root.em
                    radius: height / 2
                    color: Qt.alpha(root.c.faint, 0.45)
                    Rectangle {
                        width: 0.88 * late.risk * parent.width
                        height: parent.height
                        radius: height / 2
                        color: late.risk > 0.8 ? root.c.danger : late.risk > 0.5 ? root.c.solo : root.c.success
                        Behavior on width { NumberAnimation { duration: Theme.calm } }
                    }
                }
            }
            Caption { text: qsTr("At 48 kHz. The device adds something more.") }
        }
    }
    Component {
        id: route

        Card {
            id: heard

            function nameOf(prefId: string): string {
                const entry = PreferencesCatalog.entryById(prefId);
                const value = root.look.now(prefId);
                return value === "file" && root.values.read(prefId) !== "file"
                    ? qsTr("a file of yours") : root.values.label(entry, value);
            }
            readonly property string general: nameOf("soundFont")
            readonly property string matched: root.look.now("autoGp") ? qsTr("Guitar Pro's sound") : ""
            function ownOf(prefId: string): string {
                return root.look.now(prefId) === "none" ? general : nameOf(prefId);
            }
            function soundOf(prefId: string): string {
                return matched || ownOf(prefId);
            }

            Repeater {
                model: [[root.tracks[0], heard.soundOf("guitarSfz")], [root.tracks[1], heard.soundOf("bassSfz")],
                        [[qsTr("Piano"), "#b58be8"], heard.matched || heard.general], [root.tracks[2], heard.ownOf("drumSfz")]]
                Item {
                    id: heardTrack

                    required property var modelData
                    readonly property bool own: modelData[1] !== heard.general

                    width: parent.width
                    height: 2.6 * root.em
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 0.6 * root.em
                        height: width
                        radius: width / 2
                        color: heardTrack.modelData[0][1]
                    }
                    Words {
                        x: 1.15 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        text: heardTrack.modelData[0][0]
                    }
                    Rectangle {
                        x: 6.2 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        width: 1.6 * root.em
                        height: 2
                        color: root.c.faint
                    }
                    Rectangle {
                        x: 8.4 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - x
                        height: 1.9 * root.em
                        radius: 6
                        color: heardTrack.own ? root.look.wash : "transparent"
                        border.color: heardTrack.own ? root.c.accentInk : root.c.line
                        Words {
                            x: 0.7 * root.em
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - 2 * x
                            text: heardTrack.modelData[1]
                            color: heardTrack.own ? root.c.accentInk : root.c.ink
                        }
                    }
                }
            }
        }
    }

    component Listed: Item {
        id: listedLine

        property string icon
        property string name
        property string detail

        width: parent.width
        height: 2.2 * root.em
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            width: 1.35 * root.em
            height: width
            path: listedLine.icon
            color: root.c.accentInk
        }
        Words {
            x: 2.1 * root.em
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - x - told.width - root.em
            text: listedLine.name
        }
        Words {
            id: told
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, 0.55 * parent.width)
            text: listedLine.detail
            color: root.c.inkSoft
        }
    }

    Component {
        id: libraries

        Card {
            Listed { icon: Icons.check; name: "MuseScore General"; detail: "SoundFont" }
            Listed { icon: Icons.check; name: qsTr("Included guitar"); detail: "SFZ" }
            Listed { icon: Icons.plus; name: qsTr("My sounds"); detail: qsTr("A folder of yours") }
        }
    }

    // -------------------------------------------------------------- files
    Component {
        id: formats

        Drawing {
            id: sizes

            // Of a song of three minutes and a half in stereo, in megabytes:
            // counted for WAV, about right for what is compressed.
            readonly property var megabytes: ({ wav16: 40.3, wav24: 60.5, wav32f: 80.6, flac16: 23, flac24: 40, mp3: 8, ogg: 6 })

            spacing: 0.45 * root.em
            Repeater {
                model: root.values.choices(root.entry)
                Item {
                    id: file

                    required property var modelData
                    readonly property bool on: modelData.value === root.value
                    readonly property real size: sizes.megabytes[modelData.value] ?? 0

                    width: parent.width
                    height: 1.5 * root.em
                    Words {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 8.2 * root.em
                        text: file.modelData.name
                        font.weight: file.on ? Font.DemiBold : Font.Normal
                        color: file.on ? root.c.ink : root.c.inkSoft
                    }
                    Rectangle {
                        id: heft
                        x: 8.4 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        width: file.size / 80.6 * (parent.width - 13.5 * root.em)
                        height: 1.3 * root.em
                        radius: 4
                        color: file.on ? root.c.accent : root.c.faint
                    }
                    Words {
                        x: heft.x + heft.width + 0.6 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        text: (file.modelData.value.startsWith("wav") ? "" : "≈ ") + Math.round(file.size) + " MB"
                        color: file.on ? root.c.ink : root.c.inkSoft
                    }
                }
            }
            Caption { text: qsTr("A song of three minutes and a half.") }
        }
    }
    Component {
        id: recovery

        Chain {
            steps: [[Icons.notesByClick, qsTr("You write")], ">", [Icons.save, qsTr("After 5 s, a copy")], "x",
                [Icons.open, qsTr("As you come back, it is offered"), true]]
        }
    }
    Component {
        id: saving

        Chain {
            steps: [[Icons.newSong, qsTr("Temporary file")], ">", [Icons.check, qsTr("Complete")], ">",
                [Icons.save, qsTr("It takes the place of yours"), true]]
        }
    }

    // ----------------------------------------------------------- advanced
    Component {
        id: cache

        Grid {
            id: kept

            width: root.width
            columns: 3
            spacing: 0.6 * root.em
            Repeater {
                model: [root.tracks[0][0], root.tracks[1][0], root.tracks[2][0], qsTr("All the tracks"), qsTr("Guitar, continuous"), qsTr("Piano")]
                Rectangle {
                    id: view

                    required property int index
                    required property string modelData

                    width: (kept.width - 2 * kept.spacing) / 3
                    height: 5 * root.em
                    radius: 8
                    color: root.c.surface
                    border.color: index ? root.c.line : root.c.accentInk
                    Column {
                        anchors.centerIn: parent
                        width: parent.width - 0.8 * root.em
                        spacing: 0.4 * root.em
                        Icon {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 1.35 * root.em
                            height: width
                            path: Icons.pageView
                            color: view.index ? root.c.inkSoft : root.c.accentInk
                        }
                        Words {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: view.modelData
                            color: view.index ? root.c.inkSoft : root.c.accentInk
                        }
                    }
                }
            }
        }
    }
    Component {
        id: engine

        Drawing {
            Repeater {
                model: [[qsTr("You write"), 5, 1.3, 1.4], [qsTr("It prepares"), 4, 4.4, 1.6], [qsTr("It sounds"), 1, 40, 0]]
                Item {
                    id: thread

                    required property int index
                    required property var modelData

                    width: parent.width
                    height: 1.6 * root.em
                    clip: true
                    Words {
                        anchors.verticalCenter: parent.verticalCenter
                        text: thread.modelData[0]
                    }
                    Row {
                        x: 6.2 * root.em
                        spacing: thread.modelData[3] * root.em
                        Repeater {
                            model: thread.modelData[1]
                            Rectangle {
                                width: thread.modelData[2] * root.em
                                height: 1.6 * root.em
                                radius: 4
                                color: thread.index === 2 ? root.c.accent : root.c.faint
                            }
                        }
                    }
                }
            }
            Caption { text: qsTr("They go apart: writing does not cut the sound.") }
        }
    }
    Component {
        id: graphics

        Chain {
            steps: [[Icons.notation, "Ghostnote"], ">", [Icons.board, root.values.graphicsText, true], ">",
                [Icons.panelBottom, qsTr("Your screen")]]
        }
    }
    Component {
        id: version

        Chain {
            steps: [[Icons.check, root.values.versionText, true], ">", [Icons.zoomIn, qsTr("Asks GitHub")]]
        }
    }
    Component {
        id: details

        Card {
            Label {
                width: parent.width
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
                text: root.values.details()
                lineHeight: 1.3
                font.family: "Consolas, Menlo, DejaVu Sans Mono, monospace".split(", ")[Qt.platform.os === "windows" ? 0 : Qt.platform.os === "osx" ? 1 : 2]
                font.pixelSize: Theme.fontSmall
                color: root.c.ink
            }
        }
    }
    Component {
        id: changes

        Card {
            id: list

            readonly property var changed: root.values.changes

            Repeater {
                model: list.changed.slice(0, 5)
                Listed {
                    required property string modelData
                    readonly property var entry: PreferencesCatalog.entryById(modelData)

                    icon: Icons.undo
                    name: entry.title
                    detail: root.values.label(entry, root.values.read(modelData)) + " → "
                            + root.values.label(entry, root.values.standard(modelData))
                }
            }
            Caption {
                visible: text.length > 0
                text: parent.parent.changed.length === 0 ? qsTr("Everything is at its default.")
                    : parent.parent.changed.length > 5 ? qsTr("and %1 more").arg(parent.parent.changed.length - 5) : ""
            }
        }
    }
}
