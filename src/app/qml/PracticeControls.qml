// SPDX-License-Identifier: AGPL-3.0-or-later
// Practice controls of the transport, on the command bar: the A-B loop, the
// metronome, a measure of clicks before playing, and the playback speed as a
// button that opens a slider in steps of 1 %, with buttons for a step either
// way and the usual practice speeds (ADR-0024), and the speed trainer, which
// plays each pass of the loop at the speed it gives (ADR-0195).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

RowLayout {
    id: root

    required property ScoreDocument document
    required property AudioController playback
    /// Fold the metronome and count-in into the practice menu.
    property bool compact: false
    /// Drawn inside a CommandBar capsule; trims inner margins and resting border.
    property bool insideCapsule: false
    /// The width the two optional toggles take, and the width of the core rest.
    readonly property real toggles: 2 * (30 + spacing)
    readonly property real coreWidth: loopButton.implicitWidth + spacing + speedButton.Layout.leftMargin
                                      + speedButton.implicitWidth

    spacing: 2

    // A setting of the speed trainer: its name, and a number to step or type.
    component TrainerLabel: PlainLabel {
        Layout.fillWidth: true
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        elide: Text.ElideRight
    }
    component TrainerStepper: Stepper {
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
    }

    AbstractButton {
        id: loopButton

        objectName: "loopButton"
        readonly property bool on: root.playback.looping || root.playback.loopMarked
        readonly property bool useSelection: !on && root.document.hasSelection

        implicitHeight: Theme.toolSmall
        implicitWidth: on ? loopRow.implicitWidth + 14 : 30
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        text: useSelection ? qsTr("Loop selection") : ActionLabels.loop(root.playback.loopMarked, root.playback.looping)
        Accessible.name: text
        Accessible.description: useSelection ? "" : ActionLabels.loopHelp(root.playback.loopMarked, root.playback.looping)
        ToolTip.visible: hovered || visualFocus
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: useSelection ? text : KeyMap.tip(text + "\n" + Accessible.description,
                                                       KeyMap.labels["sound.loop"] ?? "")
        onClicked: {
            if (!useSelection) {
                root.playback.markLoop();
                return;
            }
            const span = root.document.loopSpan(root.document.selectionFirst, root.document.selectionLast);
            if (span.length === 2)
                root.playback.setLoop(span[0], span[1]);
        }

        Behavior on implicitWidth {
            NumberAnimation {
                duration: Theme.quick
                easing.type: Easing.OutCubic
            }
        }

        contentItem: Item {
            implicitWidth: loopRow.implicitWidth
            implicitHeight: loopRow.implicitHeight

            Row {
                id: loopRow

                anchors.centerIn: parent
                spacing: 4

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    path: Icons.loop
                    color: loopButton.on || loopButton.useSelection ? Theme.lilac : Theme.pearl
                }
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: loopButton.on
                    text: root.playback.looping ? qsTr("A–B") : qsTr("A")
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.lilac
                }
            }
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: loopButton.down ? Theme.nightPressed
                                   : loopButton.on ? Qt.alpha(Theme.lilac, 0.22)
                                                   : loopButton.hovered ? Theme.nightHover : "transparent"
            border.width: loopButton.visualFocus ? 2 : loopButton.on ? 1 : 0
            border.color: loopButton.visualFocus ? Theme.lilac : Qt.alpha(Theme.lilac, 0.45)
        }
    }

    IconButton {
        objectName: "metronomeButton"
        visible: !root.compact
        implicitWidth: 30
        implicitHeight: Theme.toolSmall
        padding: 4
        nightBar: true
        iconPath: Icons.metronome
        keys: KeyMap.labels["sound.metronome"] ?? ""
        tip: qsTr("Metronome")
        checked: root.document.metronome
        onClicked: root.document.metronome = !root.document.metronome
    }

    IconButton {
        id: countInButton

        // The beats of the measure playback starts in: a click for each.
        readonly property int clicks: sequenceRevision >= 0 ? root.playback.countInClicksAt(root.playback.position) : 0
        property int sequenceRevision: 0

        objectName: "countInButton"
        visible: !root.compact
        implicitWidth: 30
        implicitHeight: Theme.toolSmall
        padding: 4
        nightBar: true
        iconPath: Icons.countInRing
        keys: KeyMap.labels["sound.countIn"] ?? ""
        tip: qsTr("Count-in: a measure of clicks before playing")
        checked: root.playback.countIn
        Accessible.description: clicks > 0 ? qsTr("Clicks: %1").arg(clicks) : ""
        onClicked: root.playback.countIn = !root.playback.countIn

        Connections {
            target: root.document
            function onSequenceChanged() { ++countInButton.sequenceRevision; }
        }
        // Once it has the song shown now, whose sequence was made before.
        Connections {
            target: root.playback
            function onDocumentChanged() { ++countInButton.sequenceRevision; }
        }
        Label {
            objectName: "countInClicks"
            anchors.centerIn: parent
            Accessible.ignored: true
            visible: countInButton.clicks > 0
            text: countInButton.clicks
            font.pixelSize: Theme.scaled(countInButton.clicks > 9 ? 9 : 11)
            font.weight: Font.Bold
            font.letterSpacing: countInButton.clicks > 9 ? -0.5 : 0
            color: countInButton.checked ? Theme.lilac : Theme.pearl
        }
    }

    IconButton {
        id: moreButton

        objectName: "practiceMore"
        visible: root.compact
        implicitWidth: 30
        implicitHeight: Theme.toolSmall
        padding: 4
        nightBar: true
        iconPath: Icons.more
        tip: qsTr("More practice controls")
        checked: practiceMenu.visible || root.document.metronome || root.playback.countIn
        onClicked: practiceMenu.visible ? practiceMenu.close() : practiceMenu.open()
        onVisibleChanged: {
            if (!visible)
                practiceMenu.close();
        }

        AppMenu {
            id: practiceMenu

            objectName: "practiceMenu"
            x: moreButton.width - width
            y: moreButton.height + 8
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

            AppMenuItem {
                objectName: "practiceMenuMetronome"
                command: "sound.metronome"
                text: qsTr("Metronome")
                previewTitle: root.document.metronome ? qsTr("Mute clicks") : qsTr("Play a click on each beat")
                previewIcon: Icons.metronome
                chosen: root.document.metronome
                onTriggered: root.document.metronome = !root.document.metronome
            }
            AppMenuItem {
                objectName: "practiceMenuCountIn"
                command: "sound.countIn"
                text: qsTr("Count-in")
                previewTitle: root.playback.countIn ? qsTr("Start immediately") : qsTr("Clicks before playback")
                previewIcon: Icons.countIn
                chosen: root.playback.countIn
                onTriggered: root.playback.countIn = !root.playback.countIn
            }
        }
    }

    AbstractButton {
        id: speedButton

        objectName: "speedButton"
        readonly property bool changed: root.document.speed !== 100
        readonly property bool trainerOn: root.playback.trainer

        Layout.leftMargin: root.insideCapsule ? 2 : 4
        implicitHeight: Theme.toolSmall
        implicitWidth: speedMetrics.advanceWidth + (trainerOn ? 22 : 14)
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.name: qsTr("Playback speed: %1 %").arg(root.document.speed)
        Accessible.description: ActionLabels.speedHelp
        ToolTip.visible: (hovered || visualFocus) && !speedPopup.visible
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: trainerOn ? qsTr("Playback speed (Speed trainer active)") : ActionLabels.speedHelp
        onClicked: speedPopup.opened ? speedPopup.close() : speedPopup.open()

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        // As wide as the widest speed, so that a change moves nothing.
        TextMetrics {
            id: speedMetrics

            font: speedLabel.font
            text: qsTr("%1 %").arg(200)
        }

        padding: 0
        contentItem: Item {
            Rectangle {
                visible: speedButton.trainerOn
                anchors.right: speedLabel.left
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                width: 5
                height: 5
                radius: 2.5
                color: Theme.lilac
            }
            Label {
                id: speedLabel

                objectName: "practiceSpeedLabel"
                anchors.centerIn: parent
                anchors.horizontalCenterOffset: speedButton.trainerOn ? 4.5 : 0
                text: qsTr("%1 %").arg(root.document.speed)
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontBody
                font.features: ({ "tnum": 1 })
                color: speedButton.changed || speedButton.trainerOn ? Theme.lilac : Theme.pearl
            }
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: speedButton.down ? Theme.nightPressed
                                    : speedButton.changed ? Qt.alpha(Theme.lilac, 0.22)
                                                          : speedButton.hovered ? Theme.nightHover
                                                                                : "transparent"
            border.width: speedButton.visualFocus ? 2
                                                  : speedButton.changed ? 1
                                                  : root.insideCapsule ? 0 : 1
            border.color: speedButton.visualFocus ? Theme.lilac
                                                  : speedButton.changed ? Qt.alpha(Theme.lilac, 0.45)
                                                                        : Theme.nightLine
        }

        Popup {
            id: speedPopup

            objectName: "speedPopup"
            property int hoveredSpeed: 0
            onClosed: hoveredSpeed = 0

            TempoClock { id: clock }
            // Under the command bar, its right edge on the button's.
            x: speedButton.width - width
            y: speedButton.height + 12
            // Wider where a language needs it: its title and labels are never cut.
            width: Math.max(Theme.scaled(312),
                            Math.ceil(Math.max(titleRow.implicitWidth, trainerGrid.implicitWidth))
                            + leftPadding + rightPadding)
            padding: 14
            topPadding: 12
            focus: true
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

            enter: Transition {
                NumberAnimation {
                    property: "opacity"
                    from: 0
                    to: 1
                    duration: Theme.quick
                }
            }
            exit: Transition {
                NumberAnimation {
                    property: "opacity"
                    to: 0
                    duration: Theme.motion(80)
                }
            }

            background: Rectangle {
                radius: Theme.radiusSheet
                color: Theme.surface
                border.color: Theme.line

                Elevation {
                    radius: parent.radius
                }
            }

            contentItem: ColumnLayout {
                spacing: 8

                RowLayout {
                    id: titleRow

                    Layout.fillWidth: true
                    spacing: 2

                    PlainLabel {
                        Layout.fillWidth: true
                        text: ActionLabels.playbackSpeed
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                    IconButton {
                        objectName: "slowerButton"
                        iconPath: Icons.minus
                        tip: ActionLabels.slower
                        keys: KeyMap.labels["sound.slower"] ?? ""
                        enabled: root.document.speed > speedSlider.from
                        onClicked: root.document.speed = root.document.speed - 1
                    }
                    Label {
                        // Follows the slider while it is dragged; as wide as
                        // the widest speed, so that the buttons stay put.
                        Layout.minimumWidth: speedMetrics.advanceWidth
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("%1 %").arg(Math.round(speedSlider.value))
                        font.pixelSize: Theme.fontBody
                        font.features: {
                            "tnum": 1
                        }
                        color: Theme.inkSoft
                    }
                    IconButton {
                        objectName: "fasterButton"
                        iconPath: Icons.plus
                        tip: ActionLabels.faster
                        keys: KeyMap.labels["sound.faster"] ?? ""
                        enabled: root.document.speed < speedSlider.to
                        onClicked: root.document.speed = root.document.speed + 1
                    }
                }

                Rectangle {
                    id: speedPreview

                    objectName: "speedPreview"
                    Layout.fillWidth: true
                    implicitHeight: Theme.scaled(68)
                    radius: Theme.radiusCard
                    color: Theme.accentWash
                    readonly property bool training: root.playback.trainer
                    readonly property int proposed: speedPopup.hoveredSpeed || Math.round(speedSlider.value)
                    readonly property real written: {
                        if (!speedPopup.visible || root.document.duration <= 0)
                            return 0;
                        return clock.writtenBpm(root.document, root.playback.position);
                    }
                    readonly property int tempo: Math.round(written * proposed / 100)
                    readonly property int seconds: speedPopup.visible
                        ? Math.round(root.document.duration * root.playback.positionSpeed * 100 / Math.max(1, proposed)) : 0
                    readonly property string title: training
                        ? qsTr("%1 % → %2 %").arg(root.playback.trainerFrom).arg(root.playback.trainerTo)
                        : tempo > 0 ? qsTr("%1 BPM").arg(tempo) : qsTr("%1 %").arg(proposed)
                    readonly property int passes: Math.max(1, root.playback.trainerPasses)
                    readonly property int meter: speedPopup.visible ? Math.max(1, root.document.caretTimeNumerator) : 1
                    readonly property int count: training ? Math.min(24, passes)
                                                          : Math.min(48, Math.max(1, Math.ceil(tempo / 10)))

                    RowLayout {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: Theme.scaled(10)
                        PlainLabel {
                            Layout.fillWidth: true
                            text: speedPreview.title
                            font.pixelSize: Theme.fontTitle
                            font.weight: Font.DemiBold
                            color: Theme.accentInk
                            elide: Text.ElideRight
                        }
                        Label {
                            text: speedPreview.training
                                ? qsTr("Goal on pass %1").arg(speedPreview.passes)
                                : speedPreview.seconds > 0 ? Math.floor(speedPreview.seconds / 60) + ":"
                                    + String(speedPreview.seconds % 60).padStart(2, "0") : ""
                            font: Theme.figuresSmall
                            color: Theme.inkSoft
                        }
                    }

                    // Six seconds of beats, or a sampled staircase of trainer passes.
                    Item {
                        id: beats

                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.margins: Theme.scaled(10)
                        height: Theme.scaled(21)
                        readonly property real pitch: width / (speedPreview.training ? speedPreview.count
                            : Math.max(1, Math.min(48, speedPreview.tempo / 10)))
                        Repeater {
                            model: speedPopup.visible && (speedPreview.training || speedPreview.tempo > 0)
                                ? speedPreview.count : 0
                            delegate: Rectangle {
                                required property int index
                                readonly property int pass: Math.round(index * (speedPreview.passes - 1)
                                    / Math.max(1, speedPreview.count - 1))
                                readonly property real level: {
                                    const first = root.playback.trainerFrom, last = root.playback.trainerTo;
                                    const gain = Math.floor(pass / Math.max(1, root.playback.trainerEvery))
                                        * root.playback.trainerStep;
                                    return (Math.min(first, last) === first ? Math.min(last, first + gain)
                                        : Math.max(last, first - gain)) / Math.max(first, last, 1);
                                }
                                x: Math.min(beats.width - width, beats.pitch * index)
                                anchors.bottom: parent.bottom
                                width: speedPreview.training ? Math.max(1, beats.pitch - 3) : 3
                                height: beats.height * (speedPreview.training ? level : index % speedPreview.meter ? 0.52 : 1)
                                radius: 1.5
                                color: Theme.accent
                                opacity: speedPreview.training || index % speedPreview.meter === 0 ? 1 : 0.55
                            }
                        }
                    }
                }

                Fader {
                    id: speedSlider

                    objectName: "speedSlider"
                    tip: ActionLabels.playbackSpeed
                    Accessible.description: ActionLabels.speedHelp
                    Layout.fillWidth: true
                    from: 25
                    to: 200
                    stepSize: 1
                    snapMode: Slider.SnapAlways
                    // Rebuild the sequence on release or after a keyboard step.
                    onReleased: root.document.speed = Math.round(value)

                    Binding {
                        target: speedSlider
                        property: "value"
                        value: root.document.speed
                        when: !speedSlider.pressed
                        restoreMode: Binding.RestoreNone
                    }
                }

                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 6

                    Repeater {
                        model: [50, 75, 100, 125]

                        delegate: AbstractButton {
                            id: preset

                            required property int modelData
                            readonly property bool on: root.document.speed === modelData

                            implicitWidth: Theme.scaled(58)
                            implicitHeight: Theme.control
                            onHoveredChanged: {
                                if (hovered)
                                    speedPopup.hoveredSpeed = modelData;
                                else if (speedPopup.hoveredSpeed === modelData)
                                    speedPopup.hoveredSpeed = 0;
                            }
                            focusPolicy: Qt.TabFocus
                            hoverEnabled: true
                            text: qsTr("%1 %").arg(modelData)
                            onClicked: root.document.speed = modelData

                            contentItem: Label {
                                text: preset.text
                                font.pixelSize: Theme.fontBody
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                color: preset.on ? Theme.accentInk : Theme.ink
                            }
                            background: Rectangle {
                                radius: Theme.radiusSmall
                                color: preset.down ? Theme.pressed
                                                   : preset.on ? Theme.accentWash
                                                               : preset.hovered ? Theme.hover : "transparent"
                                border.width: preset.visualFocus ? 2 : 1
                                border.color: preset.visualFocus || preset.on
                                              ? Qt.alpha(Theme.accentInk, preset.visualFocus ? 1.0 : 0.5)
                                              : Theme.line
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    implicitHeight: 1
                    color: Theme.line
                }

                RowLayout {
                    Layout.fillWidth: true

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Speed trainer")
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                    Chip {
                        objectName: "trainerChip"
                        text: root.playback.trainer ? qsTr("On") : qsTr("Off")
                        on: root.playback.trainer
                        tip: qsTr("Change playback speed after the selected number of loop passes.")
                        onClicked: root.playback.trainer = !root.playback.trainer
                    }
                }

                GridLayout {
                    id: trainerGrid

                    Layout.fillWidth: true
                    visible: root.playback.trainer
                    columns: 2
                    columnSpacing: 8
                    rowSpacing: 6

                    TrainerLabel {
                        text: qsTr("First pass (%)")
                    }
                    TrainerStepper {
                        objectName: "trainerFrom"
                        from: 25
                        to: 200
                        value: root.playback.trainerFrom
                        onValueModified: root.playback.trainerFrom = value
                        Accessible.name: qsTr("Speed of the first pass")
                        ToolTip.text: qsTr("The speed the trainer starts at")
                    }
                    TrainerLabel {
                        text: qsTr("Up to (%)")
                    }
                    TrainerStepper {
                        objectName: "trainerTo"
                        from: 25
                        to: 200
                        value: root.playback.trainerTo
                        onValueModified: root.playback.trainerTo = value
                        Accessible.name: qsTr("Speed the trainer steps towards")
                        ToolTip.text: qsTr("The speed it steps towards and stays at; below the first, it slows down")
                    }
                    TrainerLabel {
                        text: qsTr("Step (%)")
                    }
                    TrainerStepper {
                        objectName: "trainerStep"
                        from: 1
                        to: 50
                        value: root.playback.trainerStep
                        onValueModified: root.playback.trainerStep = value
                        Accessible.name: qsTr("Speed step")
                        ToolTip.text: qsTr("How far each change goes")
                    }
                    TrainerLabel {
                        text: qsTr("Passes at each speed")
                    }
                    TrainerStepper {
                        objectName: "trainerEvery"
                        from: 1
                        to: 20
                        value: root.playback.trainerEvery
                        onValueModified: root.playback.trainerEvery = value
                        Accessible.name: qsTr("Passes at each speed")
                        ToolTip.text: qsTr("How many times the loop plays at a speed before the next")
                    }
                }

                Label {
                    objectName: "trainerStatus"
                    Layout.fillWidth: true
                    visible: root.playback.trainer
                    wrapMode: Text.WordWrap
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                    // A label draws no keycap: the key goes in the sentence.
                    readonly property string loopKeys: KeyMap.labels["sound.loop"] ?? ""
                    text: root.playback.trainerPass === 0
                          ? qsTr("Mark an A–B loop to start") + (loopKeys ? " (" + loopKeys + ")" : "")
                          : root.playback.trainerPass <= root.playback.trainerPasses
                            ? qsTr("Pass %1 of %2 at %3 %").arg(root.playback.trainerPass)
                                                        .arg(root.playback.trainerPasses)
                                                        .arg(root.document.speed)
                            : qsTr("Pass %1 at %2 %").arg(root.playback.trainerPass).arg(root.document.speed)
                }
            }
        }
    }
}
