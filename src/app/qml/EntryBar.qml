// SPDX-License-Identifier: AGPL-3.0-or-later
// The keyboard entry tools, at the left of the tool row: the note value typing
// uses, the dot, the tuplet, the voice, notes by click, a rest, delete, the
// chord symbol, the text, the lyrics and the measure. The note effects have a
// palette of their own (EffectsPalette).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore as Core
import Ghostnote.App

Rectangle {
    id: root

    Accessible.name: settings.tip
    Accessible.role: Accessible.ToolBar
    activeFocusOnTab: true
    color: "transparent"
    radius: Theme.radiusSmall
    border.color: Theme.lilac
    border.width: activeFocus ? 1 : 0
    Keys.onMenuPressed: options.open()
    Keys.onReturnPressed: options.open()

    required property ScoreDocument document
    // What is at the document's caret, read and edited.
    required property CaretEditor editor
    /// Whether a click on a staff of notation puts a note (ADR-0200): the
    /// window's, lit on its tool.
    property bool notesByClick: false
    /// In a narrow window, offer all four voices from a single menu.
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
    readonly property color ink: Theme.pearl

    property bool remember: false
    property bool small: false
    property var order: [0, 1, 2, 3, 4]
    property var hidden: []
    property var arrangements: [[], [], [], [], []]
    readonly property var names: [qsTr("Duration"), qsTr("Rhythm"), qsTr("Voices"), qsTr("Editing"), qsTr("Annotations")]
    readonly property var groups: [durations, rhythm, voiceControl, edits, annotations]
    readonly property real gap: small || compactVoices ? 6 : 12
    property bool roomy: true
    readonly property real cell: compactVoices ? (small ? 23 : 25) : small ? 30 : roomy ? 38 : 31
    readonly property real toolHeight: Math.max(Theme.toolSmall, cell)

    function groupX(group: int): real {
        let start = 0;
        for (const id of order) {
            if (id === group)
                break;
            if (!hidden.includes(id))
                start += groups[id].width + gap;
        }
        return start;
    }
    function rearrange(id: int, items: var) {
        const next = arrangements.slice();
        next[id] = items;
        arrangements = next;
        save();
    }
    function save() {
        if (prefs.item)
            prefs.item.layout = JSON.stringify({small: small, order: order, hidden: hidden,
                                                arrangements: arrangements});
    }
    function move(index: int, direction: int) {
        const next = order.slice();
        next.splice(index + direction, 0, next.splice(index, 1)[0]);
        order = next;
    }

    Loader {
        id: prefs
        active: root.remember
        sourceComponent: Core.Settings {
            category: "EntryBar"
            property string layout
        }
        onLoaded: {
            if (!item.layout)
                return;
            try {
                const state = JSON.parse(item.layout);
                if (state.order.length === 5 && root.order.every(i => state.order.includes(i))
                        && Array.isArray(state.hidden) && state.arrangements.length === 5
                        && state.arrangements.every(a => Array.isArray(a))) {
                    root.order = state.order;
                    root.hidden = state.hidden;
                    root.small = !!state.small;
                    root.arrangements = state.arrangements;
                }
            } catch (_) {
                item.layout = "";
            }
        }
    }

    implicitWidth: settings.x + settings.width
    implicitHeight: root.toolHeight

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

        implicitWidth: root.cell
        implicitHeight: root.toolHeight
        padding: 0
        focusPolicy: Qt.TabFocus
        hoverEnabled: true

        background: Rectangle {
            radius: Theme.radiusSmall
            color: tool.pressed ? Theme.nightPressed : tool.lit ? Qt.alpha(Theme.lilac, 0.16)
                                                           : tool.hovered ? Theme.nightHover : "transparent"
            border.width: tool.visualFocus ? 2 : tool.lit ? 1 : 0
            border.color: tool.visualFocus ? Theme.lilac : Qt.alpha(Theme.lilac, 0.4)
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
                width: root.small ? 18 : 21
                height: width
                path: iconTool.path
                color: iconTool.lit ? Theme.lilac : root.ink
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
        previewTitle: root.currentIndex >= 0
                      ? qsTr("%1 × %2").arg(actual).arg(root.values[root.currentIndex].tip) : text
        onTriggered: root.document.setInputTuplet(actual)
    }

    // A voice in the voice menu, checked when the caret is in it.
    component VoiceItem: AppMenuItem {
        required property int voice

        keys: KeyNames.native("Alt+" + voice)
        text: qsTr("Voice %1").arg(voice)
        chosen: root.document.caretVoice === voice
        previewTitle: chosen ? text : qsTr("Voice %1 → %2").arg(root.document.caretVoice).arg(voice)
        previewDetail: (root.document.caretOccupiedVoices & (1 << (voice - 1)))
                       ? qsTr("Measure %1 · In use").arg(root.document.caretMeasure + 1)
                       : qsTr("Measure %1 · Empty").arg(root.document.caretMeasure + 1)
        onTriggered: root.document.setCaretVoice(voice)
    }

    component MoveVoiceItem: AppMenuItem {
        required property int targetVoice

        text: qsTr("Voice %1").arg(targetVoice)
        enabled: root.document.caretVoice !== targetVoice
        previewTitle: qsTr("Voice %1 → %2").arg(root.document.caretVoice).arg(targetVoice)
        previewDetail: qsTr("Measure %1").arg(root.document.caretMeasure + 1)
        onTriggered: root.document.moveCaretVoiceTo(targetVoice)
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: point => {
            const item = row.childAt(point.position.x, point.position.y);
            if (item !== voiceControl && item !== rhythm)
                options.open();
        }
    }

    Sheet {
        id: options

        objectName: "entryLayout"
        x: Math.max(0, settings.x + settings.width - width)
        y: root.height + 4
        width: 292
        onClosed: root.save()
        contentItem: ColumnLayout {
            Chip {
                text: qsTr("Compact")
                on: root.small
                onClicked: root.small = !root.small
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Theme.scaled(42)
                color: Theme.night
                radius: Theme.radiusSmall
                Accessible.role: Accessible.StaticText
                Accessible.name: root.order.filter(i => !root.hidden.includes(i)).map(i => root.names[i]).join(", ")
                Row {
                    anchors.centerIn: parent
                    spacing: root.small ? 3 : 6
                    Repeater {
                        model: options.visible ? root.order.filter(i => !root.hidden.includes(i)) : []
                        Rectangle {
                            required property int modelData
                            width: root.small ? 31 : 39
                            height: root.small ? 24 : 30
                            radius: Theme.radiusSmall
                            color: Theme.nightHover
                            Icon {
                                anchors.centerIn: parent
                                width: root.small ? 14 : 18
                                height: width
                                path: [Icons.notation, Icons.tupletBracket, Icons.measure, Icons.notesByClick,
                                       Icons.chord][parent.modelData]
                                color: Theme.lilac
                            }
                            ToolTip.visible: groupHover.hovered
                            ToolTip.text: root.names[modelData]
                            ToolTip.delay: Theme.tipDelay
                            HoverHandler { id: groupHover }
                        }
                    }
                }
            }
            Repeater {
                model: 5
                delegate: RowLayout {
                    id: line
                    required property int index
                    readonly property int group: root.order[index]
                    Chip {
                        Layout.fillWidth: true
                        text: root.names[line.group]
                        on: !root.hidden.includes(line.group)
                        onClicked: root.hidden = on ? root.hidden.concat([line.group])
                                                    : root.hidden.filter(i => i !== line.group)
                    }
                    IconButton {
                        iconPath: Icons.chevronUp
                        tip: qsTr("Move up")
                        enabled: line.index > 0
                        onClicked: root.move(line.index, -1)
                    }
                    IconButton {
                        iconPath: Icons.chevronDown
                        tip: qsTr("Move down")
                        enabled: line.index < 4
                        onClicked: root.move(line.index, 1)
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.inkSoft
                text: qsTr("Drag tools within a group to reorder them.")
            }
            Chip {
                text: qsTr("Restore layout")
                onClicked: {
                    root.order = [0, 1, 2, 3, 4];
                    root.hidden = [];
                    root.small = false;
                    root.arrangements = [[], [], [], [], []];
                }
            }
        }
    }
    Repeater {
        model: 5
        delegate: Rectangle {
            required property int index
            visible: x > 0 && !root.hidden.includes(index)
            x: root.groupX(index) - root.gap / 2
            anchors.verticalCenter: parent.verticalCenter
            width: 1
            height: 20
            color: Theme.nightLine
        }
    }
    Item {
        id: row
        width: settings.x
        height: parent.height

        Rectangle {
            id: durations
            x: root.groupX(0)
            visible: !root.hidden.includes(0)
            anchors.verticalCenter: parent.verticalCenter
            width: valueBox.width + 2
            height: root.toolHeight
            radius: Theme.radiusSmall
            color: "transparent"

            Item {
                id: valueBox

                anchors.centerIn: parent
                width: valueRow.width
                height: root.toolHeight

                // The chosen value, gliding from one to the next.
                Rectangle {
                    readonly property Item target: valueRepeater.count > root.currentIndex
                                                   && root.currentIndex >= 0
                                                   ? valueRepeater.itemAt(root.currentIndex) : null

                    visible: target !== null
                    x: target ? target.x : 0
                    width: root.cell
                    height: root.toolHeight
                    radius: Theme.radiusSmall - 1
                    color: Qt.alpha(Theme.lilac, 0.16)
                    border.color: Qt.alpha(Theme.lilac, 0.4)

                    Behavior on x {
                        NumberAnimation {
                            duration: Theme.quick
                            easing.type: Easing.OutCubic
                        }
                    }
                }

                EntryGroup {
                    id: valueRow
                    height: root.toolHeight
                    groupIndex: 0
                    Accessible.name: root.names[0]
                    order: root.arrangements[0]
                    onReordered: (id, items) => root.rearrange(id, items)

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
                                size: root.small ? 20 : 23
                                color: valueTool.index === root.currentIndex ? Theme.lilac : root.ink
                            }
                        }
                    }
                }
            }
        }

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            id: rhythm
            x: root.groupX(1)
            visible: !root.hidden.includes(1)
            width: modifierRow.implicitWidth + 2
            height: root.toolHeight
            radius: Theme.radiusSmall
            color: "transparent"

            EntryGroup {
                id: modifierRow
                height: root.toolHeight
                groupIndex: 1
                Accessible.name: root.names[1]
                order: root.arrangements[1]
                onReordered: (id, items) => root.rearrange(id, items)

                anchors.centerIn: parent

                Tool {
                    tip: qsTr("Dotted (.)")
                    lit: root.document.inputDotted
                    onClicked: root.document.toggleDot()

                    contentItem: MusicSymbol {
                        symbol: ""
                        size: 30
                        color: root.document.inputDotted ? Theme.lilac : root.ink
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
                    // With notes chosen it goes to their beats, whatever the caret's has.
                    onClicked: root.document.setInputTuplet(
                                   on && root.document.rollSelectionCount < 2 ? 0 : 3)
                    onPressAndHold: tupletMenu.popup(tuplet, 0, tuplet.height + 6)

                    contentItem: Item {
                        TupletSymbol {
                            anchors.centerIn: parent
                            width: 22
                            height: width
                            number: tuplet.on ? root.document.inputTuplet : 3
                            ink: tuplet.on ? Theme.lilac : root.ink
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
                                color: tuplet.on ? Theme.lilac : Theme.pearlSoft
                            }
                        }
                    }

                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: tupletMenu.popup(tuplet, 0, tuplet.height + 6)
                    }

                    AppMenu {
                        id: tupletMenu
                        previewIcon: Icons.tupletBracket
                        previewTitle: root.currentIndex >= 0 ? root.values[root.currentIndex].tip : qsTr("Duration")
                        previewDetail: qsTr("Voice %1").arg(root.document.caretVoice)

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
                            previewTitle: root.currentIndex >= 0 ? root.values[root.currentIndex].tip : text
                            enabled: tuplet.on
                            onTriggered: root.document.setInputTuplet(0)
                        }
                    }
                }

            }
        }

        // Voices 1 to 4 (Alt+1 to Alt+4): direct strip in normal widths with
        // occupied-voice dots, or a compact V<n> button in narrow windows, plus
        // swap / move / clear / dim actions in `voiceMenu`.
        Item {
            id: voiceControl
            x: root.groupX(2)
            visible: !root.hidden.includes(2)

            readonly property int voice: root.document.caretVoice
            readonly property int occupied: root.document.caretOccupiedVoices
            readonly property bool hasOccupiedInCurrent: (occupied & (1 << (voice - 1))) !== 0

            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: root.compactVoices ? voiceCompactBtn.implicitWidth : voiceStrip.width
            implicitHeight: root.toolHeight

            Item {
                id: voiceStrip

                objectName: "voiceStrip"
                visible: !root.compactVoices
                height: root.toolHeight
                width: voiceStripRow.implicitWidth

                EntryGroup {
                    id: voiceStripRow
                    height: root.toolHeight
                    groupIndex: 2
                    Accessible.name: root.names[2]
                    order: root.arrangements[2]
                    onReordered: (id, items) => root.rearrange(id, items)
                    anchors.centerIn: parent
                    spacing: 1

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
                            implicitWidth: Math.max(22, root.cell - 6)
                            implicitHeight: root.toolHeight
                            padding: 0
                            focusPolicy: Qt.TabFocus
                            hoverEnabled: true
                            onClicked: root.document.setCaretVoice(voiceNum)

                            background: Rectangle {
                                radius: Theme.radiusSmall
                                color: parent.pressed ? Theme.nightPressed
                                       : active ? Qt.alpha(hue, 0.14)
                                       : parent.hovered ? Theme.nightHover : "transparent"
                                border.width: parent.visualFocus ? 2 : active ? 1 : 0
                                border.color: parent.visualFocus ? Theme.lilac : Qt.alpha(hue, 0.65)
                            }

                            contentItem: Item {
                                Label {
                                    anchors.centerIn: parent
                                    anchors.verticalCenterOffset: -3
                                    text: voiceNum.toString()
                                    textFormat: Text.PlainText
                                    font.pixelSize: root.small ? Theme.fontSmall : Theme.fontTitle
                                    font.weight: active ? Font.Bold : Font.Medium
                                    font.features: {"tnum": 1}
                                    color: active ? hue : occupied ? root.ink : Theme.pearlSoft
                                }

                                Rectangle {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    anchors.bottom: parent.bottom
                                    anchors.bottomMargin: 5
                                    width: 4
                                    height: 4
                                    radius: 2
                                    color: hue
                                    opacity: occupied ? 1 : 0.65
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
                        implicitWidth: Math.max(22, root.cell - 6)
                        implicitHeight: root.toolHeight
                        padding: 0
                        focusPolicy: Qt.TabFocus
                        hoverEnabled: true
                        onClicked: root.dimInactiveVoicesToggled()
                        Accessible.role: Accessible.CheckBox
                        Accessible.name: qsTr("Show all voices")
                        Accessible.checked: on

                        background: Rectangle {
                            radius: Theme.radiusSmall
                            color: allVoicesBtn.pressed ? Theme.nightPressed
                                   : allVoicesBtn.on ? Qt.alpha(Theme.lilac, 0.16)
                                   : allVoicesBtn.hovered ? Theme.nightHover : "transparent"
                            border.width: allVoicesBtn.visualFocus ? 2 : allVoicesBtn.on ? 1 : 0
                            border.color: allVoicesBtn.visualFocus ? Theme.lilac
                                                                  : Qt.alpha(Theme.lilac, 0.5)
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

                    AbstractButton {
                        id: voiceActionsBtn
                        HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

                        objectName: "voiceActionsBtn"
                        implicitWidth: 18
                        implicitHeight: root.toolHeight
                        padding: 0
                        focusPolicy: Qt.TabFocus
                        hoverEnabled: true
                        onClicked: voiceMenu.popup(voiceStrip, 0, voiceStrip.height + 6)

                        background: Rectangle {
                            radius: Theme.radiusSmall
                            color: parent.pressed ? Theme.nightPressed
                                   : parent.hovered ? Theme.nightHover : "transparent"
                            border.width: parent.visualFocus ? 2 : 0
                            border.color: Theme.lilac
                        }

                        contentItem: Icon {
                            anchors.centerIn: parent
                            width: 10
                            height: 10
                            lineWidth: 1.8
                            path: Icons.chevronDown
                            color: Theme.pearlSoft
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
                        color: voiceControl.voice > 1 ? voiceCompactBtn.hue : Theme.pearlSoft
                    }
                }

                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: voiceMenu.popup(voiceCompactBtn, 0, voiceCompactBtn.height + 6)
                }
            }

            AppMenu {
                id: voiceMenu
                previewIcon: Icons.notation
                previewTitle: qsTr("Voice %1").arg(voiceControl.voice)
                previewDetail: qsTr("Measure %1").arg(root.document.caretMeasure + 1)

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
                    previewTitle: qsTr("Voices 1 ↔ 2")
                    enabled: (voiceControl.occupied & 3) !== 0
                    onTriggered: root.document.swapVoices(1, 2)
                }
                AppMenu {
                    title: qsTr("Move voice %1 to").arg(voiceControl.voice)
                    enabled: voiceControl.hasOccupiedInCurrent
                    previewTitle: voiceMenu.previewTitle
                    previewDetail: voiceMenu.previewDetail
                    previewIcon: Icons.notation

                    MoveVoiceItem { targetVoice: 1 }
                    MoveVoiceItem { targetVoice: 2 }
                    MoveVoiceItem { targetVoice: 3 }
                    MoveVoiceItem { targetVoice: 4 }
                }
                AppMenuItem {
                    command: "edit.clearVoice"
                    text: qsTr("Clear voice %1").arg(voiceControl.voice)
                    previewTitle: qsTr("Voice %1 → Empty").arg(voiceControl.voice)
                    previewIcon: Icons.trash
                    enabled: voiceControl.hasOccupiedInCurrent
                    onTriggered: root.document.clearCaretVoice()
                }
                AppMenuSeparator {}
                AppMenuItem {
                    command: "view.allVoices"
                    text: qsTr("Show all voices")
                    chosen: !root.dimInactiveVoices
                    previewTitle: chosen ? qsTr("Dim inactive voices") : text
                    previewIcon: chosen ? Icons.eyeOff : Icons.eye
                    onTriggered: root.dimInactiveVoicesToggled()
                }
            }
        }

        EntryGroup {
            id: edits
            height: root.toolHeight
            x: root.groupX(3)
            visible: !root.hidden.includes(3)
            groupIndex: 3
            Accessible.name: root.names[3]
            order: root.arrangements[3]
            onReordered: (id, items) => root.rearrange(id, items)
            anchors.verticalCenter: parent.verticalCenter

            Chip {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.editor.caretOnDrums
                onNight: true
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
                anchors.verticalCenter: parent.verticalCenter
                onNight: true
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

        EntryGroup {
            id: annotations
            height: root.toolHeight
            x: root.groupX(4)
            visible: !root.hidden.includes(4)
            groupIndex: 4
            Accessible.name: root.names[4]
            order: root.arrangements[4]
            onReordered: (id, items) => root.rearrange(id, items)
            anchors.verticalCenter: parent.verticalCenter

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
            Tool {
                id: dynamicTool
                objectName: "dynamicTool"
                implicitWidth: root.cell + 6
                tip: qsTr("Dynamics")
                lit: picker.visible
                onClicked: picker.open()
                contentItem: Label {
                    text: root.editor.dynamicName(root.editor.voiceDynamic)
                    color: picker.visible ? Theme.lilac : root.ink
                    font.pixelSize: Theme.fontTitle + 1
                    font.weight: Font.Bold
                    font.italic: true
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                DynamicPicker {
                    id: picker
                    objectName: "entryDynamics"
                    x: (dynamicTool.width - width) / 2
                    y: dynamicTool.height + 6
                    editor: root.editor
                    voice: root.document.caretVoice
                }
            }
            IconTool {
                tip: qsTr("Measure: signatures, insert, delete")
                keys: KeyMap.labels["edit.measure"] ?? ""
                path: Icons.measure
                onClicked: root.measureRequested()
            }
        }
    }

    IconButton {
        id: settings

        objectName: "entryOptions"
        x: root.groupX(-1)
        anchors.verticalCenter: parent.verticalCenter
        nightBar: true
        iconPath: Icons.more
        tip: qsTr("Customize entry tools")
        onClicked: options.open()
    }
}
