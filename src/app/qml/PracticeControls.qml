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
    component TrainerLabel: Label {
        Layout.fillWidth: true
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        elide: Text.ElideRight
    }
    component TrainerStepper: Stepper {
        implicitWidth: 120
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
        Accessible.name: useSelection ? qsTr("Loop selection") : root.playback.looping ? qsTr("End the A-B loop")
                                            : root.playback.loopMarked ? qsTr("Mark B of the loop")
                                                                    : qsTr("Mark A of the loop")
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: useSelection ? qsTr("Loop selection") : KeyMap.tip(qsTr("Loop: mark A, then B, at the playback position; again to end it"),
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
        objectName: "countInButton"
        visible: !root.compact
        implicitWidth: 30
        implicitHeight: Theme.toolSmall
        padding: 4
        nightBar: true
        iconPath: Icons.countIn
        keys: KeyMap.labels["sound.countIn"] ?? ""
        tip: qsTr("Count-in: a measure of clicks before playing")
        checked: root.playback.countIn
        onClicked: root.playback.countIn = !root.playback.countIn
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
                chosen: root.document.metronome
                onTriggered: root.document.metronome = !root.document.metronome
            }
            AppMenuItem {
                objectName: "practiceMenuCountIn"
                command: "sound.countIn"
                text: qsTr("Count-in")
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
        ToolTip.visible: hovered && !speedPopup.visible
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: trainerOn ? qsTr("Playback speed (Speed trainer active)") : qsTr("Playback speed")
        onClicked: speedPopup.opened ? speedPopup.close() : speedPopup.open()

        // As wide as the widest speed, so that a change moves nothing.
        TextMetrics {
            id: speedMetrics

            font: speedLabel.font
            text: qsTr("%1 %").arg(200)
        }

        contentItem: Row {
            anchors.centerIn: parent
            spacing: 4

            Rectangle {
                visible: speedButton.trainerOn
                anchors.verticalCenter: parent.verticalCenter
                width: 5
                height: 5
                radius: 2.5
                color: Theme.lilac
            }
            Label {
                id: speedLabel

                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("%1 %").arg(root.document.speed)
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontBody
                font.features: {
                    "tnum": 1
                }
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
            // Under the command bar, its right edge on the button's.
            x: speedButton.width - width
            y: speedButton.height + 12
            width: 280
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
                    duration: 80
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
                    Layout.fillWidth: true
                    spacing: 2

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Speed")
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                    IconButton {
                        objectName: "slowerButton"
                        iconPath: Icons.minus
                        tip: qsTr("Slower by 1 %")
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
                        tip: qsTr("Faster by 1 %")
                        keys: KeyMap.labels["sound.faster"] ?? ""
                        enabled: root.document.speed < speedSlider.to
                        onClicked: root.document.speed = root.document.speed + 1
                    }
                }

                Slider {
                    id: speedSlider

                    objectName: "speedSlider"
                    Layout.fillWidth: true
                    from: 25
                    to: 200
                    stepSize: 1
                    snapMode: Slider.SnapAlways
                    // The song is sequenced again once the slider is let go,
                    // not at every step of a drag.
                    onPressedChanged: {
                        if (!pressed) {
                            root.document.speed = Math.round(value);
                        }
                    }
                    onMoved: {
                        if (!pressed) {
                            root.document.speed = Math.round(value);
                        }
                    }

                    Binding {
                        target: speedSlider
                        property: "value"
                        value: root.document.speed
                        when: !speedSlider.pressed
                        restoreMode: Binding.RestoreNone
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6

                    Repeater {
                        model: [50, 75, 100]

                        delegate: AbstractButton {
                            id: preset

                            required property int modelData
                            readonly property bool on: root.document.speed === modelData

                            Layout.fillWidth: true
                            implicitHeight: Theme.control - 2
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
                        tip: qsTr("While the A-B loop plays, play each pass at the next speed")
                        onClicked: root.playback.trainer = !root.playback.trainer
                    }
                }

                GridLayout {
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
                    Layout.fillWidth: true
                    visible: !root.playback.trainer
                    wrapMode: Text.WordWrap
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                    text: qsTr("%1 % → %2 %, +%3 % every %n pass(es)", "", root.playback.trainerEvery)
                              .arg(root.playback.trainerFrom)
                              .arg(root.playback.trainerTo)
                              .arg(root.playback.trainerStep)
                }
                Label {
                    objectName: "trainerStatus"
                    Layout.fillWidth: true
                    visible: root.playback.trainer
                    wrapMode: Text.WordWrap
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                    text: root.playback.trainerPass === 0
                          ? KeyMap.tip(qsTr("Mark an A-B loop to start"),
                                       KeyMap.labels["sound.loop"] ?? "")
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
