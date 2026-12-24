// SPDX-License-Identifier: AGPL-3.0-or-later
// The symbols a note, a beat or a measure can have, beside the score (ADR-0477):
// found by name, by sign or by what they do, drawn as the score writes them and
// named. On cards, in a list or all at a glance; closed down, a strip with those
// used most. Entry controls live in the toolbar above the score.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    /// Has the keyboard when what had it in the panel goes (WindowKeyboard).
    readonly property Item keyboardRest: contents.item?.keyboardField ?? root

    required property ScoreDocument document
    // What is at the document's caret, read and edited.
    required property CaretEditor editor
    /// What plays the symbols; without it they are only seen.
    property AudioController sound: null

    /// Whether the palette shows; the window slides it in and out.
    property bool opened: true
    /// Its width while it shows: three cards side by side.
    readonly property real fullWidth: Theme.scaled(332)
    /// Narrower than this there is only room for the strip.
    readonly property real stripBelow: Theme.scaled(150)

    /// Whether its symbols have been made: once it has shown.
    property bool made: false
    readonly property bool strip: width < stripBelow
    readonly property bool narrow: width < Theme.scaled(290)

    /// The widths where a whole number of cards fits, and the strip's.
    readonly property list<int> stops: [Theme.scaled(236), Theme.scaled(332), Theme.scaled(428),
        Theme.scaled(524)]
    readonly property int stripWidth: Theme.scaled(48)
    /// The last width it had open, for the strip to go back to.
    property int openWidth: fullWidth

    /// The width it takes when `wanted` is asked for and `most` is free. What is
    /// dragged settles on a stop when it is near one (`free`).
    function widthFor(wanted: real, most: real, free: bool): int {
        if (wanted < stripBelow)
            return stripWidth;
        const stop = free ? stops.find(stop => Math.abs(stop - wanted) < 9) : undefined;
        return Math.max(stops[0], Math.min(stops[3], most, Math.round(stop ?? wanted)));
    }
    /// The width `key` takes it to from its own, 0 for another key: the arrows
    /// by a step, Home and End to the ends, Enter to the strip and back.
    function widthAfter(key: int, most: real): int {
        switch (key) {
        case Qt.Key_Right:
            return strip ? stops[0] : widthFor(width + 16, most, false);
        case Qt.Key_Left:
            return width <= stops[0] ? stripWidth : Math.max(stops[0], Math.round(width) - 16);
        case Qt.Key_Home:
            return stops[0];
        case Qt.Key_End:
            return widthFor(stops[3], most, false);
        case Qt.Key_Return:
        case Qt.Key_Enter:
            return strip ? widthFor(openWidth, most, false) : stripWidth;
        }
        return 0;
    }
    onWidthChanged: {
        if (width >= stops[0])
            openWidth = Math.round(width);
    }

    signal measureRequested
    signal textRequested
    signal lyricsRequested
    signal chordRequested
    /// The strip asks for the whole panel.
    signal wideRequested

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
    /// Takes the keyboard to the field that looks for a symbol, opening the
    /// panel for it and finishing its symbols if they are being made.
    function find() {
        open();
        if (strip)
            wideRequested();
        Qt.callLater(() => {
            contents.asynchronous = false;
            contents.item?.find();
        });
    }

    color: Theme.bar
    clip: true

    SymbolPanel {
        id: symbols

        document: root.document
        editor: root.editor
        sound: root.sound
        following: root.visible
        remember: root.keeping
        onRequested: what => {
            if (what === "text")
                root.textRequested();
            else if (what === "lyrics")
                root.lyricsRequested();
            else if (what === "chord")
                root.chordRequested();
            else
                root.measureRequested();
        }
        onSaid: text => root.Accessible.announce(text)
    }

    // Kept from one run to the next as the window keeps its settings: not by
    // the checks, which have windows of their own.
    readonly property var host: Window.window
    readonly property bool keeping: host !== null && host.rememberSettings === true

    /// Its symbols are made.
    readonly property bool ready: contents.status === Loader.Ready
    // The symbols are made when the panel first shows: a window without a
    // score has no use for them. In slices between frames: the score comes
    // first. Shown once whole: what is in it already could be used before the
    // panel knows it.
    Loader {
        id: contents

        objectName: "symbolsLoader"
        asynchronous: true
        anchors.fill: parent
        anchors.rightMargin: 1
        active: root.made
        visible: root.ready
        sourceComponent: panelComponent
    }

    Component {
        id: panelComponent

        Item {
            id: body

            readonly property bool all: symbols.view === "all"
            readonly property bool looking: field.text.trim().length > 0
            readonly property Item keyboardField: root.strip ? null : field
            property string unfolded

            // The forms open on one instrument are not looked for on another.
            Connections {
                target: symbols

                function onPlayerChanged() { body.unfolded = ""; }
            }

            onLookingChanged: {
                asked = -1;
                flick.contentY = 0;
                if (!looking)
                    leave();
            }

            // ---- What the pointer rests on ------------------------------------
            property PanelSymbolState shown: null
            property string shownForm
            property int shownAmount: 0
            /// What the card below tells: that, or else the note's own.
            readonly property PanelSymbolState told: shown ?? symbols.present[0] ?? null
            readonly property string toldForm: shown ? shownForm : (told?.shown ?? "")
            /// Another note is told of anew.
            readonly property string place: symbols.place
            onPlaceChanged: shown = null
            property Item restingOn: null
            /// Its name, and its key when there is one (KeyMap.tip()).
            property string restingText
            property var resting: ({})

            function rest(over: Item, symbol: PanelSymbolState, form: string, amount: int, text: string) {
                resting = {
                    over: over,
                    symbol: symbol,
                    form: form,
                    amount: amount,
                    text: text
                };
                restTimer.restart();
            }
            /// The pointer left `over`, null for whatever it was on. Between two
            /// that touch, it is on the new one before it leaves the old.
            function leave(over: Item) {
                if (over && over !== resting.over)
                    return;
                resting = {};
                restingOn = null;
                restTimer.restart();
            }
            function show(symbol: PanelSymbolState, form: string, amount: int) {
                shown = symbol;
                shownForm = form;
                shownAmount = amount;
            }

            // Crossing the panel changes nothing: only stopping does, on a symbol,
            // which shows on the score before it is put on, or off them all.
            Timer {
                id: restTimer

                interval: 70
                onTriggered: {
                    const at = body.resting;
                    if (!at.symbol) {
                        body.restingText = at.text ?? "";
                        body.restingOn = at.over ?? null;
                        symbols.endTryOut();
                        return;
                    }
                    body.show(at.symbol, at.form, at.amount);
                    // A card has its name and a key of one letter, no longer one.
                    const key = body.keyOf(at.symbol, at.form, at.amount);
                    const name = at.text || (key.length > 1 ? at.symbol.formName(at.form) : "");
                    body.restingText = name && KeyMap.tip(name, key);
                    body.restingOn = at.over;
                    symbols.tryOut(at.symbol.id, at.form, at.amount);
                }
            }

            // ---- What a click does --------------------------------------------
            function choose(symbol: PanelSymbolState, form: string, amount: int, keep: bool) {
                restTimer.stop();
                symbols.apply(symbol.id, form, amount, keep);
                show(symbol, form, amount);
            }
            /// From where the forms have no room: they open beside it.
            function chooseHere(symbol: PanelSymbolState, form: string, amount: int, over: Item) {
                choose(symbol, form, amount, amount > 0);
                if (symbol.adjustable && symbol.form === form)
                    popup.show(symbol, over);
            }
            function unfold(symbol: PanelSymbolState, over: Item) {
                if (root.narrow && symbol.adjustable)
                    popup.toggle(symbol, over);
                else
                    unfolded = unfolded === symbol.id ? "" : symbol.id;
            }
            /// Scrolls down to the end of `box`, while the card over it stays.
            function bringInSight(box: Item) {
                if (!box)
                    return;
                const top = box.mapToItem(list, 0, 0).y;
                const hidden = top + box.height + 10 - flick.contentY - flick.height;
                const spare = top - Theme.scaled(130) - flick.contentY;
                if (hidden > 0 && spare > 0)
                    flick.contentY += Math.min(hidden, spare);
            }
            /// The same when an editor appears in a `box` that is on show.
            function keepInSight(box: Item) {
                if (box && box.mapToItem(list, 0, 0).y < flick.contentY + flick.height)
                    bringInSight(box);
            }
            /// Brings `symbol` into sight, as its chip asks.
            function reveal(symbol: PanelSymbolState) {
                field.clear();
                show(symbol, symbol.shown, 0);
                unfolded = symbol.forms.length > 1 && symbol.id !== "dynamic" ? symbol.id : "";
                for (const section of pages.sections()) {
                    if (section.group.symbols.indexOf(symbol) < 0)
                        continue;
                    section.made = true;
                    Qt.callLater(() => {
                        const card = section.cardOf(symbol.id);
                        const y = card ? card.mapToItem(list, 0, 0).y : section.y;
                        flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height,
                                                              y - (flick.height - (card?.height ?? 0)) / 2));
                        if (card)
                            card.flash();
                    });
                }
            }
            function find() {
                field.forceActiveFocus(Qt.ShortcutFocusReason);
                field.selectAll();
            }
            /// The key that puts `symbol` on in `form` or does what it does, ""
            /// for none: only the usual form has one, without an amount.
            function keyOf(symbol: PanelSymbolState, form: string, amount: int): string {
                if (!symbol || form !== symbol.usualForm || amount > 0)
                    return "";
                return symbol.effect >= 0 ? root.editor.effectKey(symbol.effect)
                                          : KeyMap.labels[symbol.command] ?? "";
            }

            // Where the keyboard was before the field took it: Escape gives it
            // back.
            property Item before: null

            Connections {
                target: root.Window.window
                ignoreUnknownSignals: true

                function onActiveFocusItemChanged() {
                    body.noteBefore();
                }
            }
            // The keyboard may have gone to the score before this was made.
            Component.onCompleted: noteBefore()
            function noteBefore() {
                const item = root.Window.window?.activeFocusItem ?? null;
                if (!item)
                    return;
                for (let at = item; at; at = at.parent) {
                    if (at === root)
                        return;
                }
                before = item;
            }

            PaletteStrip {
                anchors.fill: parent
                visible: root.strip
                panel: symbols
                onOpened: looking => {
                    root.wideRequested();
                    if (looking)
                        Qt.callLater(body.find);
                }
                onChosen: (symbol, over) => body.chooseHere(symbol, symbol.shown, 0, over)
                onMenuRequested: (symbol, over) => popup.toggle(symbol, over)
                onRested: (over, symbol) => body.rest(over, symbol, symbol.shown, 0, symbol.title)
                onPassed: over => body.leave(over)
            }

            // ---- The field and the three ways to see them ---------------------
            Item {
                id: head

                y: 10
                x: 10
                width: parent.width - 20
                height: Theme.scaled(36)
                visible: !root.strip

                Field {
                    id: field

                    objectName: "findSymbol"
                    anchors.left: parent.left
                    anchors.right: views.left
                    anchors.rightMargin: 6
                    height: parent.height
                    leftPadding: Theme.scaled(17) + 14
                    rightPadding: clearButton.visible ? Theme.scaled(28) : findKey.visible ? findKey.width + 12 : 8
                    font.pixelSize: Theme.fontTitle
                    placeholderText: root.narrow ? qsTranslate("EffectsPalette", "Find…")
                                                 : qsTranslate("EffectsPalette", "Find: mute, tr…")
                    Accessible.name: qsTranslate("EffectsPalette", "Find a symbol")
                    Keys.onPressed: event => {
                        const results = found.item;
                        if (event.key === Qt.Key_Escape) {
                            if (text.length > 0)
                                clear();
                            else if (body.before)
                                body.before.forceActiveFocus();
                        } else if (results && event.key === Qt.Key_Down) {
                            results.step(1);
                        } else if (results && event.key === Qt.Key_Up) {
                            results.step(-1);
                        } else if (results && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                            results.accept();
                        } else {
                            return;
                        }
                        event.accepted = true;
                    }

                    Icon {
                        x: 9
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.scaled(17)
                        height: width
                        path: Icons.search
                        color: Theme.inkSoft
                    }
                    PaletteKey {
                        id: findKey

                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        visible: text.length > 0 && !root.narrow && !field.activeFocus && field.length === 0
                        text: KeyMap.labels["view.findSymbol"] ?? ""
                    }
                    AbstractButton {
                        id: clearButton

                        anchors.right: parent.right
                        anchors.rightMargin: 4
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.scaled(24)
                        height: width
                        visible: field.length > 0
                        focusPolicy: Qt.NoFocus
                        Accessible.name: qsTranslate("EffectsPalette", "Clear")
                        onClicked: field.clear()
                        contentItem: Item {
                            Icon {
                                anchors.centerIn: parent
                                width: Theme.scaled(14)
                                height: width
                                path: Icons.close
                                color: Theme.inkSoft
                            }
                        }
                    }
                }

                Rectangle {
                    id: views

                    anchors.right: parent.right
                    width: choices.width + 2
                    height: parent.height
                    radius: 7
                    color: "transparent"
                    border.width: 1
                    border.color: Theme.line

                    Row {
                        id: choices

                        x: 1
                        y: 1
                        Accessible.role: Accessible.Grouping
                        Accessible.name: qsTranslate("EffectsPalette", "How they are shown")

                        Repeater {
                            model: [
                                {
                                    view: "cards",
                                    tip: qsTranslate("EffectsPalette", "Cards"),
                                    path: "M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM13 13h7v7h-7z",
                                    thick: 1.7
                                },
                                {
                                    view: "list",
                                    tip: qsTranslate("EffectsPalette", "List"),
                                    path: "M4 6h3M4 12h3M4 18h3M11 6h9M11 12h9M11 18h9",
                                    thick: 1.7
                                },
                                {
                                    view: "all",
                                    tip: qsTranslate("EffectsPalette", "All at a glance"),
                                    path: "M5 5h.1M12 5h.1M19 5h.1M5 12h.1M12 12h.1M19 12h.1M5 19h.1M12 19h.1M19 19h.1",
                                    thick: 3.6
                                }
                            ]

                            AbstractButton {
                                id: choice

                                required property var modelData
                                readonly property bool lit: symbols.view === modelData.view

                                objectName: "view-" + modelData.view
                                width: Theme.scaled(28)
                                height: head.height - 2
                                focusPolicy: Qt.TabFocus
                                hoverEnabled: true
                                Accessible.role: Accessible.RadioButton
                                Accessible.name: modelData.tip
                                Accessible.checked: lit
                                Keys.onReturnPressed: clicked()
                                Keys.onEnterPressed: clicked()
                                onClicked: {
                                    symbols.view = modelData.view;
                                    flick.contentY = 0;
                                }

                                HoverHandler { cursorShape: Qt.PointingHandCursor }

                                background: Rectangle {
                                    radius: Theme.radiusSmall
                                    color: choice.lit ? Qt.alpha(Theme.accentInk, 0.15)
                                                      : choice.hovered ? Theme.hover : "transparent"
                                    border.width: choice.visualFocus ? 2 : 0
                                    border.color: Theme.accentInk
                                }
                                contentItem: Item {
                                    Icon {
                                        anchors.centerIn: parent
                                        width: Theme.scaled(16)
                                        height: width
                                        path: choice.modelData.path
                                        lineWidth: choice.modelData.thick
                                        color: choice.lit ? Theme.accentInk : Theme.inkSoft
                                    }
                                }
                                ToolTip.visible: hovered
                                ToolTip.delay: Theme.tipDelay
                                ToolTip.text: modelData.tip
                            }
                        }
                    }
                }
            }

            // ---- The note and the index ---------------------------------------
            PaletteNote {
                id: note

                objectName: "symbolNote"
                x: 12
                y: head.y + head.height + 6
                width: parent.width - 24
                height: visible ? implicitHeight : 0
                visible: !root.strip && !body.all && symbols.hasCaret
                panel: symbols
                editor: root.editor
                measure: root.document.caretMeasure + 1
                narrow: root.narrow
                onShown: symbol => body.reveal(symbol)
                onMenuRequested: (symbol, over) => {
                    if (symbol.forms.length > 1)
                        popup.toggle(symbol, over);
                }
            }
            PaletteIndex {
                id: index

                y: note.y + (note.visible ? note.height + 8 : 2)
                width: parent.width
                height: visible ? implicitHeight : 0
                visible: !root.strip && !body.all
                groups: symbols.groups
                marked: symbols.presentGroups
                narrow: root.narrow
                current: body.looking ? -1 : body.group
                onJumped: at => {
                    field.clear();
                    body.jumpTo(at);
                }
            }

            // The group whose heading is at the top, or the one asked for while
            // the end of the list keeps it from getting there.
            property int group: 0
            property int asked: -1

            function jumpTo(at: int) {
                const section = pages.sections()[at];
                if (!section)
                    return;
                asked = at;
                flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height,
                                                      pages.y + section.y));
                group = at;
            }
            function spy() {
                if (asked >= 0) {
                    group = asked;
                    return;
                }
                const all = pages.sections();
                let at = 0;
                all.forEach((section, i) => {
                    if (section.y + pages.y <= flick.contentY + 30)
                        at = i;
                });
                if (flick.contentHeight > flick.height && flick.atYEnd)
                    at = all.length - 1;
                group = at;
            }

            // The groups out of sight and the pictures take the panel's new
            // width once its edge rests, a group a tick, and what is seen stays
            // where it is meanwhile.
            Timer {
                id: settling

                property Item seen: null
                property real seenAt: 0

                interval: 90
                onTriggered: {
                    const all = pages.sections();
                    seen = all.find(section => section.inSight) ?? null;
                    seenAt = seen?.y ?? 0;
                    for (const section of all) {
                        if (section.settle()) {
                            interval = 15;
                            start();
                            return;
                        }
                    }
                }
            }
            Connections {
                target: settling.running ? settling.seen : null

                function onYChanged() {
                    flick.contentY += settling.seen.y - settling.seenAt;
                    settling.seenAt = settling.seen.y;
                }
            }
            // ---- The symbols --------------------------------------------------
            Flickable {
                id: flick

                readonly property real headingHeight: Theme.scaled(20) + 14

                objectName: "symbolList"
                x: 10
                y: index.visible ? index.y + index.height : head.y + head.height + 6
                width: parent.width - x
                height: info.y - y
                visible: !root.strip && (!body.all || body.looking)
                contentHeight: list.height + 24
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: Scroll {
                    id: bar

                    head: body.looking ? 0 : flick.headingHeight
                }
                onContentYChanged: body.spy()
                onContentHeightChanged: Qt.callLater(body.spy)
                onMovementStarted: body.asked = -1

                HoverHandler { id: overList }

                // A symbol put on can give the note's line one row more, which
                // moves the list down: it scrolls by as much, so that the card
                // stays under the pointer, and back when that row goes.
                property real lent: 0

                Connections {
                    target: note
                    property real was: 0

                    function onHeightChanged() {
                        const by = was > 0 && note.height > 0 ? note.height - was : 0;
                        was = note.height;
                        const moved = by > 0 ? (overList.hovered && flick.contentHeight - flick.height > by ? by : 0)
                                    : by < 0 ? -Math.min(-by, flick.lent, Math.max(0, flick.contentY)) : 0;
                        if (moved !== 0) {
                            flick.lent += moved;
                            flick.contentY += moved;
                        }
                    }
                    Component.onCompleted: was = note.height
                }
                // The list scrolls by itself: this only hears it.
                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    blocking: false
                    onWheel: body.asked = -1
                }

                Item {
                    id: list

                    width: flick.width - 10
                    height: found.active ? found.height + 8 : browse.height

                    Loader {
                        id: found

                        y: 8
                        width: parent.width
                        active: body.looking
                        sourceComponent: PaletteResults {
                            panel: symbols
                            text: field.text
                            keyOf: body.keyOf
                            onChosen: (symbol, form, amount) => body.choose(symbol, form, amount, false)
                            onRested: (over, symbol, form, amount) => body.rest(over, symbol, form, amount, "")
                            onPassed: over => body.leave(over)
                            onReached: row => bar.show(row)
                        }
                        onLoaded: flick.contentY = 0
                    }

                    Column {
                        id: browse

                        width: parent.width
                        visible: !body.looking

                        // Pinned and used lately.
                        Column {
                            id: quick

                            readonly property var six: symbols.quick.slice(0, 6)

                            width: parent.width
                            visible: six.length > 0
                            topPadding: 10
                            spacing: 4

                            PlainLabel {
                                x: 2
                                text: symbols.pinned.length > 0
                                      ? qsTranslate("EffectsPalette", "Pinned and used lately")
                                      : qsTranslate("EffectsPalette", "Used lately")
                                font.pixelSize: Theme.fontBody
                                font.weight: Font.DemiBold
                                color: Theme.ink
                            }
                            Row {
                                spacing: 4

                                Repeater {
                                    model: quick.six

                                    AbstractButton {
                                        id: recent

                                        required property PanelSymbolState modelData
                                        readonly property bool active: modelData.form.length > 0

                                        objectName: "quick-" + modelData.id
                                        width: (quick.width - 20) / 6
                                        height: Theme.scaled(36)
                                        focusPolicy: Qt.TabFocus
                                        hoverEnabled: true
                                        opacity: modelData.refusal.length > 0 ? 0.45 : 1
                                        Accessible.role: modelData.action ? Accessible.Button
                                                                          : Accessible.CheckBox
                                        Accessible.name: modelData.title
                                        Accessible.checked: active
                                        Keys.onReturnPressed: clicked()
                                        Keys.onEnterPressed: clicked()
                                        onClicked: body.choose(modelData, modelData.shown, 0, false)
                                        onHoveredChanged: hovered ? body.rest(recent, modelData, modelData.shown, 0, "")
                                                                  : body.leave(recent)
                                        onVisualFocusChanged: visualFocus
                                                              ? body.rest(recent, modelData, modelData.shown, 0, "")
                                                              : body.leave(recent)

                                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                                        TapHandler {
                                            acceptedButtons: Qt.RightButton
                                            enabled: recent.modelData.forms.length > 1
                                            onTapped: popup.toggle(recent.modelData, recent)
                                        }

                                        background: Rectangle {
                                            radius: Theme.radiusSmall
                                            color: recent.active ? Qt.alpha(Theme.accentInk, 0.15)
                                                                 : recent.hovered ? Theme.hover : "transparent"
                                            border.width: recent.visualFocus ? 2 : recent.active ? 0 : 1
                                            border.color: recent.visualFocus ? Theme.accentInk : Theme.line

                                            Rectangle {
                                                anchors.right: parent.right
                                                anchors.rightMargin: 4
                                                y: 4
                                                width: 5
                                                height: 5
                                                radius: 2.5
                                                visible: symbols.pinned.indexOf(recent.modelData.id) >= 0
                                                color: Theme.inkSoft
                                            }
                                        }
                                        contentItem: Item {
                                            PaletteSign {
                                                anchors.centerIn: parent
                                                sign: recent.modelData.formSign(recent.modelData.shown)
                                                color: recent.active ? Theme.accentInk : Theme.ink
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Column {
                            id: pages

                            /// The groups on screen, in their order.
                            function sections(): var {
                                const shown = made.itemAt(symbols.players.indexOf(symbols.player))?.item?.list;
                                return Array.from({ length: shown?.count ?? 0 }, (_, at) => shown.itemAt(at));
                            }

                            width: parent.width

                            // A page of groups for each kind of player, made when a track of
                            // that kind first has the caret and then kept: going from the guitar
                            // to the bass and back makes no card again.
                            Repeater {
                                id: made

                                model: symbols.players

                                Loader {
                                    id: page

                                    required property string modelData
                                    readonly property bool shown: modelData === symbols.player
                                    property var groups: null
                                    /// How it was last laid out, which it keeps out of sight.
                                    property bool listed: false

                                    function meet() {
                                        if (!shown)
                                            return;
                                        listed = symbols.view === "list";
                                        if (!groups)
                                            groups = symbols.groups;
                                    }
                                    onShownChanged: meet()
                                    Component.onCompleted: meet()

                                    Connections {
                                        target: symbols

                                        function onViewChanged() { page.meet(); }
                                    }

                                    width: browse.width
                                    active: groups !== null && !body.all
                                    visible: shown
                                    sourceComponent: Column {
                                        readonly property Repeater list: sections

                                        Repeater {
                                            id: sections

                                            model: page.groups

                                            PaletteSection {
                                                required property var modelData

                                                width: page.width
                                                panel: symbols
                                                keyOf: body.keyOf
                                                group: modelData
                                                headingHeight: flick.headingHeight
                                                // Out of sight, whole pages of them.
                                                scrolled: page.shown ? flick.contentY - pages.y : -1
                                                sight: page.shown ? flick.height : 0
                                                rows: page.shown ? symbols.view === "list" : page.listed
                                                narrow: root.narrow
                                                unfolded: page.shown ? body.unfolded : ""
                                                onWaiting: {
                                                    settling.interval = 90;
                                                    settling.restart();
                                                }
                                                onChosen: (symbol, form, amount) => body.choose(symbol, form, amount, amount > 0)
                                                onUnfold: (symbol, over) => body.unfold(symbol, over)
                                                onMenuRequested: (symbol, over) => body.unfold(symbol, over)
                                                onFormsShown: box => Qt.callLater(body.bringInSight, box)
                                                onFormsGrown: box => Qt.callLater(body.keepInSight, box)
                                                onRested: (over, symbol, form, amount) => body.rest(over, symbol, form, amount, "")
                                                onPassed: over => body.leave(over)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // All at a glance, a page for each kind of player met too.
            Item {
                id: overview

                readonly property bool active: body.all && !root.strip

                x: 8
                y: head.y + head.height + 7
                width: parent.width - 16
                height: parent.height - y
                visible: active && !body.looking

                Repeater {
                    model: symbols.players

                    Loader {
                        id: glance

                        required property string modelData
                        readonly property bool shown: modelData === symbols.player && overview.active
                        property var rows: null

                        function meet() {
                            if (shown && !rows)
                                rows = symbols.rows;
                        }
                        onShownChanged: meet()
                        Component.onCompleted: meet()

                        anchors.fill: parent
                        active: rows !== null && overview.active
                        visible: shown
                        sourceComponent: PaletteOverview {
                            panel: symbols
                            rows: glance.rows
                            narrow: root.narrow
                            onChosen: (symbol, form, amount, over) => body.chooseHere(symbol, form, amount, over)
                            onUnfold: (symbol, over) => popup.toggle(symbol, over)
                            onRested: (over, symbol, form, amount, text) => body.rest(over, symbol, form, amount, text)
                            onPassed: over => body.leave(over)
                        }
                    }
                }

                Rectangle {
                    x: -8
                    width: parent.width + 16
                    height: 1
                    color: Theme.line
                }
            }

            // ---- What it is ---------------------------------------------------
            PaletteInfo {
                id: info

                objectName: "symbolInfo"
                y: visible ? parent.height - height : parent.height
                width: parent.width
                height: visible ? implicitHeight : 0
                visible: !root.strip && !body.all
                panel: symbols
                symbol: body.told
                form: body.toldForm
                amount: body.shown ? body.shownAmount : 0
                key: body.keyOf(body.told, form, amount)
                narrow: root.narrow
            }

            // The name of a sign and its key, where there is no room for them,
            // once the pointer rests on it: under it, or beside the strip.
            Rectangle {
                id: tip

                readonly property Item over: body.restingText.length > 0 && (!body.looking || root.strip)
                                             ? body.restingOn : null
                readonly property string why: over && body.resting.symbol
                                              ? symbols.refusal(body.resting.symbol.id, body.resting.form) : ""
                readonly property list<string> said: body.restingText.split("\u001f")
                readonly property string key: said[1] ?? ""
                // It goes with its symbol as the list scrolls, while that shows.
                readonly property point at: over && flick.contentY > -1 ? over.mapToItem(parent, 0, 0) : Qt.point(0, 0)
                readonly property bool inSight: !flick.visible
                                                || (at.y < flick.y + flick.height
                                                    && at.y + (over?.height ?? 0) > flick.y)

                objectName: "symbolTip"
                visible: over !== null && inSight
                parent: root.strip ? root.Overlay.overlay ?? body : body
                z: 5
                width: Math.min(words.implicitWidth, Theme.scaled(230)) + 16
                height: words.implicitHeight + 6
                x: !over ? 0 : root.strip ? at.x + over.width + 10
                   : Math.max(6, Math.min(body.width - width - 6, at.x + (over.width - width) / 2))
                y: !over ? 0 : root.strip ? at.y + (over.height - height) / 2
                   : at.y + over.height + 5 + height > info.y - 4 ? at.y - height - 5 : at.y + over.height + 5
                radius: Theme.radiusSmall
                color: Theme.ink
                Accessible.ignored: true

                Column {
                    id: words

                    x: 8
                    y: 3
                    width: tip.width - 16

                    Row {
                        spacing: 6

                        PlainLabel {
                            text: tip.said[0]
                            font.pixelSize: Theme.fontBody
                            color: Theme.bar
                        }
                        PaletteKey {
                            anchors.verticalCenter: parent.verticalCenter
                            text: tip.key
                        }
                    }
                    PlainLabel {
                        width: Math.min(implicitWidth, Theme.scaled(230))
                        visible: tip.why.length > 0
                        text: tip.why
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.Wrap
                        opacity: 0.8
                        color: Theme.bar
                    }
                }
            }

            PalettePopup {
                id: popup

                objectName: "symbolForms"
                parent: root.Overlay.overlay ?? body
                panel: symbols
                onChosen: (symbol, form, amount) => body.choose(symbol, form, amount, true)
                onRested: (over, symbol, form, amount) => body.rest(over, symbol, form, amount, "")
                onPassed: over => body.leave(over)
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
