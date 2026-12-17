// SPDX-License-Identifier: AGPL-3.0-or-later
// The writing tools palette, docked at the left of the score: three switchable
// groups (Entry, Expression, Measure and structure), a compact frequent-actions
// bar that stays visible, and collapsible sections that summarise active state
// when folded. A tile is lit while the caret has what it sets, and tiles with
// shortcuts show them in their corners or tooltips. It never takes the keyboard
// from the score unless navigated to with Tab, and never covers it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    required property ScoreDocument document
    // What is at the document's caret, read and edited.
    required property CaretEditor editor

    /// Whether the palette shows; the window slides it in and out.
    property bool opened: true
    /// Whether a click on a staff of notation puts a note (ADR-0200).
    property bool notesByClick: false
    /// Whether inactive voices are dimmed on the score and piano roll.
    property bool dimInactiveVoices: true
    /// The writing group currently highlighted in the switcher ("entry",
    /// "expression", or "measure").
    property string activeGroup: "expression"
    /// Its width while it shows: six tiles and their margins.
    readonly property real fullWidth: 236
    /// A tile is as wide as a tool and a little lower, so that the groups a
    /// player uses most show without scrolling.
    readonly property real tileHeight: 30

    /// Whether its groups have been made: once it has shown.
    property bool made: false

    signal notesByClickRequested
    signal dimInactiveVoicesToggled
    signal measureRequested
    signal chordRequested
    signal textRequested
    signal lyricsRequested

    onVisibleChanged: {
        if (visible)
            made = true;
    }
    Component.onCompleted: made = visible

    function open() {
        opened = true;
    }
    function close() {
        opened = false;
    }
    function switchToGroup(name: string) {
        activeGroup = name;
        if (panelLoader.status === Loader.Ready && panelLoader.item)
            panelLoader.item.switchToGroup(name);
    }

    // A bend or dive amount as printed: quarter steps as fraction characters,
    // drawn at the size of the digits beside them ("1 1/2" becomes a 1 and a
    // half sign, which the font's fraction feature would shrink along with
    // them), and a minus sign for a dive.
    function amountText(text) {
        return text.replace(/ ?1\/4/g, "¼").replace(/ ?1\/2/g, "½")
                   .replace(/ ?3\/4/g, "¾").replace(/^-/, "−");
    }

    // Note values from the music font's metronome marks, longest first.
    readonly property var noteValues: [
        { value: 1, symbol: "", shortName: qsTr("Whole"), tip: qsTranslate("EntryBar", "Whole note") },
        { value: 2, symbol: "", shortName: qsTr("Half"), tip: qsTranslate("EntryBar", "Half note") },
        { value: 4, symbol: "", shortName: qsTr("Quarter"), tip: qsTranslate("EntryBar", "Quarter note") },
        { value: 8, symbol: "", shortName: qsTr("Eighth"), tip: qsTranslate("EntryBar", "Eighth note") },
        { value: 16, symbol: "", shortName: qsTr("16th"), tip: qsTranslate("EntryBar", "16th note") },
        { value: 32, symbol: "", shortName: qsTr("32nd"), tip: qsTranslate("EntryBar", "32nd note") },
        { value: 64, symbol: "", shortName: qsTr("64th"), tip: qsTranslate("EntryBar", "64th note") }
    ]

    // The keyed effects, in the order of core::NoteEffect: each drawn as the
    // score writes it, lettered as it does, or its sign in the music font.
    readonly property var keyed: [
        { path: Icons.tie },
        { label: "H/P" },
        { path: Icons.slide },
        { path: Icons.bend },
        { path: Icons.vibrato },
        { label: "P.M." },
        { path: Icons.deadNote },
        { path: Icons.letRing },
        { path: Icons.harmonic },
        { path: Icons.ghostNote },
        { symbol: "\uE4A0", size: 36 },
        { symbol: "\uE4A2", size: 64 },
        { symbol: "\uE4A4", size: 36 },
        { symbol: "\uE4A6", size: 48 }
    ]

    readonly property bool hasCaret: document.caretPage >= 0

    // Live summaries shown when a group is folded.
    readonly property string entrySummary: {
        const parts = [];
        const val = noteValues.find(entry => entry.value === document.inputValue);
        if (val)
            parts.push(val.shortName);
        if (document.inputDotted)
            parts.push(qsTr("Dotted"));
        if (document.inputTuplet > 0)
            parts.push(qsTr("%1-tuplet").arg(document.inputTuplet));
        parts.push(qsTr("V%1").arg(document.caretVoice));
        if ((editor.caretEffects & 1) !== 0)
            parts.push(editor.effectName(0));
        if (editor.caretChord.length > 0)
            parts.push(editor.caretChord);
        if (notesByClick)
            parts.push(qsTr("Write"));
        return parts.join(" · ");
    }
    readonly property bool entryMarked: document.inputDotted || document.inputTuplet > 0
                                        || document.caretVoice > 1 || (editor.caretEffects & 1) !== 0
                                        || editor.caretChord.length > 0 || notesByClick

    readonly property string harmonicSummary: editor.caretHarmonic > 0
                                            ? editor.harmonicName(editor.caretHarmonic) : ""
    readonly property string phrasingSummary: {
        const parts = [];
        if (editor.caretSlur)
            parts.push(qsTr("Slur"));
        if (editor.caretGraceNotes > 0)
            parts.push(qsTr("Grace note"));
        const fermataNames = ["", qsTr("Short fermata"), qsTr("Fermata"), qsTr("Long fermata")];
        if (editor.caretFermata > 0 && editor.caretFermata < fermataNames.length)
            parts.push(fermataNames[editor.caretFermata]);
        const ottavaNames = ["", "8va", "8vb", "15ma", "15mb"];
        if (editor.caretOttava > 0 && editor.caretOttava < ottavaNames.length)
            parts.push(ottavaNames[editor.caretOttava]);
        if (editor.caretPedal !== 0)
            parts.push(qsTr("Pedal"));
        if (editor.caretBreath === 1)
            parts.push(qsTr("Breath mark"));
        else if (editor.caretBreath === 2)
            parts.push(qsTr("Caesura"));
        return parts.join(" · ");
    }
    readonly property string whammySummary: editor.caretWhammyForm > 0 && editor.caretWhammyCents < 0
                                          ? editor.whammyName(editor.caretWhammyForm, editor.caretWhammyCents)
                                          : ""
    readonly property string expressionSummary: {
        if (!hasCaret)
            return "";
        const parts = [];
        const effects = editor.caretEffects;
        for (let i = 1; i < editor.effectCount; ++i) {
            if ((effects & (1 << i)) === 0)
                continue;
            if (i === 2 && editor.caretSlideOut > 0)
                parts.push(editor.slideOutName(editor.caretSlideOut));
            else if (i === 3 && editor.caretBendForm > 0)
                parts.push(editor.bendName(editor.caretBendForm, editor.caretBendCents));
            else if (i === 4 && editor.caretVibrato === 2)
                parts.push(qsTr("Wide vibrato"));
            else if (i === 8 && editor.caretHarmonic > 0)
                parts.push(editor.harmonicName(editor.caretHarmonic));
            else if (i === 10 && editor.caretAccent === 2)
                parts.push(qsTr("Marcato"));
            else
                parts.push(editor.effectName(i));
        }
        if (editor.caretSlideIn > 0)
            parts.push(editor.slideInName(editor.caretSlideIn));
        if (editor.caretTrill !== 0)
            parts.push(qsTr("Trill"));
        const ornamentNames = ["", qsTr("Mordent"), qsTr("Upper mordent"), qsTr("Turn"), qsTr("Inverted turn")];
        if (editor.caretOrnament > 0 && editor.caretOrnament < ornamentNames.length)
            parts.push(ornamentNames[editor.caretOrnament]);
        if (editor.caretHairpin === 1)
            parts.push(qsTr("Crescendo"));
        else if (editor.caretHairpin === 2)
            parts.push(qsTr("Diminuendo"));
        if (phrasingSummary.length > 0)
            parts.push(phrasingSummary);
        if (editor.caretStrum === 1)
            parts.push(editor.caretFretted ? qsTr("Strum down") : qsTr("Roll upwards"));
        else if (editor.caretStrum === 2)
            parts.push(editor.caretFretted ? qsTr("Strum up") : qsTr("Roll downwards"));
        if (editor.caretPickStroke === 1)
            parts.push(qsTr("Down stroke"));
        else if (editor.caretPickStroke === 2)
            parts.push(qsTr("Up stroke"));
        if (editor.caretTremolo > 0)
            parts.push(qsTr("Tremolo 1/%1").arg(editor.caretTremolo));
        if (editor.caretWah === 1)
            parts.push(qsTr("Wah open"));
        else if (editor.caretWah === 2)
            parts.push(qsTr("Wah closed"));
        if (editor.caretBassTechnique > 0)
            parts.push(editor.bassTechniqueName(editor.caretBassTechnique));
        if (whammySummary.length > 0)
            parts.push(whammySummary);
        parts.push(editor.dynamicName(editor.caretDynamic));
        return parts.join(" · ");
    }
    readonly property bool expressionMarked: (editor.caretEffects & ~1) !== 0
                                             || editor.caretBendForm > 0 || editor.caretSlideIn > 0
                                             || editor.caretSlideOut > 0 || editor.caretHarmonic > 0
                                             || editor.caretVibrato > 0 || editor.caretAccent > 0
                                             || editor.caretTrill !== 0 || editor.caretOrnament > 0
                                             || editor.caretFingering !== 0 || editor.caretPluck !== 0
                                             || editor.caretHairpin > 0 || editor.caretSlur
                                             || editor.caretGraceNotes > 0 || editor.caretFermata !== 0
                                             || editor.caretOttava !== 0 || editor.caretPedal !== 0
                                             || editor.caretBreath !== 0 || editor.caretStrum !== 0
                                             || editor.caretPickStroke !== 0 || editor.caretTremolo !== 0
                                             || editor.caretWah !== 0 || editor.caretBassTechnique !== 0
                                             || (editor.caretWhammyForm > 0 && editor.caretWhammyCents < 0)

    readonly property string measureSummary: {
        if (!hasCaret)
            return "";
        const parts = [qsTr("M%1").arg(document.caretMeasure + 1),
                       document.caretTimeNumerator + "/" + document.caretTimeDenominator];
        if (document.caretKeyName.length > 0)
            parts.push(document.caretKeyName);
        parts.push(qsTr("%1 bpm").arg(document.caretTempo.bpm ?? 120));
        if (document.caretSection.length > 0)
            parts.push(document.caretSection);
        const repeats = document.caretRepeats;
        if (repeats.start === true)
            parts.push("|:");
        if ((repeats.times ?? 0) >= 2)
            parts.push(":| ×" + repeats.times);
        if (repeats.doubleBar === true)
            parts.push("||");
        if (editor.caretRepeat > 0)
            parts.push(editor.caretRepeat + "×");
        if (document.caretMeasure > 0 && document.caretBreak !== ScoreDocument.Auto) {
            if (document.caretBreak === ScoreDocument.System)
                parts.push(qsTr("System break"));
            else if (document.caretBreak === ScoreDocument.Page)
                parts.push(qsTr("Page break"));
            else if (document.caretBreak === ScoreDocument.Keep)
                parts.push(qsTr("Keep"));
        }
        return parts.join(" · ");
    }
    readonly property bool measureMarked: (document.caretRepeats.start === true)
                                          || ((document.caretRepeats.times ?? 0) >= 2)
                                          || (document.caretRepeats.doubleBar === true)
                                          || (editor.caretRepeat > 0)
                                          || (document.caretSection.length > 0)
                                          || (document.caretMeasure > 0
                                              && document.caretBreak !== ScoreDocument.Auto)

    color: Theme.bar
    clip: true

    // A tile of the palette: lit in the accent while the caret has it.
    component Tile: AbstractButton {
        id: tile

        HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

        property bool active: false
        property string tip
        property string keys: ""
        readonly property color ink: active ? Theme.accentInk : Theme.ink

        implicitWidth: Theme.tool
        implicitHeight: root.tileHeight
        // Tab reaches it (ADR-0235); a click leaves the keyboard with the score.
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        opacity: enabled ? 1.0 : 0.38
        Accessible.role: Accessible.CheckBox
        Accessible.name: tip
        Accessible.checked: active
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()

        background: Rectangle {
            radius: Theme.radiusSmall
            color: tile.pressed ? Theme.pressed : tile.active ? Theme.accentWash
                                                               : tile.hovered ? Theme.hover : "transparent"
            border.width: tile.visualFocus ? 2 : tile.active ? 1 : 0
            border.color: tile.visualFocus ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.4)
        }

        ToolTip.visible: hovered && tip.length > 0
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: keys.length > 0 ? KeyMap.tip(tip, keys) : tip
    }

    // A tile drawn as a line icon.
    component IconTile: Tile {
        id: iconTile

        property string path

        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                path: iconTile.path
                color: iconTile.ink
            }
        }
    }

    // A tile lettered as the score letters it; clamped to its row width so
    // narrow views never clip horizontally.
    component LabelTile: Tile {
        id: labelTile

        property string label
        property bool bold: true

        implicitWidth: Math.min(parent ? parent.width : 1000,
                                Math.max(Theme.tool, Math.ceil(letters.implicitWidth) + 14))

        contentItem: Label {
            id: letters

            text: labelTile.label
            textFormat: Text.PlainText
            font.pixelSize: labelTile.bold ? Theme.fontCaption : Theme.fontSmall
            font.weight: labelTile.bold ? Font.Bold : Font.Normal
            color: labelTile.ink
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    // A tile showing a glyph of the music font.
    component SymbolTile: Tile {
        id: symbolTile

        property string symbol
        property real size: 24
        property string badge: ""

        contentItem: Item {
            MusicSymbol {
                anchors.centerIn: parent
                symbol: symbolTile.symbol
                size: symbolTile.size
                color: symbolTile.ink
            }
            Label {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.rightMargin: 3
                visible: symbolTile.badge.length > 0
                text: symbolTile.badge
                font.pixelSize: 10
                font.weight: Font.Bold
                color: symbolTile.ink
            }
        }
    }

    // A row of tiles that wraps.
    component Tiles: Flow {
        width: parent ? parent.width : 0
        spacing: 4
    }

    // A hairline between two kinds of tile in a row.
    component Gap: Item {
        width: 5
        height: root.tileHeight

        Rectangle {
            anchors.centerIn: parent
            width: 1
            height: 18
            color: Theme.line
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

    component VoiceItem: AppMenuItem {
        required property int voice

        keys: KeyNames.native("Alt+" + voice)
        text: qsTr("Voice %1").arg(voice)
        chosen: root.document.caretVoice === voice
        onTriggered: root.document.setCaretVoice(voice)
    }

    // A tab in the three-group switcher at the top of the palette.
    component GroupTab: AbstractButton {
        id: groupTab

        HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

        required property string groupId
        required property string fullTitle
        property Item previousTab: null
        property Item nextTab: null
        readonly property bool active: root.activeGroup === groupId

        height: 26
        padding: 4
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.PageTab
        Accessible.name: fullTitle
        Accessible.selected: active
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
        Keys.onLeftPressed: event => {
            if (previousTab) {
                previousTab.forceActiveFocus(Qt.TabFocusReason);
                previousTab.clicked();
                event.accepted = true;
            }
        }
        Keys.onRightPressed: event => {
            if (nextTab) {
                nextTab.forceActiveFocus(Qt.TabFocusReason);
                nextTab.clicked();
                event.accepted = true;
            }
        }

        background: Rectangle {
            radius: Theme.radiusSmall - 1
            color: groupTab.active ? Theme.accentWash
                                   : groupTab.hovered ? Theme.hover : "transparent"
            border.width: groupTab.visualFocus ? 2 : groupTab.active ? 1 : 0
            border.color: groupTab.visualFocus ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.45)
        }

        contentItem: Label {
            text: groupTab.text
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontSmall
            font.weight: groupTab.active ? Font.DemiBold : Font.Normal
            color: groupTab.active ? Theme.accentInk : Theme.ink
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: fullTitle
    }

    // A named group that folds: its heading hides or shows its rows and
    // summarises active state when folded.
    component Group: Column {
        id: group

        property string title
        property string summary: ""
        property bool open: true
        property bool divided: true
        property bool marked: false
        property bool primary: false
        property string headerObjectName: ""
        property string summaryObjectName: ""
        default property alias rows: body.data

        signal openedByUser

        width: parent ? parent.width : 0
        spacing: group.primary ? 4 : 2

        Rectangle {
            width: parent.width
            height: 1
            visible: group.divided
            color: Theme.line
        }

        AbstractButton {
            id: heading

            HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

            objectName: group.headerObjectName
            width: parent.width
            height: Math.max(group.primary ? 28 : 24, headText.implicitHeight + (group.primary ? 8 : 4))
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            Accessible.role: Accessible.Button
            Accessible.name: group.title
            Accessible.description: group.open ? "" : group.summary
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            onClicked: {
                group.open = !group.open;
                if (group.open)
                    group.openedByUser();
            }

            background: Rectangle {
                radius: Theme.radiusSmall
                color: heading.hovered ? Theme.hover : "transparent"
                border.width: heading.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }

            contentItem: Item {
                Column {
                    id: headText

                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.leftMargin: group.primary ? 2 : 0
                    width: parent.width - (dot.visible ? 30 : 18) - (group.primary ? 2 : 0)
                    spacing: 1

                    Label {
                        width: parent.width
                        text: group.title
                        textFormat: Text.PlainText
                        font.pixelSize: group.primary ? Theme.fontBody : Theme.fontSmall
                        font.weight: group.primary ? Font.Bold : Font.DemiBold
                        color: group.primary ? Theme.ink
                                             : (heading.hovered ? Theme.ink : Theme.inkSoft)
                        elide: Text.ElideRight
                    }

                    Label {
                        objectName: group.summaryObjectName
                        width: parent.width
                        visible: !group.open && group.summary.length > 0
                        text: group.summary
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        elide: Text.ElideRight
                    }
                }
                Rectangle {
                    id: dot

                    anchors.right: chevron.left
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    width: 6
                    height: 6
                    radius: 3
                    color: Theme.accent
                    visible: !group.open && group.marked
                }
                Icon {
                    id: chevron

                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14
                    height: 14
                    path: group.open ? Icons.chevronDown : Icons.chevronRight
                    color: heading.hovered || group.primary ? Theme.ink : Theme.inkSoft
                }
            }

            ToolTip.visible: hovered && !group.open && group.summary.length > 0
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: group.summary
        }

        Column {
            id: body

            width: parent.width
            visible: group.open
            spacing: group.primary ? 6 : 4
        }
    }

    // A bend form (ADR-0055), numbered as core::BendForm: on the caret's notes
    // at the bend's amount, or off again when they have it.
    component BendForm: IconTile {
        required property int form

        active: root.editor.caretBendForm === form
        Accessible.role: Accessible.RadioButton
        onClicked: root.editor.chooseBendForm(form)
    }

    // How far a bend goes: the caret's bend, or a bend up if it has none.
    component BendAmount: LabelTile {
        required property int cents

        bold: false
        label: root.amountText(root.editor.bendAmount(cents))
        tip: root.editor.bendAmount(cents)
        active: root.editor.caretBendForm > 0 && root.editor.caretBendCents === cents
        Accessible.role: Accessible.RadioButton
        onClicked: root.editor.chooseBendAmount(cents)
    }

    // A whammy-bar form (ADR-0060), numbered as core::BendForm and drawn going
    // down: on the caret's beat at the dive's depth, or off when it has it.
    component WhammyForm: IconTile {
        required property int form

        readonly property bool diving: root.editor.caretWhammyCents < 0

        active: diving && root.editor.caretWhammyForm === form
        tip: root.editor.whammyName(form, diving ? root.editor.caretWhammyCents
                                           : root.editor.whammyCents)
        Accessible.role: Accessible.RadioButton
        onClicked: root.editor.chooseWhammyForm(form)
    }

    // How deep a dive goes: the caret's whammy bar, or a dive if it has none.
    component WhammyAmount: LabelTile {
        required property int cents

        readonly property int form: root.editor.caretWhammyForm

        bold: false
        label: root.amountText(root.editor.whammyAmount(cents))
        tip: root.editor.whammyAmount(cents)
        active: form > 0 && form < 5 && root.editor.caretWhammyCents === cents
        Accessible.role: Accessible.RadioButton
        onClicked: root.editor.chooseWhammyAmount(cents)
    }

    // A dynamic (ADR-0047), numbered as core::Dynamic and written as the score
    // writes it: lit while it is the caret's; a click sets it from the caret's
    // notes to the next change.
    component DynamicKind: SymbolTile {
        required property int dynamic

        size: 24
        active: root.editor.caretDynamic === dynamic
        tip: root.editor.dynamicName(dynamic)
        Accessible.role: Accessible.RadioButton
        onClicked: root.editor.setDynamic(dynamic)
    }

    // The groups are made when the palette first shows: a window without a
    // score has no use for a hundred tiles.
    Loader {
        id: panelLoader

        anchors.fill: parent
        anchors.rightMargin: 1
        active: root.made

        sourceComponent: Item {
            id: panelBody

            function switchToGroup(name: string) {
                root.activeGroup = name;
                entryGroup.open = (name === "entry");
                expressionGroup.open = (name === "expression");
                measureGroup.open = (name === "measure");
                flick.contentY = 0;
            }

            Column {
                id: topHeader

                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.topMargin: 8
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 6

                // Easy three-group switcher, always visible at the top.
                Rectangle {
                    id: groupSwitcher

                    objectName: "writingGroupSwitcher"
                    width: parent.width
                    height: 30
                    radius: Theme.radiusSmall
                    color: Theme.hover
                    border.width: 1
                    border.color: Theme.line

                    Row {
                        anchors.fill: parent
                        anchors.margins: 2
                        spacing: 2

                        readonly property real tabWidth: Math.max(24, (width - 4) / 3)

                        GroupTab {
                            id: entryGroupTab

                            objectName: "entryGroupTab"
                            groupId: "entry"
                            width: parent.tabWidth
                            text: qsTr("Entry")
                            fullTitle: qsTr("Entry")
                            previousTab: measureGroupTab
                            nextTab: expressionGroupTab
                            onClicked: panelBody.switchToGroup("entry")
                        }
                        GroupTab {
                            id: expressionGroupTab

                            objectName: "expressionGroupTab"
                            groupId: "expression"
                            width: parent.tabWidth
                            text: qsTr("Expression")
                            fullTitle: qsTr("Expression")
                            previousTab: entryGroupTab
                            nextTab: measureGroupTab
                            onClicked: panelBody.switchToGroup("expression")
                        }
                        GroupTab {
                            id: measureGroupTab

                            objectName: "measureGroupTab"
                            groupId: "measure"
                            width: parent.tabWidth
                            text: qsTr("Measure")
                            fullTitle: qsTr("Measure and structure")
                            previousTab: expressionGroupTab
                            nextTab: entryGroupTab
                            onClicked: panelBody.switchToGroup("measure")
                        }
                    }
                }

                // Frequent actions kept visible regardless of which group is folded.
                Flow {
                    id: frequentRow

                    objectName: "frequentActionsRow"
                    width: parent.width
                    spacing: 4
                    enabled: root.hasCaret
                    opacity: enabled ? 1.0 : 0.38

                    IconTile {
                        objectName: "frequentNotesByClick"
                        path: Icons.notesByClick
                        active: root.notesByClick
                        tip: qsTranslate("EntryBar", "Notes by click: a click on a staff of notation puts a note there, with Shift it joins the chord")
                        keys: KeyMap.labels["edit.notesByClick"] ?? ""
                        onClicked: root.notesByClickRequested()
                    }
                    SymbolTile {
                        objectName: "frequentRest"
                        symbol: ""
                        size: 20
                        tip: qsTranslate("EntryBar", "Insert a rest")
                        keys: "R / " + KeyNames.native("Ins")
                        Accessible.role: Accessible.Button
                        onClicked: root.editor.insertRest()
                    }
                    SymbolTile {
                        objectName: "frequentDot"
                        symbol: ""
                        size: 28
                        active: root.document.inputDotted
                        tip: qsTr("Dotted")
                        keys: "."
                        onClicked: root.document.toggleDot()
                    }
                    IconTile {
                        objectName: "frequentTie"
                        path: Icons.tie
                        active: (root.editor.caretEffects & 1) !== 0
                        tip: root.editor.effectName(0)
                        keys: root.editor.effectKey(0)
                        onClicked: root.editor.toggleEffect(0)
                    }
                    IconTile {
                        objectName: "frequentChord"
                        path: Icons.chord
                        active: root.editor.caretChord.length > 0
                        tip: qsTranslate("EntryBar", "Chord symbol")
                        keys: KeyMap.labels["edit.chord"] ?? ""
                        onClicked: root.chordRequested()
                    }
                    IconTile {
                        objectName: "frequentMeasure"
                        path: Icons.measure
                        tip: qsTranslate("EntryBar", "Measure: signatures, insert, delete")
                        keys: KeyMap.labels["edit.measure"] ?? ""
                        Accessible.role: Accessible.Button
                        onClicked: root.measureRequested()
                    }
                }

                Rectangle {
                    width: parent.width
                    height: 1
                    color: Theme.line
                }
            }

            Flickable {
                id: flick

                anchors.top: topHeader.bottom
                anchors.topMargin: 4
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                contentWidth: width
                contentHeight: groupsFrame.implicitHeight + 20
                boundsBehavior: Flickable.StopAtBounds
                clip: true

                ScrollBar.vertical: Scroll {}

                Column {
                    id: groupsFrame

                    x: 12
                    y: 4
                    width: Math.max(120, flick.width - 24)
                    spacing: 8

                    Label {
                        width: parent.width
                        visible: !root.hasCaret
                        text: qsTr("Click a measure in the score to place the caret.")
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }

                    Column {
                        id: groups

                        width: parent.width
                        spacing: 8
                        // Tools for the caret: dimmed while there is none.
                        enabled: root.hasCaret
                        opacity: enabled ? 1.0 : 0.38

                        // ---- 1. Entry ----------------------------------------------------
                        Group {
                            id: entryGroup

                            objectName: "entryGroup"
                            headerObjectName: "entryGroupHeader"
                            summaryObjectName: "entryGroupSummary"
                            primary: true
                            divided: false
                            title: qsTr("Entry")
                            summary: root.entrySummary
                            marked: root.entryMarked
                            onOpenedByUser: root.activeGroup = "entry"

                            // Note values (Whole .. 64th).
                            Tiles {
                                Repeater {
                                    model: root.noteValues

                                    delegate: SymbolTile {
                                        required property var modelData

                                        objectName: "entryValue" + modelData.value
                                        symbol: modelData.symbol
                                        size: 22
                                        active: root.document.inputValue === modelData.value
                                        tip: qsTranslate("EntryBar", "%1 (+ longer, - shorter)").arg(modelData.tip)
                                        Accessible.role: Accessible.RadioButton
                                        onClicked: root.document.setInputValue(modelData.value)
                                    }
                                }
                            }

                            // Rest, dot, tuplet, delete.
                            Tiles {
                                SymbolTile {
                                    objectName: "entryRestTile"
                                    symbol: ""
                                    size: 20
                                    tip: qsTranslate("EntryBar", "Insert a rest")
                                    keys: "R / " + KeyNames.native("Ins")
                                    Accessible.role: Accessible.Button
                                    onClicked: root.editor.insertRest()
                                }
                                SymbolTile {
                                    objectName: "entryDotTile"
                                    symbol: ""
                                    size: 28
                                    active: root.document.inputDotted
                                    tip: qsTr("Dotted")
                                    keys: "."
                                    onClicked: root.document.toggleDot()
                                }
                                Tile {
                                    id: tupletTile

                                    readonly property bool on: root.document.inputTuplet > 0

                                    objectName: "entryTupletTile"
                                    active: on
                                    tip: qsTr("Triplet")
                                    keys: KeyNames.native("Ctrl+3")
                                    onClicked: root.document.setInputTuplet(on ? 0 : 3)

                                    contentItem: Item {
                                        TupletSymbol {
                                            anchors.centerIn: parent
                                            width: 22
                                            height: width
                                            number: tupletTile.on ? root.document.inputTuplet : 3
                                            ink: tupletTile.ink
                                        }
                                    }
                                }
                                IconTile {
                                    id: tupletMenuBtn

                                    objectName: "entryTupletMenuBtn"
                                    implicitWidth: 20
                                    path: Icons.chevronDown
                                    tip: qsTr("Other tuplets (%1 to %2)")
                                         .arg(KeyNames.native("Ctrl+2")).arg(KeyNames.native("Ctrl+9"))
                                    Accessible.role: Accessible.Button
                                    onClicked: tupletMenu.popup(tupletTile, 0, tupletTile.height + 6)

                                    AppMenu {
                                        id: tupletMenu

                                        TupletItem {
                                            actual: 2
                                            text: qsTranslate("EntryBar", "Duplet (2 in the time of 3)")
                                        }
                                        TupletItem {
                                            actual: 3
                                            text: qsTranslate("EntryBar", "Triplet (3 in the time of 2)")
                                        }
                                        TupletItem {
                                            actual: 4
                                            text: qsTranslate("EntryBar", "Quadruplet (4 in the time of 3)")
                                        }
                                        TupletItem {
                                            actual: 5
                                            text: qsTranslate("EntryBar", "Quintuplet (5 in the time of 4)")
                                        }
                                        TupletItem {
                                            actual: 6
                                            text: qsTranslate("EntryBar", "Sextuplet (6 in the time of 4)")
                                        }
                                        TupletItem {
                                            actual: 7
                                            text: qsTranslate("EntryBar", "Septuplet (7 in the time of 4)")
                                        }
                                        TupletItem {
                                            actual: 9
                                            text: qsTranslate("EntryBar", "Nonuplet (9 in the time of 8)")
                                        }
                                        AppMenuSeparator {}
                                        AppMenuItem {
                                            text: qsTranslate("EntryBar", "No tuplet")
                                            enabled: tupletTile.on
                                            onTriggered: root.document.setInputTuplet(0)
                                        }
                                    }
                                }
                                IconTile {
                                    objectName: "entryDeleteTile"
                                    path: Icons.trash
                                    tip: qsTranslate("EntryBar", "Delete the note (%1); the beat with %2")
                                         .arg(KeyNames.native("Del")).arg(KeyNames.native("Ctrl+Del"))
                                    Accessible.role: Accessible.Button
                                    onClicked: root.editor.deleteAtCaret()
                                }
                            }

                            // Voices 1 to 4, show all voices, voice actions.
                            Tiles {
                                Repeater {
                                    model: 4

                                    delegate: Tile {
                                        id: voiceTile

                                        required property int index

                                        readonly property int voiceNum: index + 1
                                        readonly property bool occupied: (root.document.caretOccupiedVoices & (1 << index)) !== 0
                                        readonly property color hue: Theme.voiceHue(voiceNum, false)

                                        objectName: "paletteVoiceBtn" + voiceNum
                                        implicitWidth: 26
                                        active: root.document.caretVoice === voiceNum
                                        tip: qsTranslate("EntryBar", "Voice %1").arg(voiceNum)
                                        keys: KeyNames.native("Alt+" + voiceNum)
                                        Accessible.role: Accessible.RadioButton
                                        onClicked: root.document.setCaretVoice(voiceNum)

                                        background: Rectangle {
                                            radius: Theme.radiusSmall
                                            color: voiceTile.pressed ? Theme.pressed
                                                   : voiceTile.active ? Qt.alpha(voiceTile.hue, 0.22)
                                                   : voiceTile.hovered ? Theme.hover : "transparent"
                                            border.width: voiceTile.visualFocus ? 2 : voiceTile.active ? 1 : 0
                                            border.color: voiceTile.visualFocus ? Theme.accentInk : Qt.alpha(voiceTile.hue, 0.65)
                                        }

                                        contentItem: Item {
                                            Label {
                                                anchors.centerIn: parent
                                                anchors.verticalCenterOffset: -2
                                                text: voiceTile.voiceNum.toString()
                                                textFormat: Text.PlainText
                                                font.pixelSize: Theme.fontSmall
                                                font.weight: voiceTile.active ? Font.Bold : Font.Medium
                                                font.features: {"tnum": 1}
                                                color: voiceTile.active ? voiceTile.hue
                                                       : voiceTile.occupied ? Theme.ink : Theme.inkSoft
                                            }
                                            Rectangle {
                                                anchors.horizontalCenter: parent.horizontalCenter
                                                anchors.bottom: parent.bottom
                                                anchors.bottomMargin: 4
                                                width: 4
                                                height: 4
                                                radius: 2
                                                color: voiceTile.hue
                                                visible: voiceTile.occupied
                                            }
                                        }
                                    }
                                }
                                Tile {
                                    id: allVoicesTile

                                    objectName: "paletteAllVoicesBtn"
                                    implicitWidth: 26
                                    active: !root.dimInactiveVoices
                                    tip: active ? qsTranslate("EntryBar", "Showing all voices: click to dim the others")
                                                : qsTranslate("EntryBar", "Show all voices")
                                    keys: KeyMap.labels["view.allVoices"] ?? ""
                                    onClicked: root.dimInactiveVoicesToggled()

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
                                                    opacity: allVoicesTile.active ? 1.0 : 0.45
                                                }
                                            }
                                        }
                                    }
                                }
                                IconTile {
                                    id: voiceActionsTile

                                    objectName: "paletteVoiceActionsBtn"
                                    implicitWidth: 22
                                    path: Icons.chevronDown
                                    tip: qsTranslate("EntryBar", "Voice actions")
                                    Accessible.role: Accessible.Button
                                    onClicked: voiceMenu.popup(voiceActionsTile, 0, voiceActionsTile.height + 6)

                                    AppMenu {
                                        id: voiceMenu

                                        readonly property int voice: root.document.caretVoice
                                        readonly property int occupied: root.document.caretOccupiedVoices
                                        readonly property bool hasOccupiedInCurrent: (occupied & (1 << (voice - 1))) !== 0

                                        VoiceItem { voice: 1 }
                                        VoiceItem { voice: 2 }
                                        VoiceItem { voice: 3 }
                                        VoiceItem { voice: 4 }
                                        AppMenuSeparator {}
                                        AppMenuItem {
                                            command: "edit.swapVoices12"
                                            text: qsTranslate("EntryBar", "Swap voices 1 and 2")
                                            enabled: (voiceMenu.occupied & 3) !== 0
                                            onTriggered: root.document.swapVoices(1, 2)
                                        }
                                        AppMenu {
                                            title: qsTranslate("EntryBar", "Move voice %1 to").arg(voiceMenu.voice)
                                            enabled: voiceMenu.hasOccupiedInCurrent

                                            AppMenuItem {
                                                text: qsTranslate("EntryBar", "Voice 1")
                                                enabled: voiceMenu.voice !== 1
                                                onTriggered: root.document.moveCaretVoiceTo(1)
                                            }
                                            AppMenuItem {
                                                text: qsTranslate("EntryBar", "Voice 2")
                                                enabled: voiceMenu.voice !== 2
                                                onTriggered: root.document.moveCaretVoiceTo(2)
                                            }
                                            AppMenuItem {
                                                text: qsTranslate("EntryBar", "Voice 3")
                                                enabled: voiceMenu.voice !== 3
                                                onTriggered: root.document.moveCaretVoiceTo(3)
                                            }
                                            AppMenuItem {
                                                text: qsTranslate("EntryBar", "Voice 4")
                                                enabled: voiceMenu.voice !== 4
                                                onTriggered: root.document.moveCaretVoiceTo(4)
                                            }
                                        }
                                        AppMenuItem {
                                            command: "edit.clearVoice"
                                            text: qsTranslate("EntryBar", "Clear voice %1").arg(voiceMenu.voice)
                                            enabled: voiceMenu.hasOccupiedInCurrent
                                            onTriggered: root.document.clearCaretVoice()
                                        }
                                        AppMenuSeparator {}
                                        AppMenuItem {
                                            command: "view.allVoices"
                                            text: qsTranslate("EntryBar", "Show all voices")
                                            chosen: !root.dimInactiveVoices
                                            onTriggered: root.dimInactiveVoicesToggled()
                                        }
                                    }
                                }
                            }

                            // Chords, ties and accidentals (sharp / flat pitch shift).
                            Tiles {
                                IconTile {
                                    objectName: "entryChordTile"
                                    path: Icons.chord
                                    active: root.editor.caretChord.length > 0
                                    tip: qsTranslate("EntryBar", "Chord symbol")
                                    keys: KeyMap.labels["edit.chord"] ?? ""
                                    onClicked: root.chordRequested()
                                }
                                IconTile {
                                    objectName: "entryNotesByClickTile"
                                    path: Icons.notesByClick
                                    active: root.notesByClick
                                    tip: qsTranslate("EntryBar", "Notes by click: a click on a staff of notation puts a note there, with Shift it joins the chord")
                                    keys: KeyMap.labels["edit.notesByClick"] ?? ""
                                    onClicked: root.notesByClickRequested()
                                }
                                IconTile {
                                    objectName: "entryTieTile"
                                    path: Icons.tie
                                    active: (root.editor.caretEffects & 1) !== 0
                                    tip: qsTr("%1 (%2)").arg(root.editor.effectName(0)).arg(root.editor.effectKey(0))
                                    onClicked: root.editor.toggleEffect(0)
                                }
                                Gap {}
                                SymbolTile {
                                    objectName: "entrySharpTile"
                                    symbol: "\uE262"
                                    size: 20
                                    enabled: root.editor.caretPitched || root.document.hasSelection
                                    tip: qsTr("Raise a semitone (sharp)")
                                    keys: KeyNames.native("Alt+Up")
                                    Accessible.role: Accessible.Button
                                    onClicked: root.document.hasSelection
                                               ? root.document.transposeSelection(1)
                                               : root.editor.shiftPitch(1)
                                }
                                SymbolTile {
                                    objectName: "entryFlatTile"
                                    symbol: "\uE260"
                                    size: 20
                                    enabled: root.editor.caretPitched || root.document.hasSelection
                                    tip: qsTr("Lower a semitone (flat)")
                                    keys: KeyNames.native("Alt+Down")
                                    Accessible.role: Accessible.Button
                                    onClicked: root.document.hasSelection
                                               ? root.document.transposeSelection(-1)
                                               : root.editor.shiftPitch(-1)
                                }
                            }
                        }

                        // ---- 2. Expression -----------------------------------------------
                        Group {
                            id: expressionGroup

                            objectName: "expressionGroup"
                            headerObjectName: "expressionGroupHeader"
                            summaryObjectName: "expressionGroupSummary"
                            primary: true
                            title: qsTr("Expression")
                            summary: root.expressionSummary
                            marked: root.expressionMarked
                            onOpenedByUser: root.activeGroup = "expression"

                            Group {
                                divided: false
                                title: qsTr("Note effects")

                                Tiles {
                                    Repeater {
                                        model: root.editor.effectCount

                                        delegate: Tile {
                                            id: keyedTile

                                            required property int index
                                            readonly property var drawn: root.keyed[index]
                                            readonly property string key: root.editor.effectKey(index)

                                            // Techniques of strings show only on a fretted staff.
                                            visible: root.editor.caretFretted
                                                     || !root.editor.effectNeedsStrings(index)
                                            active: (root.editor.caretEffects & (1 << index)) !== 0
                                            tip: qsTr("%1 (%2)").arg(root.editor.effectName(index)).arg(key)
                                            onClicked: root.editor.toggleEffect(index)

                                            contentItem: Item {
                                                Icon {
                                                    anchors.centerIn: parent
                                                    visible: keyedTile.drawn.path !== undefined
                                                    path: keyedTile.drawn.path ?? ""
                                                    color: keyedTile.ink
                                                }
                                                Label {
                                                    anchors.centerIn: parent
                                                    anchors.verticalCenterOffset: 2
                                                    visible: keyedTile.drawn.label !== undefined
                                                    text: keyedTile.drawn.label ?? ""
                                                    font.pixelSize: 10
                                                    font.weight: Font.Bold
                                                    color: keyedTile.ink
                                                }
                                                MusicSymbol {
                                                    anchors.centerIn: parent
                                                    visible: keyedTile.drawn.symbol !== undefined
                                                    symbol: keyedTile.drawn.symbol ?? ""
                                                    size: keyedTile.drawn.size ?? 24
                                                    color: keyedTile.ink
                                                }
                                                // The key that does the same, when it is a letter: a comma or
                                                // a quote in a corner is a speck, and the tooltip names it.
                                                Label {
                                                    anchors.right: parent.right
                                                    anchors.top: parent.top
                                                    anchors.rightMargin: 3
                                                    visible: /^[A-Za-z0-9]$/.test(keyedTile.key)
                                                    text: keyedTile.key
                                                    font.pixelSize: 10
                                                    font.weight: Font.DemiBold
                                                    color: keyedTile.active ? Theme.accentInk : Theme.inkSoft
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            Group {
                                title: qsTr("Bend")
                                visible: root.editor.caretFretted
                                summary: root.editor.caretBendForm > 0
                                         ? root.editor.bendName(root.editor.caretBendForm, root.editor.caretBendCents)
                                         : ""
                                marked: root.editor.caretBendForm > 0

                                // The bend's form, then how far it goes.
                                Tiles {
                                    BendForm {
                                        form: 1
                                        tip: qsTr("Bend")
                                        path: Icons.bend
                                    }
                                    BendForm {
                                        form: 2
                                        tip: qsTr("Bend and release")
                                        path: Icons.bendRelease
                                    }
                                    BendForm {
                                        form: 3
                                        tip: qsTr("Pre-bend")
                                        path: Icons.prebend
                                    }
                                    BendForm {
                                        form: 4
                                        tip: qsTr("Pre-bend and release")
                                        path: Icons.prebendRelease
                                    }
                                }
                                Tiles {
                                    Repeater {
                                        model: [50, 100, 200, 300, 400]

                                        delegate: BendAmount {
                                            required property int modelData

                                            cents: modelData
                                        }
                                    }
                                }
                            }

                            Group {
                                title: qsTr("Slide")
                                visible: root.editor.caretFretted
                                summary: {
                                    const parts = [];
                                    if (root.editor.caretSlideIn > 0)
                                        parts.push(root.editor.slideInName(root.editor.caretSlideIn));
                                    if (root.editor.caretSlideOut > 0)
                                        parts.push(root.editor.slideOutName(root.editor.caretSlideOut));
                                    return parts.join(" · ");
                                }
                                marked: root.editor.caretSlideIn > 0 || root.editor.caretSlideOut > 0

                                // How the caret's notes slide in, then out (ADR-0058).
                                Tiles {
                                    IconTile {
                                        tip: root.editor.slideInName(1)
                                        path: Icons.slideInBelow
                                        active: root.editor.caretSlideIn === 1
                                        onClicked: root.editor.setSlideIn(active ? 0 : 1)
                                    }
                                    IconTile {
                                        tip: root.editor.slideInName(2)
                                        path: Icons.slideInAbove
                                        active: root.editor.caretSlideIn === 2
                                        onClicked: root.editor.setSlideIn(active ? 0 : 2)
                                    }
                                    IconTile {
                                        tip: root.editor.slideOutName(1)
                                        path: Icons.slide
                                        active: root.editor.caretSlideOut === 1
                                        onClicked: root.editor.setSlideOut(active ? 0 : 1)
                                    }
                                    IconTile {
                                        tip: root.editor.slideOutName(2)
                                        path: Icons.slideLegato
                                        active: root.editor.caretSlideOut === 2
                                        onClicked: root.editor.setSlideOut(active ? 0 : 2)
                                    }
                                    IconTile {
                                        tip: root.editor.slideOutName(3)
                                        path: Icons.slideOutDown
                                        active: root.editor.caretSlideOut === 3
                                        onClicked: root.editor.setSlideOut(active ? 0 : 3)
                                    }
                                    IconTile {
                                        tip: root.editor.slideOutName(4)
                                        path: Icons.slideOutUp
                                        active: root.editor.caretSlideOut === 4
                                        onClicked: root.editor.setSlideOut(active ? 0 : 4)
                                    }
                                }
                            }

                            Group {
                                title: qsTr("Harmonic")
                                open: false
                                visible: root.editor.caretFretted
                                summary: root.harmonicSummary
                                marked: root.editor.caretHarmonic !== 0

                                // The harmonic's kind, lettered as the score letters it.
                                Tiles {
                                    Repeater {
                                        model: ["N.H.", "A.H.", "P.H.", "T.H.", "S.H."]

                                        delegate: LabelTile {
                                            required property int index
                                            required property string modelData

                                            tip: root.editor.harmonicName(index + 1)
                                            label: modelData
                                            active: root.editor.caretHarmonic === index + 1
                                            onClicked: root.editor.setHarmonic(active ? 0 : index + 1)
                                        }
                                    }
                                }
                            }

                            Group {
                                title: qsTr("Vibrato, accent and ornaments")

                                // The vibrato's width, the accent's strength and the fingers.
                                Tiles {
                                    IconTile {
                                        tip: qsTr("Slight vibrato")
                                        path: Icons.vibrato
                                        active: root.editor.caretVibrato === 1
                                        onClicked: root.editor.setVibrato(active ? 0 : 1)
                                    }
                                    IconTile {
                                        tip: qsTr("Wide vibrato")
                                        path: Icons.vibratoWide
                                        active: root.editor.caretVibrato === 2
                                        onClicked: root.editor.setVibrato(active ? 0 : 2)
                                    }
                                    SymbolTile {
                                        tip: qsTr("Accent")
                                        symbol: "\uE4A0"
                                        size: 36
                                        active: root.editor.caretAccent === 1
                                        onClicked: root.editor.setAccent(active ? 0 : 1)
                                    }
                                    SymbolTile {
                                        tip: qsTr("Marcato")
                                        symbol: "\uE4AC"
                                        size: 36
                                        active: root.editor.caretAccent === 2
                                        onClicked: root.editor.setAccent(active ? 0 : 2)
                                    }
                                    // The finger that plays the caret's notes: each click the
                                    // next one, then none. On a fretted staff 1 is the index
                                    // and T the thumb, which comes last (ADR-0093).
                                    LabelTile {
                                        tip: qsTr("Fingering: again for the next finger")
                                        label: root.editor.caretFingeringLabel
                                        active: root.editor.caretFingering !== 0
                                        onClicked: root.editor.nextFingering()
                                    }
                                    // The finger that plucks them on a fretted staff: p, i, m,
                                    // a, c, then none.
                                    LabelTile {
                                        visible: root.editor.caretFretted
                                        tip: qsTr("Plucking finger: again for the next one")
                                        label: root.editor.caretPluckLabel
                                        active: root.editor.caretPluck !== 0
                                        onClicked: root.editor.nextPluck()
                                    }
                                }
                                Tiles {
                                    // To the next step of the key (ADR-0090).
                                    SymbolTile {
                                        tip: qsTr("Trill")
                                        symbol: "\uE566"
                                        size: 28
                                        active: root.editor.caretTrill !== 0
                                        onClicked: root.editor.toggleTrill()
                                    }
                                    // Mordents and turns, numbered as core::Ornament (ADR-0091).
                                    SymbolTile {
                                        tip: qsTr("Mordent")
                                        symbol: "\uE56D"
                                        size: 28
                                        active: root.editor.caretOrnament === 1
                                        onClicked: root.editor.setOrnament(active ? 0 : 1)
                                    }
                                    SymbolTile {
                                        tip: qsTr("Upper mordent")
                                        symbol: "\uE56C"
                                        size: 28
                                        active: root.editor.caretOrnament === 2
                                        onClicked: root.editor.setOrnament(active ? 0 : 2)
                                    }
                                    SymbolTile {
                                        tip: qsTr("Turn")
                                        symbol: "\uE567"
                                        size: 28
                                        active: root.editor.caretOrnament === 3
                                        onClicked: root.editor.setOrnament(active ? 0 : 3)
                                    }
                                    SymbolTile {
                                        tip: qsTr("Inverted turn")
                                        symbol: "\uE568"
                                        size: 28
                                        active: root.editor.caretOrnament === 4
                                        onClicked: root.editor.setOrnament(active ? 0 : 4)
                                    }
                                }
                            }

                            Group {
                                title: qsTr("Dynamics")
                                summary: root.hasCaret ? root.editor.dynamicName(root.editor.caretDynamic) : ""

                                // From the caret's notes to the next change (ADR-0047).
                                Tiles {
                                    Repeater {
                                        model: ["", "", "", "", "",
                                            "", "", ""]

                                        delegate: DynamicKind {
                                            required property int index
                                            required property string modelData

                                            dynamic: index
                                            symbol: modelData
                                        }
                                    }
                                    // The caret's beat under a hairpin (ADR-0078).
                                    IconTile {
                                        tip: qsTr("Crescendo")
                                        path: Icons.crescendo
                                        active: root.editor.caretHairpin === 1
                                        onClicked: root.editor.setHairpin(active ? 0 : 1)
                                    }
                                    IconTile {
                                        tip: qsTr("Diminuendo")
                                        path: Icons.diminuendo
                                        active: root.editor.caretHairpin === 2
                                        onClicked: root.editor.setHairpin(active ? 0 : 2)
                                    }
                                }
                            }

                            Group {
                                title: qsTr("Phrasing and lines")
                                open: false
                                summary: root.phrasingSummary
                                marked: root.editor.caretSlur || root.editor.caretGraceNotes > 0
                                        || root.editor.caretFermata !== 0 || root.editor.caretOttava !== 0
                                        || root.editor.caretPedal !== 0 || root.editor.caretBreath !== 0

                                Tiles {
                                    // The caret's beat slurred to the next (ADR-0086).
                                    IconTile {
                                        tip: qsTr("Slur to the next note")
                                        path: Icons.slur
                                        active: root.editor.caretSlur
                                        onClicked: root.editor.setSlur(!active)
                                    }
                                    // A small slashed note leading into the caret's beat (ADR-0079).
                                    IconTile {
                                        tip: qsTr("Grace note")
                                        path: Icons.graceNote
                                        active: root.editor.caretGraceNotes > 0
                                        onClicked: root.editor.toggleGraceNote()
                                    }
                                    Gap {}
                                    // The caret's beat held under a fermata, numbered as
                                    // core::Fermata: short, normal and long (ADR-0085).
                                    SymbolTile {
                                        tip: qsTr("Short fermata")
                                        symbol: "\uE4C4"
                                        size: 28
                                        active: root.editor.caretFermata === 1
                                        onClicked: root.editor.setFermata(active ? 0 : 1)
                                    }
                                    SymbolTile {
                                        tip: qsTr("Fermata")
                                        symbol: "\uE4C0"
                                        size: 28
                                        active: root.editor.caretFermata === 2
                                        onClicked: root.editor.setFermata(active ? 0 : 2)
                                    }
                                    SymbolTile {
                                        tip: qsTr("Long fermata")
                                        symbol: "\uE4C6"
                                        size: 28
                                        active: root.editor.caretFermata === 3
                                        onClicked: root.editor.setFermata(active ? 0 : 3)
                                    }
                                }
                                Tiles {
                                    // The caret's beat under an octave line, numbered as
                                    // core::Ottava: a second click makes 8va 15ma and 8vb
                                    // 15mb, a third takes the line off (ADR-0089).
                                    SymbolTile {
                                        tip: qsTr("Octave line up: 8va, again for 15ma")
                                        symbol: "\uE511"
                                        size: 22
                                        badge: root.editor.caretOttava === 1 ? "8"
                                               : root.editor.caretOttava === 3 ? "15" : ""
                                        active: root.editor.caretOttava === 1 || root.editor.caretOttava === 3
                                        onClicked: root.editor.setOttava(root.editor.caretOttava === 1
                                                                           ? 3 : (active ? 0 : 1))
                                    }
                                    SymbolTile {
                                        tip: qsTr("Octave line down: 8vb, again for 15mb")
                                        symbol: "\uE51C"
                                        size: 22
                                        badge: root.editor.caretOttava === 2 ? "8"
                                               : root.editor.caretOttava === 4 ? "15" : ""
                                        active: root.editor.caretOttava === 2 || root.editor.caretOttava === 4
                                        onClicked: root.editor.setOttava(root.editor.caretOttava === 2
                                                                           ? 4 : (active ? 0 : 2))
                                    }
                                    // The sustain pedal under the caret's beat, numbered as
                                    // core::Pedal: down, a second click changes it there, a
                                    // third lifts it (ADR-0092).
                                    SymbolTile {
                                        tip: qsTr("Sustain pedal: again to change it")
                                        symbol: "\uE650"
                                        size: 18
                                        badge: root.editor.caretPedal === 1 ? "↓"
                                               : root.editor.caretPedal === 2 ? "↕" : ""
                                        active: root.editor.caretPedal !== 0
                                        onClicked: root.editor.setPedal((root.editor.caretPedal + 1) % 3)
                                    }
                                    // A break after the caret's beat, numbered as core::Breath:
                                    // a breath mark, a second click a caesura, a third none
                                    // (ADR-0095).
                                    SymbolTile {
                                        tip: qsTr("Breath mark: again for a caesura")
                                        symbol: root.editor.caretBreath === 2 ? "\uE4D1" : "\uE4CE"
                                        size: root.editor.caretBreath === 2 ? 24 : 44
                                        active: root.editor.caretBreath !== 0
                                        onClicked: root.editor.setBreath((root.editor.caretBreath + 1) % 3)
                                    }
                                }
                            }

                            Group {
                                title: qsTr("Beat")

                                // The beat's strum, pick stroke and tremolo picking.
                                Tiles {
                                    IconTile {
                                        tip: root.editor.caretFretted ? qsTr("Strum down") : qsTr("Roll upwards")
                                        path: Icons.strumDown
                                        active: root.editor.caretStrum === 1
                                        onClicked: root.editor.setStrum(active ? 0 : 1)
                                    }
                                    IconTile {
                                        tip: root.editor.caretFretted ? qsTr("Strum up") : qsTr("Roll downwards")
                                        path: Icons.strumUp
                                        active: root.editor.caretStrum === 2
                                        onClicked: root.editor.setStrum(active ? 0 : 2)
                                    }
                                    Gap {}
                                    SymbolTile {
                                        tip: qsTr("Down stroke")
                                        symbol: "\uE610"
                                        size: 32
                                        active: root.editor.caretPickStroke === 1
                                        onClicked: root.editor.setPickStroke(active ? 0 : 1)
                                    }
                                    SymbolTile {
                                        tip: qsTr("Up stroke")
                                        symbol: "\uE612"
                                        size: 30
                                        active: root.editor.caretPickStroke === 2
                                        onClicked: root.editor.setPickStroke(active ? 0 : 2)
                                    }
                                }
                                Tiles {
                                    IconTile {
                                        tip: qsTr("Tremolo picking in eighths")
                                        path: Icons.tremolo8
                                        active: root.editor.caretTremolo === 8
                                        onClicked: root.editor.setTremolo(active ? 0 : 8)
                                    }
                                    IconTile {
                                        tip: qsTr("Tremolo picking in sixteenths")
                                        path: Icons.tremolo16
                                        active: root.editor.caretTremolo === 16
                                        onClicked: root.editor.setTremolo(active ? 0 : 16)
                                    }
                                    IconTile {
                                        tip: qsTr("Tremolo picking in thirty-seconds")
                                        path: Icons.tremolo32
                                        active: root.editor.caretTremolo === 32
                                        onClicked: root.editor.setTremolo(active ? 0 : 32)
                                    }
                                    Gap {
                                        visible: root.editor.caretFretted
                                    }
                                    // Tapping, slap and pop (ADR-0060), lettered as the
                                    // score writes them; techniques of strings.
                                    Repeater {
                                        model: ["T", "S", "P"]

                                        delegate: LabelTile {
                                            required property int index
                                            required property string modelData

                                            tip: root.editor.bassTechniqueName(index + 1)
                                            label: modelData
                                            visible: root.editor.caretFretted
                                            active: root.editor.caretBassTechnique === index + 1
                                            onClicked: root.editor.setBassTechnique(active ? 0 : index + 1)
                                        }
                                    }
                                    Gap {
                                        visible: root.editor.caretFretted
                                    }
                                    // The wah pedal put open or closed, written "o" and "+"
                                    // (ADR-0429); numbered as core::Wah.
                                    Repeater {
                                        model: [qsTr("Wah open"), qsTr("Wah closed")]

                                        delegate: LabelTile {
                                            required property int index
                                            required property string modelData

                                            tip: modelData
                                            label: index === 0 ? "o" : "+"
                                            visible: root.editor.caretFretted
                                            active: root.editor.caretWah === index + 1
                                            onClicked: root.editor.setWah(active ? 0 : index + 1)
                                        }
                                    }
                                }
                            }

                            Group {
                                title: qsTr("Whammy bar")
                                open: false
                                // A guitar's, so only on a fretted staff.
                                visible: root.editor.caretFretted
                                summary: root.whammySummary
                                marked: root.editor.caretWhammyCents < 0 && root.editor.caretWhammyForm > 0

                                // The whammy bar's form, then how deep it dives.
                                Tiles {
                                    WhammyForm {
                                        form: 1
                                        path: Icons.whammyDive
                                    }
                                    WhammyForm {
                                        form: 2
                                        path: Icons.whammyDip
                                    }
                                    WhammyForm {
                                        form: 3
                                        path: Icons.whammyPredive
                                    }
                                    WhammyForm {
                                        form: 4
                                        path: Icons.whammyPrediveRelease
                                    }
                                }
                                Tiles {
                                    Repeater {
                                        model: [-100, -200, -300, -400, -600]

                                        delegate: WhammyAmount {
                                            required property int modelData

                                            cents: modelData
                                        }
                                    }
                                }
                            }
                        }

                        // ---- 3. Measure and structure ------------------------------------
                        Group {
                            id: measureGroup

                            objectName: "measureGroup"
                            headerObjectName: "measureGroupHeader"
                            summaryObjectName: "measureGroupSummary"
                            primary: true
                            title: qsTr("Measure and structure")
                            summary: root.measureSummary
                            marked: root.measureMarked
                            onOpenedByUser: root.activeGroup = "measure"

                            Tiles {
                                IconTile {
                                    objectName: "measurePopupTile"
                                    path: Icons.measure
                                    tip: qsTr("Measure: signatures, repeats, clef, tuning, tempo, swing")
                                    keys: KeyMap.labels["edit.measure"] ?? ""
                                    Accessible.role: Accessible.Button
                                    onClicked: root.measureRequested()
                                }
                                LabelTile {
                                    objectName: "measureInsertBeforeTile"
                                    bold: false
                                    label: qsTr("+ Before")
                                    tip: qsTranslate("MeasurePopup", "An empty measure before this one")
                                    keys: KeyMap.labels["edit.insertMeasure"] ?? ""
                                    Accessible.role: Accessible.Button
                                    onClicked: root.document.insertMeasure(false)
                                }
                                LabelTile {
                                    objectName: "measureInsertAfterTile"
                                    bold: false
                                    label: qsTr("+ After")
                                    tip: qsTranslate("MeasurePopup", "Insert after")
                                    Accessible.role: Accessible.Button
                                    onClicked: root.document.insertMeasure(true)
                                }
                                IconTile {
                                    objectName: "measureDeleteTile"
                                    path: Icons.trash
                                    enabled: root.document.measureCount > 1
                                    tip: qsTranslate("MeasurePopup", "Delete this measure from every track")
                                    keys: KeyMap.labels["edit.deleteMeasure"] ?? ""
                                    Accessible.role: Accessible.Button
                                    onClicked: root.document.removeMeasure()
                                }
                            }

                            Tiles {
                                LabelTile {
                                    objectName: "measureRepeatStartTile"
                                    label: "|:"
                                    tip: qsTr("Repeat start")
                                    active: root.document.caretRepeats.start === true
                                    onClicked: root.document.setRepeats(root.document.caretMeasure, {
                                                                            start: !active
                                                                        })
                                }
                                LabelTile {
                                    objectName: "measureRepeatEndTile"
                                    label: ":|"
                                    tip: qsTr("Repeat end")
                                    active: (root.document.caretRepeats.times ?? 0) >= 2
                                    onClicked: root.document.setRepeats(root.document.caretMeasure, {
                                                                            times: active ? 0 : 2
                                                                        })
                                }
                                LabelTile {
                                    objectName: "measureDoubleBarTile"
                                    label: "||"
                                    tip: qsTr("Double barline")
                                    active: root.document.caretRepeats.doubleBar === true
                                    onClicked: root.document.setRepeats(root.document.caretMeasure, {
                                                                            doubleBar: !active
                                                                        })
                                }
                                SymbolTile {
                                    objectName: "measureRepeatTile"
                                    symbol: root.editor.caretRepeat === 2 ? "\uE501" : "\uE500"
                                    size: 22
                                    badge: root.editor.caretRepeat > 0 ? String(root.editor.caretRepeat) : ""
                                    tip: qsTr("Repeat previous measure: again for two measures")
                                    active: root.editor.caretRepeat > 0
                                    onClicked: root.editor.setMeasureRepeat((root.editor.caretRepeat + 1) % 3)
                                }
                            }

                            Tiles {
                                IconTile {
                                    objectName: "measureSystemBreakTile"
                                    path: Icons.systemBreak
                                    enabled: root.document.caretMeasure > 0
                                    active: root.document.caretMeasure > 0
                                            && root.document.caretBreak === ScoreDocument.System
                                    tip: qsTranslate("Main", "Start a system here")
                                    keys: KeyMap.labels["layout.systemBreak"] ?? ""
                                    onClicked: root.document.setCaretBreak(active ? ScoreDocument.Auto
                                                                                  : ScoreDocument.System)
                                }
                                IconTile {
                                    objectName: "measurePageBreakTile"
                                    path: Icons.pageBreak
                                    enabled: root.document.caretMeasure > 0
                                    active: root.document.caretMeasure > 0
                                            && root.document.caretBreak === ScoreDocument.Page
                                    tip: qsTranslate("Main", "Start a page here")
                                    keys: KeyMap.labels["layout.pageBreak"] ?? ""
                                    onClicked: root.document.setCaretBreak(active ? ScoreDocument.Auto
                                                                                  : ScoreDocument.Page)
                                }
                                IconTile {
                                    objectName: "measureKeepWithTile"
                                    path: Icons.keepWith
                                    enabled: root.document.caretMeasure > 0
                                    active: root.document.caretMeasure > 0
                                            && root.document.caretBreak === ScoreDocument.Keep
                                    tip: qsTranslate("Main", "Keep with the measure before")
                                    keys: KeyMap.labels["layout.keepWithBefore"] ?? ""
                                    onClicked: root.document.setCaretBreak(active ? ScoreDocument.Auto
                                                                                  : ScoreDocument.Keep)
                                }
                                Gap {}
                                IconTile {
                                    objectName: "measureTextTile"
                                    path: Icons.text
                                    active: root.editor.caretText.length > 0
                                    tip: qsTranslate("EntryBar", "Text")
                                    keys: KeyMap.labels["edit.text"] ?? ""
                                    onClicked: root.textRequested()
                                }
                                IconTile {
                                    objectName: "measureLyricsTile"
                                    path: Icons.lyrics
                                    tip: qsTranslate("EntryBar", "Lyrics")
                                    keys: KeyMap.labels["edit.lyrics"] ?? ""
                                    Accessible.role: Accessible.Button
                                    onClicked: root.lyricsRequested()
                                }
                            }

                            Tiles {
                                LabelTile {
                                    objectName: "measureStructureTile"
                                    bold: false
                                    label: qsTr("Signatures, endings & jumps…")
                                    tip: qsTr("Open measure controls for signatures, endings, jumps, clef, tuning, tempo and swing")
                                    keys: KeyMap.labels["edit.measure"] ?? ""
                                    Accessible.role: Accessible.Button
                                    onClicked: root.measureRequested()
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.right: parent.right
        width: 1
        height: parent.height
        color: Theme.line
    }
}
