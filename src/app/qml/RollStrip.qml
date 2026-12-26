// SPDX-License-Identifier: AGPL-3.0-or-later
// The strip over the piano roll (ADR-0487): the grid and the voice notes are
// written with, and for those selected where else they can be played and their
// technique. What does not fit goes in menus.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: strip

    property ScoreDocument document: null
    property NotesLaneView lane: null
    property CaretEditor editor: null
    property RollState roll: null
    property int gridDen: 0
    property bool folded: false
    property bool playedMode: false

    signal gridChosen(int denominator)
    signal foldToggled

    readonly property bool written: !playedMode
    readonly property var divisions: [0, 4, 8, 12, 16, 24, 32, 64]
    readonly property bool drums: lane?.percussion ?? false
    readonly property bool guitar: (lane?.fretted ?? false) && (roll?.guitar ?? false)
    readonly property int chosen: document?.rollSelectionCount ?? 0
    /// What the lane says of the notes selected.
    readonly property var notes: visible && chosen > 0 && lane ? lane.chosenNotes : ({})
    readonly property bool roomy: width >= 900
    readonly property bool compact: width < 720 || (chosen > 0 && width < 1180)
    /// The technique as buttons, or in a menu.
    readonly property bool buttons: chosen > 0 && width >= 980

    // The effects by their place in core::NoteEffect.
    readonly property var techniques: [
        { effect: 5, mark: qsTr("P.M."), name: qsTr("Palm mute"), icon: "" },
        { effect: 7, mark: qsTr("ring"), name: qsTr("Let ring"), icon: "" },
        { effect: 1, mark: qsTr("H·P"), name: qsTr("Joined to the note before: hammer-on or pull-off"), icon: "" },
        { effect: 2, mark: qsTr("sl."), name: qsTr("Slide to the next note"), icon: "" },
        { effect: 4, mark: "", name: qsTr("Vibrato"), icon: Icons.vibrato },
        { effect: 3, mark: "", name: qsTr("Bend"), icon: Icons.bend },
        { effect: 6, mark: "×", name: qsTr("Dead note"), icon: "" }
    ]

    function label(den: int): string {
        return den === 0 ? qsTr("Auto") : den === 12 ? qsTr("1/8T") : den === 24 ? qsTr("1/16T") : "1/" + den;
    }
    function has(effect: int): bool {
        return ((editor?.caretEffects ?? 0) >> effect & 1) === 1;
    }

    implicitHeight: Theme.scaled(31)
    color: Theme.bar
    clip: true

    component Line: Rectangle {
        Layout.preferredWidth: 1
        Layout.preferredHeight: strip.height - 8
        color: Theme.line
    }
    component Small: PlainLabel {
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
    }
    component StripChip: Chip {
        implicitHeight: Theme.scaled(22)
        sidePadding: 7
        fontSize: Theme.fontCaption
    }

    RowLayout {
        id: row

        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        spacing: 5

        Small {
            visible: strip.written && !strip.compact
            text: qsTr("Grid")
        }
        Row {
            visible: strip.written && !strip.compact
            spacing: 2

            Repeater {
                model: strip.divisions

                delegate: StripChip {
                    required property int modelData

                    objectName: "notesGrid_" + modelData
                    text: strip.label(modelData)
                    on: strip.gridDen === modelData
                    tip: modelData === 0 ? qsTr("Snap to the zoom level and tuplets")
                       : modelData === 12 || modelData === 24 ? qsTr("Snap and insert triplets")
                       : qsTr("Snap and insert notes at %1").arg(text)
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: tip
                    onClicked: strip.gridChosen(modelData)
                }
            }
        }
        StripChip {
            id: compactGrid

            objectName: "notesGridMenu"
            visible: strip.written && strip.compact
            text: qsTr("Grid %1").arg(strip.label(strip.gridDen)) + " ▾"
            Accessible.role: Accessible.Button
            onClicked: gridMenu.popup(compactGrid, 0, height)

            LaterMenu {
                id: gridMenu

                sourceComponent: AppMenu {
                    id: grids

                    previewTitle: strip.label(strip.gridDen)
                    previewIcon: Icons.quantize

                    MenuRows {
                        menu: grids
                        model: strip.divisions

                        delegate: AppMenuItem {
                            required property int modelData

                            text: strip.label(modelData)
                            previewTitle: text
                            previewDetail: grids.previewTitle
                            chosen: strip.gridDen === modelData
                            onTriggered: strip.gridChosen(modelData)
                        }
                    }
                }
            }
        }
        StripChip {
            id: voiceChip

            readonly property int voice: strip.document?.caretVoice ?? 1

            objectName: "rollVoice"
            visible: strip.document !== null
            text: qsTr("Voice %1").arg(voice) + " ▾"
            tip: qsTr("The voice notes are written in")
            Accessible.role: Accessible.Button
            onClicked: voiceMenu.popup(voiceChip, 0, height)

            LaterMenu {
                id: voiceMenu

                sourceComponent: AppMenu {
                    id: voices

                    previewTitle: qsTr("Voice %1").arg(voiceChip.voice)
                    previewIcon: Icons.notesByClick

                    MenuRows {
                        menu: voices
                        model: 4

                        delegate: AppMenuItem {
                            required property int index

                            text: qsTr("Voice %1").arg(index + 1)
                            previewTitle: text
                            chosen: voiceChip.voice === index + 1
                            onTriggered: strip.document?.setCaretVoice(index + 1)
                        }
                    }
                }
            }
        }
        Row {
            objectName: "rollLength"
            visible: strip.chosen > 0 && !strip.drums
            spacing: 0

            IconButton {
                implicitWidth: Theme.scaled(24)
                implicitHeight: Theme.scaled(24)
                padding: 4
                iconPath: Icons.minus
                tip: qsTr("Shorten note")
                keys: "−"
                onClicked: strip.lane?.resizeSelectionByGrid(-1)
            }
            Small {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Length")
            }
            IconButton {
                implicitWidth: Theme.scaled(24)
                implicitHeight: Theme.scaled(24)
                padding: 4
                iconPath: Icons.plus
                tip: qsTr("Lengthen note")
                keys: "+"
                onClicked: strip.lane?.resizeSelectionByGrid(1)
            }
        }

        // The notes selected: where they are played, and where else they can be.
        Line {
            visible: strip.chosen > 0
        }
        RowLayout {
            id: info

            objectName: "rollNotes"
            visible: strip.chosen > 0
            spacing: 6

            RollDot {
                visible: strip.guitar && strip.chosen === 1 && string > 0
                string: strip.notes.string ?? 0
            }
            PlainLabel {
                text: strip.chosen > 1 ? qsTr("%n note(s)", "", strip.chosen)
                    : strip.guitar ? (strip.notes.dead ? qsTr("Dead") : qsTr("Fret %1").arg(strip.notes.fret ?? 0))
                    : (strip.notes.name ?? "")
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            Small {
                visible: strip.chosen === 1 && text.length > 0
                text: strip.guitar ? (strip.notes.name ?? "")
                    : (strip.notes.string ?? 0) > 0 ? qsTr("string %1, fret %2").arg(strip.notes.string).arg(strip.notes.fret)
                    : ""
            }
            Small {
                visible: strip.guitar && strip.chosen === 1 && (strip.notes.places ?? []).length > 0 && strip.roomy
                text: qsTr("Also on")
            }
            Repeater {
                model: strip.guitar && strip.chosen === 1 ? strip.notes.places ?? [] : []

                delegate: AbstractButton {
                    id: place

                    required property var modelData

                    objectName: "rollPlace_" + modelData.string
                    implicitHeight: Theme.scaled(22)
                    implicitWidth: placeRow.implicitWidth + 12
                    focusPolicy: Qt.TabFocus
                    hoverEnabled: true
                    Accessible.name: tip.text
                    onClicked: strip.lane?.playOnString(modelData.string)

                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: place.pressed ? Theme.pressed : place.hovered ? Theme.hover : "transparent"
                        border.width: place.visualFocus ? 2 : 1
                        border.color: place.visualFocus ? Theme.accentInk : Theme.line
                    }
                    contentItem: Item {
                        Row {
                            id: placeRow

                            anchors.centerIn: parent
                            spacing: 5

                            RollDot {
                                anchors.verticalCenter: parent.verticalCenter
                                string: place.modelData.string
                            }
                            Small {
                                anchors.verticalCenter: parent.verticalCenter
                                text: place.modelData.fret
                                color: Theme.ink
                            }
                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                visible: place.modelData.near
                                width: 5
                                height: 5
                                radius: 3
                                color: Theme.beatInk
                            }
                        }
                    }
                    ToolTip {
                        id: tip

                        visible: place.hovered
                        delay: Theme.tipDelay
                        text: qsTr("The same note on string %1, fret %2").arg(place.modelData.string).arg(place.modelData.fret)
                              + (place.modelData.near ? qsTr(": the closest to the hand") : "")
                    }
                }
            }
            StripChip {
                objectName: "rollStringUp"
                visible: strip.guitar && strip.chosen > 1
                text: qsTr("String ↑")
                tip: qsTr("Play them on the string above, at the same pitch")
                onClicked: strip.document?.shiftRollString(true)
            }
            StripChip {
                objectName: "rollStringDown"
                visible: strip.guitar && strip.chosen > 1
                text: qsTr("String ↓")
                tip: qsTr("Play them on the string below, at the same pitch")
                onClicked: strip.document?.shiftRollString(false)
            }
        }
        Line {
            visible: strip.chosen > 0
        }
        Row {
            objectName: "rollTechnique"
            visible: strip.buttons && strip.guitar
            spacing: 3

            Repeater {
                model: strip.buttons && strip.guitar ? strip.techniques : []

                delegate: StripChip {
                    id: technique

                    required property var modelData

                    objectName: "rollEffect_" + modelData.effect
                    implicitWidth: Math.max(Theme.scaled(28), implicitContentWidth + 14)
                    text: modelData.mark
                    tip: modelData.name
                    on: strip.has(modelData.effect)
                    Accessible.name: modelData.name
                    onClicked: strip.editor?.toggleEffect(modelData.effect)

                    Icon {
                        anchors.centerIn: parent
                        visible: technique.modelData.icon.length > 0
                        width: Theme.scaled(16)
                        height: width
                        path: technique.modelData.icon
                        color: technique.on ? Theme.accentInk : Theme.ink
                    }
                }
            }
            StripChip {
                id: strum

                readonly property string way: strip.notes.strum ?? ""

                objectName: "rollStrum"
                visible: strip.notes.chord ?? false
                implicitWidth: Theme.scaled(28)
                text: ""
                on: way.length > 0
                tip: qsTr("Strum: down, up or none")
                Accessible.name: tip
                onClicked: strip.lane?.turnStrum()

                Icon {
                    anchors.centerIn: parent
                    width: Theme.scaled(16)
                    height: width
                    path: strum.way === "up" ? Icons.pickUp : Icons.pickDown
                    color: strum.on ? Theme.accentInk : Theme.ink
                }
            }
        }
        StripChip {
            id: techniqueMenuButton

            objectName: "rollTechniqueMenu"
            visible: strip.chosen > 0 && strip.guitar && !strip.buttons
            text: qsTr("Technique") + " ▾"
            Accessible.role: Accessible.Button
            onClicked: techniqueMenu.popup(techniqueMenuButton, 0, height)

            LaterMenu {
                id: techniqueMenu

                sourceComponent: AppMenu {
                    id: effects

                    MenuRows {
                        menu: effects
                        model: strip.techniques

                        delegate: AppMenuItem {
                            required property var modelData

                            text: modelData.name
                            iconPath: modelData.icon
                            chosen: strip.has(modelData.effect)
                            onTriggered: strip.editor?.toggleEffect(modelData.effect)
                        }
                    }
                    AppMenuItem {
                        text: qsTr("Strum: down, up or none")
                        shown: strip.notes.chord ?? false
                        iconPath: Icons.pickDown
                        onTriggered: strip.lane?.turnStrum()
                    }
                }
            }
        }
        StripChip {
            id: dynamicButton

            objectName: "rollDynamic"
            visible: strip.chosen > 0
            text: (strip.editor?.dynamicName(strip.editor.voiceDynamic) ?? "") + " ▾"
            tip: qsTr("The dynamic from here on")
            Accessible.role: Accessible.Button
            onClicked: dynamicMenu.popup(dynamicButton, 0, height)

            LaterMenu {
                id: dynamicMenu

                sourceComponent: AppMenu {
                    id: dynamics

                    MenuRows {
                        menu: dynamics
                        model: 8

                        delegate: AppMenuItem {
                            required property int index
                            readonly property int level: 7 - index

                            text: strip.editor?.dynamicName(level) ?? ""
                            chosen: strip.editor?.voiceDynamic === level
                            onTriggered: strip.editor?.setVoiceDynamic(level)
                        }
                    }
                }
            }
        }
        Item {
            Layout.fillWidth: true
        }
        Small {
            visible: strip.width >= 640
            text: strip.document?.caretKeyName ?? ""
        }
        IconButton {
            objectName: "rollFit"
            implicitWidth: Theme.scaled(26)
            implicitHeight: Theme.scaled(24)
            padding: 4
            iconPath: Icons.fitRows
            checked: strip.lane?.fitted ?? true
            tip: qsTr("Fit the rows to the notes")
            onClicked: strip.lane?.fitRows()
        }
        IconButton {
            objectName: "lowerFoldNotes"
            visible: !(strip.lane?.stringRows ?? false)
            implicitWidth: Theme.scaled(26)
            implicitHeight: Theme.scaled(24)
            padding: 4
            iconPath: Icons.foldNotes
            Accessible.role: Accessible.CheckBox
            Accessible.checked: checked
            tip: strip.drums ? qsTr("Show only the sounds in use") : qsTr("Show only pitches in use")
            checked: strip.folded
            onClicked: strip.foldToggled()
        }
    }
    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.line
    }
}
