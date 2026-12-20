// SPDX-License-Identifier: AGPL-3.0-or-later
// The keyboard entry tools, at the left of the tool row: the note value typing
// uses, the dot, the tuplet, the voice, notes by click, a rest, delete, the
// chord symbol, the text, the lyrics and the measure. The note effects have a
// palette of their own (EffectsPalette).
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    // What is at the document's caret, read and edited.
    required property CaretEditor editor
    /// Whether a click on a staff of notation puts a note (ADR-0200): the
    /// window's, lit on its tool.
    property bool notesByClick: false
    /// When the window is narrow, collapse the 4-voice strip into one compact button.
    property bool compactVoices: false
    /// Whether inactive voices are dimmed on the score and piano roll.
    property bool dimInactiveVoices: true

    /// The notes-by-click tool: on or off.
    signal notesByClickRequested
    /// Toggle dimming of inactive voices from the voice menu.
    signal dimInactiveVoicesToggled
    /// The measure button: the caret's measure, its signatures and length.
    signal measureRequested
    /// The chord button: the chord symbol of the caret's beat (ADR-0080).
    signal chordRequested
    /// The text button: the text above the caret's beat (ADR-0081).
    signal textRequested
    /// The lyrics button: the verses of the caret's staff (ADR-0084).
    signal lyricsRequested

    // Note values from the music font's metronome marks, longest first.
    readonly property var values: [
        { value: 1, symbol: "", tip: qsTr("Whole note") },
        { value: 2, symbol: "", tip: qsTr("Half note") },
        { value: 4, symbol: "", tip: qsTr("Quarter note") },
        { value: 8, symbol: "", tip: qsTr("Eighth note") },
        { value: 16, symbol: "", tip: qsTr("16th note") },
        { value: 32, symbol: "", tip: qsTr("32nd note") },
        { value: 64, symbol: "", tip: qsTr("64th note") }
    ]
    readonly property int currentIndex: values.findIndex(entry => entry.value === document.inputValue)
    readonly property color ink: Theme.ink

    implicitWidth: row.implicitWidth
    implicitHeight: Theme.control

    // A tool of the row: a click never takes the keyboard from the score, and
    // Tab reaches it (ADR-0235).
    component Tool: AbstractButton {
        id: tool
        HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

        property string tip
        /// The keys that do the same, as KeyNames.native() writes them, shown
        /// after the tip; empty for none.
        property string keys
        /// Lit in the accent: what typing uses now.
        property bool lit: false

        implicitWidth: 30
        implicitHeight: Theme.toolSmall
        padding: 0
        focusPolicy: Qt.TabFocus
        hoverEnabled: true

        background: Rectangle {
            radius: Theme.radiusSmall
            color: tool.pressed ? Theme.pressed : tool.lit ? Theme.accentWash
                                                           : tool.hovered ? Theme.hover : "transparent"
            border.width: tool.visualFocus ? 2 : tool.lit ? 1 : 0
            border.color: tool.visualFocus ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.4)
        }

        ToolTip.visible: hovered && tip.length > 0
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: KeyMap.tip(tip, keys)
        Accessible.name: tip
    }

    // A tool drawn as a line icon, with a dot while the caret's beat has what
    // it sets.
    component IconTool: Tool {
        id: iconTool

        property string path
        property bool marked: false

        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                path: iconTool.path
                color: iconTool.lit ? Theme.accentInk : root.ink
            }
            Rectangle {
                width: 6
                height: 6
                radius: 3
                anchors.right: parent.right
                // Leave the upper corner free for the chord extension.
                anchors.bottom: parent.bottom
                anchors.margins: 3
                color: Theme.accent
                visible: iconTool.marked
            }
        }
    }

    component TupletSymbol: Item {
        required property int number
        required property color ink
        Icon {
            anchors.fill: parent
            path: Icons.tupletBracket
            color: parent.ink
            lineWidth: 1.6
        }
        MusicSymbol {
            anchors.centerIn: parent
            symbol: String.fromCharCode(0xE880 + parent.number)
            size: parent.width
            color: parent.ink
        }
    }

    // A tuplet in the tuplet menu, checked when the input has it.
    component TupletItem: AppMenuItem {
        id: tupletChoice
        required property int actual

        leftPadding: 54
        TupletSymbol {
            x: 25
            anchors.verticalCenter: parent.verticalCenter
            width: 24
            height: width
            number: tupletChoice.actual
            ink: tupletChoice.chosen ? Theme.accentInk : Theme.ink
        }
        chosen: root.document.inputTuplet === actual
        onTriggered: root.document.setInputTuplet(actual)
    }

    // A voice in the voice menu, checked when the caret is in it.
    component VoiceItem: AppMenuItem {
        required property int voice

        keys: KeyNames.native("Alt+" + voice)
        text: qsTr("Voice %1").arg(voice)
        chosen: root.document.caretVoice === voice
        onTriggered: root.document.setCaretVoice(voice)
    }

    component Separator: Item {
        width: 9
        height: Theme.toolSmall

        Rectangle {
            anchors.centerIn: parent
            width: 1
            height: 18
            color: Theme.line
        }
    }

    Row {
        id: row

        anchors.verticalCenter: parent.verticalCenter
        spacing: 4

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: valueBox.width + 2
            height: Theme.control
            radius: Theme.radiusSmall
            color: Theme.hover
            border.color: Theme.line

            Item {
                id: valueBox

                anchors.centerIn: parent
                width: valueRow.width
                height: Theme.toolSmall

                // The chosen value, gliding from one to the next.
                Rectangle {
                    readonly property Item target: valueRepeater.count > root.currentIndex
                                                   && root.currentIndex >= 0
                                                   ? valueRepeater.itemAt(root.currentIndex) : null

                    visible: target !== null
                    x: target ? target.x : 0
                    width: 30
                    height: Theme.toolSmall
                    radius: Theme.radiusSmall - 1
                    color: Theme.accentWash
                    border.color: Qt.alpha(Theme.accentInk, 0.4)

                    Behavior on x {
                        NumberAnimation {
                            duration: Theme.quick
                            easing.type: Easing.OutCubic
                        }
                    }
                }

                Row {
                    id: valueRow

                    Repeater {
                        id: valueRepeater

                        model: root.values

                        delegate: Tool {
                            id: valueTool

                            required property var modelData
                            required property int index

                            tip: qsTr("%1 (+ longer, - shorter)").arg(modelData.tip)
                            onClicked: root.document.setInputValue(modelData.value)

                            contentItem: MusicSymbol {
                                symbol: valueTool.modelData.symbol
                                size: 22
                                color: valueTool.index === root.currentIndex ? Theme.accentInk : root.ink
                            }
                        }
                    }
                }
            }
        }

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: modifierRow.implicitWidth + 2
            height: Theme.control
            radius: Theme.radiusSmall
            color: Theme.hover
            border.color: Theme.line

            Row {
                id: modifierRow

                anchors.centerIn: parent

                Tool {
                    tip: qsTr("Dotted (.)")
                    lit: root.document.inputDotted
                    onClicked: root.document.toggleDot()

                    contentItem: MusicSymbol {
                        symbol: ""
                        size: 30
                        color: root.document.inputDotted ? Theme.accentInk : root.ink
                    }
                }

                // The tuplet (ADR-0050): a click toggles a triplet, a right click or a
                // long press picks another.
                Tool {
                    id: tuplet

                    readonly property bool on: root.document.inputTuplet > 0

                    tip: qsTr("Triplet (%1); a right click for other tuplets (%2 to %3)")
                         .arg(KeyNames.native("Ctrl+3")).arg(KeyNames.native("Ctrl+2"))
                         .arg(KeyNames.native("Ctrl+9"))
                    lit: on
                    onClicked: root.document.setInputTuplet(on ? 0 : 3)
                    onPressAndHold: tupletMenu.popup(tuplet, 0, tuplet.height + 6)

                    contentItem: Item {
                        TupletSymbol {
                            anchors.centerIn: parent
                            width: 22
                            height: width
                            number: tuplet.on ? root.document.inputTuplet : 3
                            ink: tuplet.on ? Theme.accentInk : root.ink
                        }
                        Tool {
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            width: 13
                            height: 13
                            tip: tuplet.tip
                            onClicked: tupletMenu.popup(tuplet, 0, tuplet.height + 6)
                            contentItem: Icon {
                                lineWidth: 1.8
                                path: Icons.chevronDown
                                color: tuplet.on ? Theme.accentInk : Theme.inkSoft
                            }
                        }
                    }

                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: tupletMenu.popup(tuplet, 0, tuplet.height + 6)
                    }

                    AppMenu {
                        id: tupletMenu

                        TupletItem {
                            actual: 2
                            text: qsTr("Duplet (2 in the time of 3)")
                        }
                        TupletItem {
                            actual: 3
                            text: qsTr("Triplet (3 in the time of 2)")
                        }
                        TupletItem {
                            actual: 4
                            text: qsTr("Quadruplet (4 in the time of 3)")
                        }
                        TupletItem {
                            actual: 5
                            text: qsTr("Quintuplet (5 in the time of 4)")
                        }
                        TupletItem {
                            actual: 6
                            text: qsTr("Sextuplet (6 in the time of 4)")
                        }
                        TupletItem {
                            actual: 7
                            text: qsTr("Septuplet (7 in the time of 4)")
                        }
                        TupletItem {
                            actual: 9
                            text: qsTr("Nonuplet (9 in the time of 8)")
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            text: qsTr("No tuplet")
                            enabled: tuplet.on
                            onTriggered: root.document.setInputTuplet(0)
                        }
                    }
                }

                // Voices 1 to 4 (Alt+1 to Alt+4): direct strip in normal widths with
                // occupied-voice dots, or a compact V<n> button in narrow windows, plus
                // swap / move / clear / dim actions in `voiceMenu`.
                Item {
                    id: voiceControl

                    readonly property int voice: root.document.caretVoice
                    readonly property int occupied: root.document.caretOccupiedVoices
                    readonly property bool hasOccupiedInCurrent: (occupied & (1 << (voice - 1))) !== 0

                    anchors.verticalCenter: parent.verticalCenter
                    implicitWidth: root.compactVoices ? voiceCompactBtn.implicitWidth : voiceStrip.width
                    implicitHeight: Theme.toolSmall

                    Item {
                        id: voiceStrip

                        objectName: "voiceStrip"
                        visible: !root.compactVoices
                        height: Theme.toolSmall
                        width: voiceStripRow.implicitWidth

                        Row {
                            id: voiceStripRow

                            anchors.centerIn: parent
                            spacing: 1

                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 1
                                height: 16
                                color: Theme.line
                            }

                            Item {
                                width: 2
                                height: 1
                            }

                            Repeater {
                                model: 4

                                delegate: AbstractButton {
                                    HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
                                    required property int index

                                    readonly property int voiceNum: index + 1
                                    readonly property bool active: voiceControl.voice === voiceNum
                                    readonly property bool occupied: (voiceControl.occupied & (1 << index)) !== 0
                                    readonly property color hue: Theme.voiceHue(voiceNum, false)

                                    objectName: "voiceBtn" + voiceNum
                                    implicitWidth: 22
                                    implicitHeight: Theme.toolSmall
                                    padding: 0
                                    focusPolicy: Qt.TabFocus
                                    hoverEnabled: true
                                    onClicked: root.document.setCaretVoice(voiceNum)

                                    background: Rectangle {
                                        radius: Theme.radiusSmall
                                        color: parent.pressed ? Theme.pressed
                                               : active ? Qt.alpha(hue, 0.22)
                                               : parent.hovered ? Theme.hover : "transparent"
                                        border.width: parent.visualFocus ? 2 : active ? 1 : 0
                                        border.color: parent.visualFocus ? Theme.accentInk : Qt.alpha(hue, 0.65)
                                    }

                                    contentItem: Item {
                                        Label {
                                            anchors.centerIn: parent
                                            anchors.verticalCenterOffset: -3
                                            text: voiceNum.toString()
                                            textFormat: Text.PlainText
                                            font.pixelSize: Theme.fontSmall
                                            font.weight: active ? Font.Bold : Font.Medium
                                            font.features: {"tnum": 1}
                                            color: active ? hue : occupied ? root.ink : Theme.inkSoft
                                        }

                                        Rectangle {
                                            anchors.horizontalCenter: parent.horizontalCenter
                                            anchors.bottom: parent.bottom
                                            anchors.bottomMargin: 5
                                            width: 4
                                            height: 4
                                            radius: 2
                                            color: hue
                                            visible: occupied
                                        }
                                    }

                                    ToolTip.visible: hovered
                                    ToolTip.delay: Theme.tipDelay
                                    ToolTip.text: qsTr("Voice %1 (%2)").arg(voiceNum)
                                                  .arg(KeyNames.native("Alt+" + voiceNum))
                                    Accessible.name: qsTr("Voice %1").arg(voiceNum)

                                    TapHandler {
                                        acceptedButtons: Qt.RightButton
                                        onTapped: voiceMenu.popup(voiceStrip, 0,
                                                                  voiceStrip.height + 6)
                                    }
                                }
                            }

                            // Every voice in full and in its colour, and every
                            // short voice's gap as strong as the caret's.
                            AbstractButton {
                                id: allVoicesBtn
                                HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

                                readonly property bool on: !root.dimInactiveVoices

                                objectName: "allVoicesBtn"
                                implicitWidth: 22
                                implicitHeight: Theme.toolSmall
                                padding: 0
                                focusPolicy: Qt.TabFocus
                                hoverEnabled: true
                                onClicked: root.dimInactiveVoicesToggled()
                                Accessible.role: Accessible.CheckBox
                                Accessible.name: qsTr("Show all voices")
                                Accessible.checked: on

                                background: Rectangle {
                                    radius: Theme.radiusSmall
                                    color: allVoicesBtn.pressed ? Theme.pressed
                                           : allVoicesBtn.on ? Theme.accentWash
                                           : allVoicesBtn.hovered ? Theme.hover : "transparent"
                                    border.width: allVoicesBtn.visualFocus ? 2 : allVoicesBtn.on ? 1 : 0
                                    border.color: allVoicesBtn.visualFocus ? Theme.accentInk
                                                                          : Qt.alpha(Theme.accentInk, 0.5)
                                }
                                contentItem: Item {
                                    Grid {
                                        anchors.centerIn: parent
                                        columns: 2
                                        spacing: 2

                                        Repeater {
                                            model: 4

                                            Rectangle {
                                                required property int index

                                                width: 5
                                                height: 5
                                                radius: 2.5
                                                color: Theme.voiceHue(index + 1, false)
                                                opacity: allVoicesBtn.on ? 1.0 : 0.45
                                            }
                                        }
                                    }
                                }

                                ToolTip.visible: hovered
                                ToolTip.delay: Theme.tipDelay
                                ToolTip.text: allVoicesBtn.on ? qsTr("Showing all voices: click to dim the others")
                                                              : qsTr("Show all voices")
                            }

                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 1
                                height: 14
                                color: Theme.line
                            }

                            AbstractButton {
                                id: voiceActionsBtn
                                HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

                                objectName: "voiceActionsBtn"
                                implicitWidth: 18
                                implicitHeight: Theme.toolSmall
                                padding: 0
                                focusPolicy: Qt.TabFocus
                                hoverEnabled: true
                                onClicked: voiceMenu.popup(voiceStrip, 0, voiceStrip.height + 6)

                                background: Rectangle {
                                    radius: Theme.radiusSmall
                                    color: parent.pressed ? Theme.pressed
                                           : parent.hovered ? Theme.hover : "transparent"
                                    border.width: parent.visualFocus ? 2 : 0
                                    border.color: Theme.accentInk
                                }

                                contentItem: Icon {
                                    anchors.centerIn: parent
                                    width: 10
                                    height: 10
                                    lineWidth: 1.8
                                    path: Icons.chevronDown
                                    color: Theme.inkSoft
                                }

                                ToolTip.visible: hovered
                                ToolTip.delay: Theme.tipDelay
                                ToolTip.text: qsTr("Voice actions")
                                Accessible.name: qsTr("Voice actions")
                            }
                        }
                    }

                    Tool {
                        id: voiceCompactBtn

                        readonly property color hue: Theme.voiceHue(voiceControl.voice, false)

                        objectName: "voiceCompactBtn"
                        visible: root.compactVoices
                        implicitWidth: 34
                        tip: qsTr("Voice %1 (%2 to %3)").arg(voiceControl.voice)
                             .arg(KeyNames.native("Alt+1")).arg(KeyNames.native("Alt+4"))
                        lit: voiceControl.voice > 1
                        onClicked: voiceMenu.popup(voiceCompactBtn, 0, voiceCompactBtn.height + 6)

                        contentItem: Item {
                            Label {
                                anchors.centerIn: parent
                                anchors.horizontalCenterOffset: -3
                                text: qsTr("V%1").arg(voiceControl.voice)
                                textFormat: Text.PlainText
                                font.pixelSize: Theme.fontSmall
                                font.weight: Font.DemiBold
                                color: voiceControl.voice > 1 ? voiceCompactBtn.hue : root.ink
                            }
                            Icon {
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.rightMargin: 2
                                anchors.bottomMargin: 2
                                width: 8
                                height: 8
                                lineWidth: 1.8
                                path: Icons.chevronDown
                                color: voiceControl.voice > 1 ? voiceCompactBtn.hue : Theme.inkSoft
                            }
                        }

                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: voiceMenu.popup(voiceCompactBtn, 0, voiceCompactBtn.height + 6)
                        }
                    }

                    AppMenu {
                        id: voiceMenu

                        VoiceItem {
                            voice: 1
                        }
                        VoiceItem {
                            voice: 2
                        }
                        VoiceItem {
                            voice: 3
                        }
                        VoiceItem {
                            voice: 4
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "edit.swapVoices12"
                            text: qsTr("Swap voices 1 and 2")
                            enabled: (voiceControl.occupied & 3) !== 0
                            onTriggered: root.document.swapVoices(1, 2)
                        }
                        AppMenu {
                            title: qsTr("Move voice %1 to").arg(voiceControl.voice)
                            enabled: voiceControl.hasOccupiedInCurrent

                            AppMenuItem {
                                text: qsTr("Voice 1")
                                enabled: voiceControl.voice !== 1
                                onTriggered: root.document.moveCaretVoiceTo(1)
                            }
                            AppMenuItem {
                                text: qsTr("Voice 2")
                                enabled: voiceControl.voice !== 2
                                onTriggered: root.document.moveCaretVoiceTo(2)
                            }
                            AppMenuItem {
                                text: qsTr("Voice 3")
                                enabled: voiceControl.voice !== 3
                                onTriggered: root.document.moveCaretVoiceTo(3)
                            }
                            AppMenuItem {
                                text: qsTr("Voice 4")
                                enabled: voiceControl.voice !== 4
                                onTriggered: root.document.moveCaretVoiceTo(4)
                            }
                        }
                        AppMenuItem {
                            command: "edit.clearVoice"
                            text: qsTr("Clear voice %1").arg(voiceControl.voice)
                            enabled: voiceControl.hasOccupiedInCurrent
                            onTriggered: root.document.clearCaretVoice()
                        }
                        AppMenuSeparator {}
                        AppMenuItem {
                            command: "view.allVoices"
                            text: qsTr("Show all voices")
                            chosen: !root.dimInactiveVoices
                            onTriggered: root.dimInactiveVoicesToggled()
                        }
                    }
                }
            }
        }

        Separator {}

        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            Chip {
                visible: root.editor.caretOnDrums
                text: qsTr("Kit")
                tip: qsTr("Percussion and shortcuts (0)")
                onClicked: root.document.typeDigit(0)
            }
            IconTool {
                visible: root.compactVoices
                path: "M5 3 L19 12 L12 13 L9 20 Z"
                tip: qsTr("Select notes or place the caret")
                lit: !root.notesByClick
                Accessible.role: Accessible.RadioButton
                Accessible.checked: lit
                onClicked: if (root.notesByClick) root.notesByClickRequested()
            }
            IconTool {
                visible: root.compactVoices
                path: Icons.notesByClick
                tip: qsTr("Write a note. Shift+click adds to the chord.")
                keys: KeyMap.labels["edit.notesByClick"] ?? ""
                lit: root.notesByClick
                Accessible.role: Accessible.RadioButton
                Accessible.checked: lit
                onClicked: if (!root.notesByClick) root.notesByClickRequested()
            }
            SegmentedControl {
                objectName: "notesByClickTool"
                visible: !root.compactVoices
                height: Theme.toolSmall
                sidePadding: 7
                labels: [qsTr("Select"), qsTr("Write")]
                hints: [qsTr("Select notes or place the caret"),
                        KeyMap.tip(qsTr("Write a note. Shift+click adds to the chord."),
                                   KeyMap.labels["edit.notesByClick"] ?? "")]
                currentIndex: root.notesByClick ? 1 : 0
                onActivated: index => {
                    if ((index === 1) !== root.notesByClick)
                        root.notesByClickRequested();
                }
            }
            Tool {
                tip: qsTr("Insert a rest")
                keys: "R / " + KeyNames.native("Ins")
                onClicked: root.editor.insertRest()

                contentItem: MusicSymbol {
                    symbol: ""
                    size: 20
                    color: root.ink
                }
            }
            IconTool {
                tip: qsTr("Delete the note (%1); the beat with %2").arg(KeyNames.native("Del"))
                     .arg(KeyNames.native("Ctrl+Del"))
                path: Icons.trash
                onClicked: root.editor.deleteAtCaret()
            }
        }

        Separator {}

        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            IconTool {
                tip: qsTr("Chord symbol")
                keys: KeyMap.labels["edit.chord"] ?? ""
                path: Icons.chord
                marked: root.editor.caretChord.length > 0
                onClicked: root.chordRequested()
            }
            IconTool {
                tip: qsTr("Text")
                keys: KeyMap.labels["edit.text"] ?? ""
                path: Icons.text
                marked: root.editor.caretText.length > 0
                onClicked: root.textRequested()
            }
            IconTool {
                tip: qsTr("Lyrics")
                keys: KeyMap.labels["edit.lyrics"] ?? ""
                path: Icons.lyrics
                onClicked: root.lyricsRequested()
            }
            IconTool {
                tip: qsTr("Measure: signatures, insert, delete")
                keys: KeyMap.labels["edit.measure"] ?? ""
                path: Icons.measure
                onClicked: root.measureRequested()
            }
        }
    }
}
