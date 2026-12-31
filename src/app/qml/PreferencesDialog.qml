// SPDX-License-Identifier: AGPL-3.0-or-later
// Settings (ADR-0490): the categories at the left, their options in the middle
// and at the right the one pointed at, drawn and explained. What there is comes
// from PreferencesCatalog and what it is worth from PreferenceValues; a row is
// made for each option of the category shown or found by the search. The rows of
// a category are kept, and those of the others are made ahead (ADR-0494).
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import Ghostnote.App
import "PreferencesSearch.js" as Search

AppDialog {
    id: root

    required property WindowState windowSettings
    required property Updates updateCheck
    required property AudioController playback
    property ScoreView view: null
    property ScoreDocument document: null
    property DocumentSet documentSet: null
    property TunerController tuner: null
    property LowerLanes lanes: null
    property SongString timeline: null
    property var commandItems: []

    signal openKeysRequested
    signal chooseSoundFontRequested
    signal chooseGuitarSfzRequested
    signal chooseBassSfzRequested
    signal chooseDrumSfzRequested

    readonly property real em: Theme.fontBody
    /// The stage under the list, for want of width.
    readonly property bool narrow: width < 81.5 * em
    readonly property PreferenceValues values: PreferenceValues {
        windowSettings: root.windowSettings
        updateCheck: root.updateCheck
        playback: root.playback
        view: root.view
        document: root.document
        documentSet: root.documentSet
        tuner: root.tuner
        lanes: root.lanes
        timeline: root.timeline
        commandItems: root.commandItems
        graphicsApi: body.GraphicsInfo.api
        onFileRequested: prefId => {
            if (prefId === "soundFont")
                root.chooseSoundFontRequested();
            else if (prefId === "guitarSfz")
                root.chooseGuitarSfzRequested();
            else if (prefId === "bassSfz")
                root.chooseBassSfzRequested();
            else
                root.chooseDrumSfzRequested();
        }
    }

    /// The category shown while nothing is looked for: an id of the catalogue's
    /// or "changed", for the options that are not as they were at first.
    property string category: "general"
    /// What the search found, or null while nothing is looked for.
    property var found: null
    property var index: null
    property bool unfolded: false
    // Taken as the list is shown, not as each option changes: a row must not go
    // from under the hand that changes it.
    property var changedShown: []

    // The option on the stage and the value it is tried with.
    property string onStage: ""
    property var trial: undefined

    /// The lines of the list, top to bottom: {kind: "heading" | "fold" | "row" |
    /// "note" | "elsewhere" | "nothing" | "changed" | "libraries", …}. What is
    /// found has a `key` too, by which a row keeps its item from letter to letter.
    readonly property var lines: linesOf(sheet)
    /// The sheet of rows shown: a category's, "changed" or "found".
    readonly property string sheet: found ? "found" : category
    readonly property int symbolsChanged: values.changes.filter(id => id.startsWith("symbol-")).length

    function row(entry: var, hit: var): var {
        return { key: entry.prefId, kind: "row", prefId: entry.prefId, hit: hit ?? null };
    }

    function linesOf(sheet: string): var {
        return sheet === "found" ? found ? foundLines() : [] : sheet === "changed" ? changedLines() : categoryLines(sheet);
    }

    function categoryLines(category: string): var {
        const list = [];
        let section = "";
        let folding = false;
        for (const entry of PreferencesCatalog.entries) {
            if (entry.categoryId !== category || entry.head || !values.applies(entry.prefId))
                continue;
            if (entry.section !== section)
                list.push({ kind: "heading", text: section = entry.section });
            if (entry.symbol && !folding) {
                folding = true;
                list.push({ kind: "fold" });
            }
            if (!entry.symbol || unfolded)
                list.push(row(entry));
        }
        return list;
    }

    function byCategory(ids: var, hits: var): var {
        const list = [];
        for (const category of PreferencesCatalog.categories) {
            const own = ids.filter(id => PreferencesCatalog.entryById(id).categoryId === category.id);
            if (own.length > 0)
                list.push({ kind: "heading", text: category.label },
                          ...own.map(id => row(PreferencesCatalog.entryById(id), hits?.[id])));
        }
        return list;
    }

    function changedLines(): var {
        return [{ kind: changedShown.length > 0 ? "changed" : "nothing", text: qsTr("Everything is at its default"),
                  more: qsTr("The options you change will show here together."), tries: [] },
                ...byCategory(changedShown)];
    }

    function foundLines(): var {
        const hits = {};
        for (const result of found.found) {
            hits[result.id] = {
                title: Search.marked(PreferencesCatalog.entryById(result.id).title, found.words, values.markColour),
                choice: result.choice,
                words: found.words
            };
        }
        const list = found.partial ? [{ key: "note", kind: "note", text: qsTr("Nothing has every word. This is the nearest:") }] : [];
        // The categories by their best hit, and each one's hits likewise.
        const order = [];
        for (const result of found.found) {
            const id = PreferencesCatalog.entryById(result.id).categoryId;
            if (!order.includes(id))
                order.push(id);
        }
        for (const id of order) {
            list.push({ key: "heading-" + id, kind: "heading", text: PreferencesCatalog.categoryById(id).label });
            for (const result of found.found) {
                const entry = PreferencesCatalog.entryById(result.id);
                if (entry.categoryId === id)
                    list.push(row(entry, hits[result.id]));
            }
        }
        if (found.elsewhere.length > 0)
            list.push({ key: "elsewhere", kind: "heading", text: qsTr("Elsewhere in Ghostnote") },
                      ...found.elsewhere.map(item => ({
                              key: "elsewhere-" + item.title,
                              kind: "elsewhere",
                              text: Search.marked(item.title, found.words, values.markColour),
                              place: item.place
                          })));
        if (list.length === 0)
            list.push({
                key: "nothing",
                kind: "nothing",
                text: qsTr("Nothing for “%1”").arg(searchField.text.trim()),
                more: qsTr("Try with what you want to get:"),
                tries: [qsTr("large letters"), qsTr("latency"), qsTr("dark mode"), qsTr("left-handed"), "mp3"]
            });
        return list;
    }

    /// Down and Enter go to what the text now finds, not to what it found.
    function enterList() {
        if (typing.running)
            find(searchField.text);
        step(-1, 1);
    }

    function find(text: string) {
        typing.stop();
        // The names of the choices change with the devices, the files and the
        // palettes: read again for each search.
        if (!found || !index)
            index = Search.indexOf(PreferencesCatalog.entries.map(entry => ({
                    id: entry.prefId,
                    title: entry.title,
                    choices: values.choices(entry),
                    keys: [entry.command, entry.command2].map(command => KeyMap.labels[command ?? ""] ?? "").join(" "),
                    keywords: entry.keywords,
                    section: entry.section + " " + PreferencesCatalog.categoryById(entry.categoryId).label,
                    text: [entry.description, entry.tip ?? "", entry.on ?? "", entry.off ?? ""].join(" ")
                })), PreferencesCatalog.elsewhere);
        found = Search.search(index, text);
        if (!found)
            listChanges();
        shown();
    }

    /// Among the changes, lists those there are now.
    function listChanges() {
        if (category === "changed")
            changedShown = values.changes.slice();
    }

    // The list is another one: from its top, with its first option on the stage.
    function shown() {
        list.contentY = 0;
        const first = lines.find(line => line.kind === "row");
        hovering.stop();
        asking = false;
        onStage = first?.prefId ?? "";
        trial = first?.hit?.choice?.value;
        settle();
        if (lines.some(line => line.prefId === "outputDevice") && playback.outputDevices.length === 0
                && !playback.listingOutputDevices)
            playback.listOutputDevices();
    }

    function selectCategory(id: string) {
        // While looking for something, to its first option found.
        const first = found && id !== "changed"
            ? found.found.find(result => PreferencesCatalog.entryById(result.id).categoryId === id) : null;
        if (first) {
            focusOption(first.id);
            return;
        }
        if (id === "changed")
            changedShown = values.changes.slice();
        typing.stop();
        category = id;
        searchField.clear();
        found = null;
        shown();
    }

    function clearSearch() {
        searchField.clear();
        find("");
        searchField.forceActiveFocus(Qt.TabFocusReason);
    }

    // ------------------------------------------------------- the stage
    property bool asking: false
    // Where the pointer was when the list last moved under it: until it goes
    // elsewhere, what it is over has not been pointed at.
    property point still: Qt.point(-1, -1)
    property point last: Qt.point(-1, -1)
    property bool rightwards: false
    property var ignored: null

    function settle() {
        still = last;
        ignored = null;
    }

    function point(prefId: string, value: var, atOnce: bool) {
        if (asking)
            return;
        if (atOnce) {
            hovering.stop();
            onStage = prefId;
            trial = value;
            return;
        }
        if (last === still) {
            ignored = [prefId, value];
            return;
        }
        hovering.next = [prefId, value];
        // On the way to the stage the rows crossed do not count.
        hovering.interval = prefId !== onStage && rightwards ? 220 : 55;
        hovering.restart();
    }

    Timer {
        id: hovering

        property var next: ["", undefined]

        onTriggered: {
            root.onStage = next[0];
            root.trial = next[1];
        }
    }

    function used(prefId: string) {
        hovering.stop();
        asking = false;
        onStage = prefId;
        trial = undefined;
    }

    function act(prefId: string) {
        used(prefId);
        switch (prefId) {
        case "panelLayout":
            values.commandItem("view.resetPanels")?.triggered();
            stage.say(qsTr("Panels back in their places"));
            break;
        case "keyboardShortcuts":
            root.openKeysRequested();
            break;
        case "mouseGestures":
            ++stage.gesture;
            break;
        case "midiPedal":
            close();
            values.commandItem("sound.pedal")?.triggered();
            break;
        case "playbackLoop":
            playback.markLoop();
            break;
        case "marksReset":
            windowSettings.scoreMarks = "";
            stage.say(qsTr("The marks are as they came"));
            break;
        case "soundLibraries":
            libraries = !libraries;
            break;
        case "crashRecovery":
            Qt.openUrlExternally(fileUrl(documentSet.recoveryFolder));
            break;
        case "buildUpdates":
            if (values.commandItem("help.checkUpdates"))
                values.commandItem("help.checkUpdates").triggered();
            else
                updateCheck.check();
            break;
        case "diagnosticPaths":
            clipboard.text = values.details();
            clipboard.selectAll();
            clipboard.copy();
            stage.say(qsTr("Details copied"));
            break;
        case "resetAll":
            if (values.changes.length === 0) {
                stage.say(qsTr("Everything is at its default"));
                break;
            }
            asking = true;
            Qt.callLater(stage.askFocus);
            break;
        }
    }

    function fileUrl(path: string): url {
        const clean = path.replace(/\\/g, "/");
        return "file://" + (clean.startsWith("/") ? "" : "/") + clean.split("/").map(encodeURIComponent).join("/").replace("%3A", ":");
    }

    property bool libraries: false

    /// Makes the rows of the next category not shown yet, in steps between
    /// frames; false with none left (MakeAhead).
    function makeMore(): bool {
        for (let i = 0; i < PreferencesCatalog.categories.length; ++i) {
            const next = sheets.itemAt(i);
            if (!next.active) {
                next.kept = true;
                return true;
            }
        }
        return false;
    }

    // ---------------------------------------------------- the rows' focus
    function shownRows(): Repeater {
        return sheets.itemAt(sheets.model.indexOf(sheet)).rows;
    }

    function rowOf(prefId: string): Item {
        const rows = shownRows();
        for (let i = 0; i < rows.count; ++i) {
            if (rows.itemAt(i)?.prefId === prefId)
                return rows.itemAt(i);
        }
        return null;
    }

    /// Shows the option in the list and gives it the keyboard.
    function focusOption(prefId: string) {
        if (PreferencesCatalog.entryById(prefId)?.head) {
            density.takeFocus();
            point(prefId, undefined, true);
            return;
        }
        const line = rowOf(prefId);
        if (!line)
            return;
        line.row.takeFocus();
        point(prefId, undefined, true);
        settle();
        // The whole row, not only the control the keyboard went to.
        Qt.callLater(() => bar.show(line));
    }

    function step(from: int, delta: int) {
        const rows = shownRows();
        for (let i = from + delta; i >= 0 && i < rows.count; i += delta) {
            const option = rows.itemAt(i)?.row;
            if (option) {
                option.takeFocus();
                return;
            }
        }
        if (delta < 0)
            searchField.forceActiveFocus(Qt.TabFocusReason);
    }

    /// Opens Settings at an option; false for one there is not.
    function openPreference(prefId: string): bool {
        const entry = PreferencesCatalog.entryById(prefId);
        if (!entry)
            return false;
        if (entry.symbol)
            unfolded = true;
        found = null;
        selectCategory(entry.categoryId);
        if (opened) {
            focusOption(prefId);
        } else {
            wanted = prefId;
            open();
        }
        return true;
    }
    property string wanted: ""

    /// Opens it at a symbol of the score ("vibrato").
    function openSymbol(symbol: string) {
        openPreference("symbol-" + symbol);
    }

    onAboutToShow: {
        if (wanted.length === 0) {
            listChanges();
            shown();
        }
    }
    onOpened: {
        if (wanted.length > 0)
            focusOption(wanted);
        else
            searchField.forceActiveFocus(Qt.PopupFocusReason);
        wanted = "";
    }
    onClosed: {
        searchField.clear();
        found = null;
        index = null;
        asking = false;
        hovering.stop();
    }

    objectName: "preferencesDialog"
    title: qsTr("Settings")
    width: Math.min(Theme.scaled(1240), (parent?.width ?? 1240) - 32)
    height: Math.min(Theme.scaled(800), (parent?.height ?? 800) - 28)
    padding: 0
    topPadding: 0
    bottomPadding: 0
    standardButtons: Dialog.NoButton
    header: null
    footer: null
    background: Rectangle {
        radius: Theme.radiusSheet
        color: Theme.bar
        border.color: Theme.line

        Elevation {
            radius: parent.radius
        }
    }

    ColorDialog {
        id: colourDialog

        property string symbol

        title: qsTr("Colour of the symbol")
        onAccepted: root.values.symbols.setColour(symbol, selectedColor.toString())
    }
    ColorDialog {
        id: markDialog

        property string prefId

        title: qsTr("Colour of the mark")
        onAccepted: {
            const mark = PreferencesCatalog.entryById(prefId).mark;
            root.values.write(prefId, root.values.markText(selectedColor.toString(), Theme.marks[mark]));
            root.used(prefId);
        }
    }

    contentItem: FocusScope {
        id: body

        focus: true
        Keys.onEscapePressed: event => {
            if (root.asking) {
                root.asking = false;
                root.focusOption("resetAll");
            } else if (searchField.length > 0) {
                root.clearSearch();
            } else {
                event.accepted = false;
            }
        }
        Keys.onPressed: event => {
            if (event.text === "/" && !(Window.activeFocusItem instanceof TextInput)) {
                event.accepted = true;
                searchField.selectWhole();
            }
        }

        Shortcut {
            sequences: [StandardKey.Find]
            enabled: root.opened
            onActivated: searchField.selectWhole()
        }

        HoverHandler {
            id: pointer

            readonly property point at: pointer.point.scenePosition

            onAtChanged: {
                root.rightwards = at.x - root.last.x > Math.abs(at.y - root.last.y);
                root.last = at;
                const passed = root.ignored;
                root.ignored = null;
                if (passed)
                    root.point(passed[0], passed[1], false);
            }
        }

        // Only to copy from.
        TextEdit {
            id: clipboard
            visible: false
        }

        // ------------------------------------------------------ the header
        Item {
            id: headBar

            width: parent.width
            height: Theme.control + 1.5 * root.em

            PlainLabel {
                x: 1.3 * root.em
                anchors.verticalCenter: parent.verticalCenter
                width: 10.4 * root.em
                text: root.title
                font.pixelSize: 1.2 * root.em
                font.weight: Font.DemiBold
                color: Theme.ink
                Accessible.role: Accessible.Heading
            }
            Field {
                id: searchField

                objectName: "preferencesSearch"
                x: 14.8 * root.em
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(38 * root.em, closeButton.x - density.width - 2 * root.em - x)
                leftPadding: 2.4 * root.em
                rightPadding: hint.visible ? hint.width + 1.2 * root.em : 2.6 * root.em
                placeholderText: qsTr("Search: metronome, cream paper, latency…")
                Accessible.name: qsTr("Search in Settings")
                onTextEdited: {
                    // One or two letters find half the options: they wait for the next.
                    typing.interval = length > 0 && length < 3 ? 160 : 0;
                    typing.restart();
                }
                Keys.onDownPressed: root.enterList()
                Keys.onReturnPressed: root.enterList()
                Keys.onEnterPressed: root.enterList()

                Timer {
                    id: typing

                    onTriggered: root.find(searchField.text)
                }

                Icon {
                    x: 0.7 * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1.25 * root.em
                    height: width
                    path: Icons.search
                    color: Theme.inkSoft
                }
                KeyCap {
                    id: hint

                    anchors.right: parent.right
                    anchors.rightMargin: 0.6 * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    visible: searchField.length === 0
                    keys: KeyMap.label("Ctrl+F")
                }
                IconButton {
                    objectName: "preferencesSearchClear"
                    anchors.right: parent.right
                    anchors.rightMargin: 0.2 * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    visible: searchField.length > 0
                    implicitWidth: 2 * root.em
                    implicitHeight: 2 * root.em
                    padding: 0.4 * root.em
                    iconPath: Icons.close
                    tip: qsTr("Clear the search")
                    onClicked: root.clearSearch()
                }
            }
            // How high the rows are belongs with the list, not in it.
            PreferenceControl {
                id: density

                anchors.left: searchField.right
                anchors.leftMargin: root.em
                anchors.verticalCenter: parent.verticalCenter
                width: implicitWidth
                entry: PreferencesCatalog.entryById("rowDensity")
                values: root.values
                onTried: value => root.point("rowDensity", value, false)
                onUsed: root.used("rowDensity")
            }
            IconButton {
                id: closeButton

                objectName: "preferencesClose"
                anchors.right: parent.right
                anchors.rightMargin: 0.75 * root.em
                anchors.verticalCenter: parent.verticalCenter
                iconPath: Icons.close
                tip: qsTr("Close")
                keys: "Esc"
                onClicked: root.close()
            }
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.line
            }
        }

        // -------------------------------------------------- the categories
        component Category: AbstractButton {
            id: tab

            required property string category
            required property string iconPath
            property int count: 0
            readonly property bool current: root.found === null && root.category === category

            objectName: "prefCategory-" + category
            implicitHeight: 2.35 * root.em
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            Accessible.role: Accessible.PageTab
            Accessible.name: text
            Accessible.selected: current
            Accessible.description: count > 0 ? root.found && category !== "changed" ? qsTr("%n option(s) found", "", count)
                                                                                     : qsTr("%n option(s) changed", "", count) : ""
            onClicked: root.selectCategory(category)
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus(Qt.BacktabFocusReason)
            Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }

            background: Rectangle {
                radius: 7
                color: tab.current ? Theme.accentWash : tab.hovered ? Theme.hover : "transparent"
                border.width: tab.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            contentItem: Item {
                opacity: tab.enabled ? 1 : 0.42
                Icon {
                    id: sign
                    x: 0.65 * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1.35 * root.em
                    height: width
                    path: tab.iconPath
                    color: name.color
                }
                PlainLabel {
                    id: name
                    x: sign.x + sign.width + 0.7 * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - x - (pill.visible ? pill.width + root.em : 0.65 * root.em)
                    text: tab.text
                    elide: Text.ElideRight
                    font.pixelSize: root.em
                    font.weight: tab.current ? Font.DemiBold : Font.Normal
                    color: tab.current ? Theme.accentInk : tab.hovered ? Theme.ink : Theme.inkSoft
                }
                Rectangle {
                    id: pill
                    visible: tab.count > 0
                    anchors.right: parent.right
                    anchors.rightMargin: 0.65 * root.em
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(height, figure.implicitWidth + root.em)
                    height: 1.35 * root.em
                    radius: height / 2
                    color: Theme.accentWash
                    PlainLabel {
                        id: figure
                        anchors.centerIn: parent
                        text: tab.count
                        font: Theme.figures(Theme.fontCaption)
                        color: Theme.accentInk
                    }
                }
            }
        }

        Flickable {
            id: tabs

            y: headBar.height
            width: (root.narrow ? 12.4 : 13.2) * root.em
            height: parent.height - y
            contentHeight: Math.max(height, tabList.height + changedTab.height + 2.8 * root.em)
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            ScrollBar.vertical: Scroll {}

            Column {
                id: tabList

                x: 0.6 * root.em
                y: 0.7 * root.em
                width: tabs.width - 2 * x
                spacing: 2
                Accessible.role: Accessible.PageTabList
                Accessible.name: qsTr("Categories")

                Repeater {
                    model: PreferencesCatalog.categories

                    Category {
                        required property var modelData

                        width: tabList.width
                        category: modelData.id
                        text: modelData.label
                        iconPath: modelData.icon
                        count: root.found ? root.found.found.filter(result => PreferencesCatalog.entryById(result.id).categoryId === modelData.id).length : 0
                        enabled: root.found === null || count > 0
                    }
                }
            }
            Rectangle {
                x: tabList.x
                anchors.bottom: changedTab.top
                anchors.bottomMargin: 0.35 * root.em
                width: tabList.width
                height: 1
                color: Theme.line
            }
            Category {
                id: changedTab

                x: tabList.x
                y: tabs.contentHeight - height - 0.7 * root.em
                width: tabList.width
                category: "changed"
                text: qsTr("Changed")
                iconPath: Icons.undo
                count: root.values.changes.length
            }
        }
        Rectangle {
            x: tabs.width
            y: headBar.height
            width: 1
            height: parent.height - y
            color: Theme.line
        }

        // -------------------------------------------------------- the list
        Flickable {
            id: list

            objectName: "preferencesList"
            x: tabs.width + 1
            y: headBar.height
            width: root.narrow ? parent.width - x : parent.width - x - 31 * root.em - 1
            height: root.narrow ? parent.height - y - stage.height - 1 : parent.height - y
            contentWidth: width
            contentHeight: page.height + 1.9 * root.em
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            onContentYChanged: root.settle()
            ScrollBar.vertical: Scroll {
                id: bar
            }

            Column {
                id: page

                x: 1.2 * root.em
                y: 0.3 * root.em
                width: list.width - 2 * x

                Repeater {
                    id: sheets

                    model: [...PreferencesCatalog.categories.map(category => category.id), "changed", "found"]

                    // The rows of a category stay once made; what changed and
                    // what was found are other rows each time.
                    Loader {
                        id: each

                        required property int index
                        required property string modelData
                        readonly property bool shown: root.sheet === modelData
                        readonly property Repeater rows: item?.rows ?? null
                        property bool kept: false

                        width: page.width
                        active: shown || kept
                        asynchronous: !shown
                        visible: shown
                        onLoaded: kept = index < PreferencesCatalog.categories.length

                        sourceComponent: Column {
                            readonly property Repeater rows: lines

                            FoundRows {
                                id: hits

                                key: "key"
                                rows: each.modelData === "found" && each.shown ? root.lines : []
                            }
                            Repeater {
                                id: lines

                                // What is found changes with each letter: its rows are the ones that stay.
                                model: each.modelData === "found" ? hits : root.linesOf(each.modelData)

                                Loader {
                                    id: line

                                    required property int index
                                    required property var modelData
                                    readonly property string prefId: modelData.prefId ?? ""
                                    readonly property PreferenceRow row: item as PreferenceRow

                                    width: page.width
                                    sourceComponent: ({
                                            heading: heading,
                                            fold: fold,
                                            note: note,
                                            elsewhere: elsewhere,
                                            nothing: nothing,
                                            changed: changed
                                        })[modelData.kind] ?? option

                                    Component {
                                        id: option

                                        PreferenceRow {
                                            entry: PreferencesCatalog.entryById(line.prefId)
                                            values: root.values
                                            hit: line.modelData.hit
                                            current: root.onStage === line.prefId
                                            tight: Theme.compactSettings
                                            onPointed: (value, atOnce) => root.point(line.prefId, value, atOnce)
                                            onUsed: root.used(line.prefId)
                                            onActed: root.act(line.prefId)
                                            onStepped: delta => root.step(line.index, delta)
                                            onRestored: {
                                                if (root.category === "changed" && root.found === null) {
                                                    root.changedShown = root.changedShown.filter(id => id !== line.prefId);
                                                    root.shown();
                                                }
                                            }
                                            onColourRequested: from => tones.ask(line.prefId, from)
                                            onOtherRequested: from => {
                                                markDialog.prefId = line.prefId;
                                                markDialog.selectedColor = from;
                                                markDialog.open();
                                            }
                                        }
                                    }
                                    Component {
                                        id: heading

                                        PlainLabel {
                                            text: line.modelData.text
                                            topPadding: 1.15 * root.em
                                            bottomPadding: 0.4 * root.em
                                            leftPadding: 0.7 * root.em
                                            font.pixelSize: 0.95 * root.em
                                            font.weight: Font.DemiBold
                                            color: Theme.inkSoft
                                            Accessible.role: Accessible.Heading
                                        }
                                    }
                                    Component {
                                        id: note

                                        Label {
                                            text: line.modelData.text
                                            textFormat: Text.PlainText
                                            wrapMode: Text.Wrap
                                            topPadding: root.em
                                            leftPadding: 0.7 * root.em
                                            rightPadding: leftPadding
                                            font.pixelSize: root.em
                                            color: Theme.inkSoft
                                        }
                                    }
                                    Component {
                                        id: fold

                                        AbstractButton {
                                            id: folder

                                            objectName: "prefFold"
                                            implicitHeight: 2.5 * root.em
                                            hoverEnabled: true
                                            focusPolicy: Qt.TabFocus
                                            text: PreferencesCatalog.foldTitle
                                            Accessible.role: Accessible.Button
                                            Accessible.name: text
                                            Accessible.checkable: true
                                            Accessible.checked: root.unfolded
                                            Keys.onReturnPressed: clicked()
                                            Keys.onEnterPressed: clicked()
                                            Keys.onUpPressed: root.step(line.index, -1)
                                            Keys.onDownPressed: root.step(line.index, 1)
                                            onClicked: {
                                                root.unfolded = !root.unfolded;
                                                root.settle();
                                                Qt.callLater(() => {
                                                    for (let i = 0; i < lines.count; ++i) {
                                                        if (lines.itemAt(i).modelData.kind === "fold")
                                                            lines.itemAt(i).item.forceActiveFocus(Qt.TabFocusReason);
                                                    }
                                                });
                                            }

                                            HoverHandler { cursorShape: Qt.PointingHandCursor }

                                            background: Rectangle {
                                                radius: Theme.radiusCard
                                                color: folder.hovered ? Theme.hover : "transparent"
                                                border.width: folder.visualFocus ? 2 : 0
                                                border.color: Theme.accentInk
                                            }
                                            contentItem: Row {
                                                leftPadding: 0.5 * root.em
                                                spacing: 0.5 * root.em
                                                Icon {
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    width: 1.35 * root.em
                                                    height: width
                                                    path: Icons.chevronRight
                                                    rotation: root.unfolded ? 90 : 0
                                                    color: Theme.accentInk
                                                    Behavior on rotation { NumberAnimation { duration: Theme.calm } }
                                                }
                                                PlainLabel {
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    text: folder.text
                                                    font.pixelSize: root.em
                                                    color: Theme.accentInk
                                                }
                                                PlainLabel {
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    visible: root.symbolsChanged > 0
                                                    text: qsTr("%n changed", "", root.symbolsChanged)
                                                    font.pixelSize: Theme.fontSmall
                                                    color: Theme.inkSoft
                                                }
                                            }
                                        }
                                    }
                                    Component {
                                        id: elsewhere

                                        Item {
                                            implicitHeight: 2.4 * root.em
                                            Icon {
                                                x: 0.7 * root.em
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: 1.35 * root.em
                                                height: width
                                                path: Icons.chevronRight
                                                color: Theme.inkSoft
                                            }
                                            Label {
                                                x: 2.7 * root.em
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - x - where.width - 1.7 * root.em
                                                text: line.modelData.text
                                                textFormat: Text.RichText
                                                clip: true
                                                font.pixelSize: root.em
                                                color: Theme.ink
                                            }
                                            PlainLabel {
                                                id: where
                                                anchors.right: parent.right
                                                anchors.rightMargin: 0.7 * root.em
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: line.modelData.place
                                                font.pixelSize: Theme.fontSmall
                                                color: Theme.inkSoft
                                            }
                                        }
                                    }
                                    Component {
                                        id: nothing

                                        Column {
                                            topPadding: 3 * root.em
                                            spacing: 0.6 * root.em

                                            Label {
                                                width: parent.width
                                                horizontalAlignment: Text.AlignHCenter
                                                text: line.modelData.text
                                                textFormat: Text.PlainText
                                                wrapMode: Text.Wrap
                                                font.pixelSize: 1.1 * root.em
                                                font.weight: Font.DemiBold
                                                color: Theme.ink
                                            }
                                            Label {
                                                width: parent.width
                                                horizontalAlignment: Text.AlignHCenter
                                                text: line.modelData.more
                                                textFormat: Text.PlainText
                                                wrapMode: Text.Wrap
                                                font.pixelSize: root.em
                                                color: Theme.inkSoft
                                            }
                                            Row {
                                                anchors.horizontalCenter: parent.horizontalCenter
                                                spacing: 0.5 * root.em
                                                Repeater {
                                                    model: line.modelData.tries
                                                    TextButton {
                                                        required property string modelData
                                                        text: modelData
                                                        onClicked: {
                                                            searchField.text = modelData;
                                                            root.find(modelData);
                                                            searchField.forceActiveFocus(Qt.TabFocusReason);
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    Component {
                                        id: changed

                                        Item {
                                            implicitHeight: 3.4 * root.em
                                            PlainLabel {
                                                x: 0.7 * root.em
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - every.width - 2 * root.em
                                                elide: Text.ElideRight
                                                text: qsTr("%n option(s) not at their default", "", root.values.changes.length)
                                                font.pixelSize: 0.95 * root.em
                                                font.weight: Font.DemiBold
                                                color: Theme.inkSoft
                                            }
                                            TextButton {
                                                id: every
                                                objectName: "prefResetEvery"
                                                anchors.right: parent.right
                                                anchors.rightMargin: 0.7 * root.em
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: qsTr("Reset everything…")
                                                onClicked: root.act("resetAll")
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // ------------------------------------------------------- the stage
        Rectangle {
            x: root.narrow ? list.x : stage.x - 1
            y: root.narrow ? stage.y - 1 : headBar.height
            width: root.narrow ? list.width : 1
            height: root.narrow ? 1 : parent.height - y
            color: Theme.line
        }
        PreferenceStage {
            id: stage

            objectName: "prefStage"
            x: root.narrow ? list.x : parent.width - width
            y: root.narrow ? parent.height - height : headBar.height
            width: root.narrow ? list.width : 31 * root.em
            height: root.narrow ? Math.min(21 * root.em, 0.46 * root.height) : parent.height - y
            across: root.narrow
            values: root.values
            entry: PreferencesCatalog.entryById(root.onStage)
            trial: root.trial
            asking: root.asking
            onResetConfirmed: {
                const count = root.values.changes.length;
                root.values.resetAll();
                root.asking = false;
                if (root.category === "changed" && !root.found)
                    root.selectCategory("changed");
                say(qsTr("%n option(s) back to their default", "", count));
                searchField.forceActiveFocus(Qt.TabFocusReason);
            }
            onResetRefused: {
                root.asking = false;
                root.focusOption("resetAll");
            }
        }

        // The colours of a symbol, by its button.
        Popup {
            id: tones

            property string prefId
            property Item from: null
            readonly property string symbol: prefId.slice(7)

            function ask(prefId: string, from: Item) {
                tones.prefId = prefId;
                tones.from = from;
                root.point(prefId, undefined, true);
                const at = from.mapToItem(body, 0, from.height + 4);
                x = Math.max(8, Math.min(body.width - width - 8, at.x + from.width - width));
                y = at.y + height > body.height - 8 ? at.y - from.height - 8 - height : at.y;
                open();
            }

            objectName: "prefTones"
            parent: body
            padding: 0.8 * root.em
            focus: true
            onClosed: from?.forceActiveFocus(Qt.PopupFocusReason)
            background: Rectangle {
                radius: Theme.radiusCard
                color: Theme.surface
                border.color: Theme.line
                Elevation { radius: parent.radius }
            }

            SymbolSwatches {
                width: Math.min(implicitWidth, 20 * root.em)
                preferences: root.values.symbols
                symbol: root.values.symbolsByName[tones.symbol] ?? ({ id: "", colour: "notes", title: "" })
                onOtherRequested: (symbol, from) => {
                    colourDialog.symbol = symbol;
                    colourDialog.selectedColor = from;
                    colourDialog.open();
                }
            }
        }

        // The sounds found in the reader's folders, over the list.
        Popup {
            objectName: "prefLibraries"
            parent: body
            x: list.x + 1.2 * root.em
            y: headBar.height + root.em
            width: list.width - 2.4 * root.em
            height: list.height - 2 * root.em
            padding: root.em
            focus: true
            visible: root.libraries
            onClosed: root.libraries = false
            background: Rectangle {
                radius: Theme.radiusCard
                color: Theme.surface
                border.color: Theme.line
                Elevation { radius: parent.radius }
            }

            Flickable {
                id: shelf

                anchors.fill: parent
                contentWidth: width
                contentHeight: shelved.height
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: Scroll {}

                Loader {
                    id: shelved

                    width: shelf.width
                    active: root.libraries
                    sourceComponent: SoundLibraries {
                        playback: root.playback
                    }
                }
            }
        }
    }
}
