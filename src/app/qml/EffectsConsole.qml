// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App
import QtCore

// The Effects tab (ADR-0484): every channel of the song side by side, each with
// its effects, its sends and its mix, and the chosen effect in an inspector
// beside them; or one track at a time with its whole chain. How the room is
// shared out is the plan's (ConsolePlan), so that every column lines up.
FocusScope {
    id: root
    required property var panel
    required property EffectChainEditor editor
    required property MeterHub meters
    property string trackName
    property string rigName
    signal rigRequested()

    /// What the player chose: 0 the console, 1 one track. A panel too narrow
    /// for the console shows the track whatever it says.
    property int mode: 0
    readonly property bool canDesk: width >= Theme.scaled(620)
    /// The panel is folded to a line, whichever its view.
    readonly property bool lined: height > 0 && height < Theme.scaled(64)
    readonly property bool desked: mode === 0 && canDesk && !lined
    /// The channels are in it, to go from one to another.
    readonly property bool named: desked || (single.item?.named ?? false)
    property bool effectsShown: true
    property bool sendsShown: true
    property bool mixShown: true
    property bool inspecting: false
    readonly property bool inspectorShown: desked && plan.inspector > 0
    signal clearPeaks()
    /// The inspector's width as it was dragged, 0 for the one that suits the room.
    property int inspectorWidth: 0
    property bool automating: false
    /// Every effect is passed by, to compare (AudioController.dry).
    readonly property bool dry: meters?.transport?.dry ?? false
    // Comparing ends with the panel: out of sight, nothing would say it is on.
    function endDry() {
        if (dry)
            meters.transport.dry = false;
    }
    onVisibleChanged: {
        if (visible) {
            followTracks();
            bank.item?.strips.fit();
            if (revealWaits)
                Qt.callLater(reveal);
        } else {
            endDry();
        }
        revealPart();
    }
    Component.onDestruction: endDry()
    property var linked: []
    property var order: []
    property var hidden: []
    property int expanded: 0
    // Keep view state outside the recycled delegates. Zero folds all inserts in a rack.
    property var sideTracks: []
    property var sideEffects: ({})
    readonly property bool sidesVisible: desked && effectsShown && !plan.low
    readonly property bool currentSide: sidesVisible && sideTracks.includes(channel)
    /// The width of the columns of `channels`, with the effects some have beside.
    function widthOf(channels: var): real {
        const open = sidesVisible ? channels.filter(each => sideTracks.includes(each)).length : 0;
        return channels.length * plan.columnWidth + open * plan.besideWidth;
    }
    readonly property alias backend: mixer
    readonly property ConsolePlan plan: ConsolePlan {
        document: root.editor.document
        channels: root.tracks.concat(root.buses)
        beside: root.sideTracks
        width: root.width
        height: Math.max(0, root.height - lane.height)
        scale: Theme.interfaceScale / 100
        effects: root.effectsShown
        sends: root.sendsShown
        mix: root.mixShown
        inspecting: root.inspecting
        inspectorWidth: root.inspectorWidth
    }
    readonly property var names: editor.document ? editor.document.trackNames : []
    readonly property var colours: editor.document ? editor.document.trackColours : []
    readonly property int count: names.length
    readonly property int channel: editor.chain === "track" ? Math.max(0, editor.track)
                                   : editor.chain === "reverb" ? -1 : editor.chain === "delay" ? -2 : -3
    readonly property var buses: [-1, -2, -3]
    readonly property var shownTracks: (order.length === count ? order : Array.from({length: count}, (_, i) => i))
                                       .filter(i => !hidden.includes(i))
    /// The tracks it has a column for: out of sight those that go do, and those
    /// that come wait for it to show, or for makeMore() (ADR-0494).
    property var tracks: []
    function followTracks() {
        if (visible && tracks !== shownTracks)
            tracks = shownTracks;
        else if (tracks.some(i => !shownTracks.includes(i)))
            tracks = tracks.filter(i => shownTracks.includes(i));
    }
    onShownTracksChanged: followTracks()
    /// Has the keyboard when what had it in the panel goes (WindowKeyboard): the
    /// panel's keys go on working, and nothing typed lands in the score.
    readonly property Item keyboardRest: rest
    clip: true

    Item { id: rest }

    // The panel's four heights: a line, low, medium and high.
    readonly property var heights: [48, 138, 300, 470]
    readonly property bool resizes: panel.atBottom && panel.docked
    readonly property int heightStep: {
        const tall = panel.height * 100 / Theme.interfaceScale;
        return tall < 88 ? 0 : tall < 220 ? 1 : tall < 400 ? 2 : 3;
    }
    function stepHeight(delta: int) {
        const next = Math.max(0, Math.min(heights.length - 1, heightStep + delta));
        panel.heightChosen(Theme.scaled(heights[next]));
    }

    FontMetrics {
        id: nameRuler
        font.pixelSize: Theme.fontSmall
        font.weight: Font.DemiBold
    }
    /// A name in the room there is: whole, with its first word cut to a letter,
    /// or without its middle, for what tells two tracks apart is often the end.
    function shortName(name: string, room: real): string {
        const fits = text => nameRuler.advanceWidth(text) <= room;
        if (fits(name))
            return name;
        const words = name.split(" ");
        const initial = name.replace(/^(\S)\S+ /, "$1. ");
        if (fits(initial) || words.length < 2)
            return initial;
        const last = words[words.length - 1];
        for (let n = 4; n > 0; --n) {
            const text = name.slice(0, n).trim() + "…" + last;
            if (fits(text))
                return text;
        }
        return fits(last) ? last : initial;
    }
    function nameOf(n: int): string {
        return n >= 0 ? names[n] ?? trackName : n === -1 ? qsTr("Reverb") : n === -2 ? qsTr("Delay") : qsTr("Master");
    }
    function hue(n: int): color {
        return n === -3 ? Theme.ink : n < 0 ? Theme.accentInk : colours[n] ?? Theme.trackHue(n);
    }
    function select(n: int, link = false) {
        if (hidden.includes(n))
            hidden = hidden.filter(t => t !== n);
        if (link && n >= 0) {
            let group = linked.length ? linked.slice() : channel >= 0 ? [channel] : [];
            if (group.includes(n))
                group.splice(group.indexOf(n), 1);
            else
                group.push(n);
            linked = group.length > 1 ? group : [];
            return;
        }
        if (!linked.includes(n))
            linked = [];
        if (n >= 0)
            editor.pinnedTrack = n;
        editor.chain = n >= 0 ? "track" : n === -1 ? "reverb" : n === -2 ? "delay" : "master";
        if (inspecting)
            openCurrent();
    }
    // A track selection navigates the score. Mix edits, grouping and buses leave it alone.
    function chooseTrack(n: int, link = false) {
        const following = editor.pinnedTrack < 0;
        select(n, link);
        if (!link && n >= 0) {
            editor.document.focusTrack(n);
            if (following)
                editor.pinnedTrack = -1;
            panel.revealPartRequested();
        }
        rest.forceActiveFocus(Qt.MouseFocusReason);
        Qt.callLater(reveal);
    }
    function walk(delta: int) {
        const parts = tracks.filter(t => t >= 0);
        const i = parts.indexOf(channel >= 0 ? channel : editor.document.caretTrack);
        const n = parts[i < 0 ? 0 : i + delta];
        if (n !== undefined)
            chooseTrack(n);
    }
    function toggleSide(n: int) {
        if (n < 0 || n >= count)
            return;
        const close = sidesVisible && sideTracks.includes(n);
        if (n !== channel)
            chooseTrack(n);
        if (close) {
            sideTracks = sideTracks.filter(t => t !== n);
        } else {
            effectsShown = true;
            makeRoom();
            if (!sideTracks.includes(n))
                sideTracks = sideTracks.concat(n);
            if (editor.document.caretTrack === n)
                panel.revealPartRequested();
        }
        rest.forceActiveFocus(Qt.ShortcutFocusReason);
        Qt.callLater(reveal);
    }
    function setSideEffect(n: int, id: int) {
        const next = Object.assign({}, sideEffects);
        next[n] = id;
        sideEffects = next;
    }
    /// How an effect is called where there is little room, by its kind.
    readonly property var briefs: ({
        eq: "EQ", compressor: qsTr("Comp"), saturation: qsTr("Sat"),
        limiter: qsTr("Lim"), "transient-shaper": qsTr("Trans"), multiband: qsTr("Multi"),
        reverb: qsTr("Reverb"), delay: qsTr("Delay"), utility: qsTr("Util"),
        overdrive: qsTr("Drive"), distortion: qsTr("Dist"), cabinet: qsTr("Cab"),
        tremolo: qsTr("Trem"), flanger: qsTr("Flang"), octaver: qsTr("Oct"),
        volume: qsTr("Vol"), rotary: qsTr("Rotor")
    })
    function briefOf(kind: string, name: string): string {
        return briefs[kind] ?? name;
    }
    /// The Track view always has an effect chosen: the one wide in its chain.
    function settle() {
        if (!desked && editor.count > 0 && editor.open < 0)
            openCurrent();
    }
    // Once what changed has settled. A timer and no callLater(): that one would
    // still call a console that went meanwhile.
    Timer {
        id: settling
        interval: 0
        onTriggered: root.settle()
    }
    function openSheet() {
        settle();
        if (editor.open < 0)
            return;
        sheet.active = true;
        sheet.item.open();
    }
    function stepTile(to: int) {
        single.item?.step(to);
    }
    function effectMenu(at: int, from: Item) {
        editor.current = at;
        openCurrent();
        tileMenu.active = true;
        tileMenu.item.at = at;
        if (from)
            tileMenu.item.popup(from, 0, from.height + 2);
        else
            tileMenu.item.popup();
    }
    function channelMenu(from: Item) {
        channelsMenu.active = true;
        channelsMenu.item.from = from;
        channelsMenu.item.popup(from, 0, from.height + 2);
    }
    function openCurrent() {
        if (editor.count && editor.current < 0)
            editor.current = 0;
        editor.openId = editor.currentId;
    }
    /// A low panel has no room for an inspector, a chain beside its column or a
    /// lane: it goes up to medium.
    function makeRoom() {
        // Lower than this it shows no effects beside a channel (ConsolePlan's `low`).
        if (resizes && panel.height < Theme.scaled(300))
            panel.heightChosen(Theme.scaled(300));
    }
    /// The effect at `row` of channel `n`, in the inspector.
    function inspect(n: int, row: int) {
        select(n);
        editor.current = row;
        openCurrent();
        if (!canDesk || width < Theme.scaled(900)) {
            openInTrack(n, row);
            return;
        }
        mode = 0;
        inspecting = true;
        makeRoom();
    }
    /// A double click on a channel: its inspector, on the effect it had.
    function inspectChannel(n: int) {
        const at = n === channel ? Math.max(0, editor.current) : 0;
        chooseTrack(n);
        inspect(n, at);
    }
    /// A click on an insert: the inspector shows it, or goes when it already did.
    function openInsert(n: int, row: int, from: Item) {
        const showing = inspectorShown && channel === n && editor.open === row;
        select(n);
        editor.current = row;
        openCurrent();
        if (plan.canInspect)
            inspecting = !showing;
        else
            openInTrack(n, row);
    }
    /// The effect at `row` of channel `n` with its whole chain.
    function openInTrack(n: int, row: int) {
        select(n);
        editor.current = row;
        mode = 1;
        openCurrent();
    }
    function toggleInspector() {
        if (inspecting && !plan.canInspect) {
            makeRoom();
            return;
        }
        inspecting = !inspecting;
        if (inspecting)
            makeRoom();
    }
    function changeMode(next: int) {
        mode = next;
        if (next === 1 || inspecting)
            openCurrent();
        else
            editor.openId = 0;
    }
    function dropInsert(src: var, destination: int, slot: int) {
        // The edit can remove the dragged delegate. Let Qt finish the drop first.
        Qt.callLater(mixer.transfer, src.origin, src.identity, destination, slot, src.copying);
    }
    function showAdded(row: int) {
        editor.current = row;
        if (currentSide)
            setSideEffect(channel, editor.currentId);
        if (plan.canInspect)
            inspecting = true;
        openCurrent();
    }
    function addAt(n: int, button: Item, slot = -1) {
        select(n);
        addMenu.active = true;
        addMenu.item.openFor(button, slot);
    }
    function automate(n: int, field: string, effect = 0) {
        select(n);
        automating = true;
        lane.item.choose(field, effect);
    }
    function writeControl(n: int, field: string, value: real, released: bool): bool {
        if (!lane.item || n !== channel || !lane.item.armed || !panel.playing)
            return false;
        return lane.item.writeControl(field, value, released);
    }
    /// The song stopped while a control wrote: what it wrote is kept, and the
    /// rest of the gesture moves nothing.
    signal writingStopped()
    // A control given up under the hand writes nothing into the automation.
    function dropControl() {
        if (lane.item)
            lane.item.dropControl();
    }
    function showInputs(bus: int, from: Item) {
        inputs.active = true;
        inputs.item.openFor(bus, from);
    }
    /// The whole chain of a column that has no height for it.
    function showChain(strip: Item, from: Item) {
        select(strip.channel);
        chains.active = true;
        chains.item.openFor(strip, from);
    }
    function stripMenu(n: int, from: Item) {
        select(n);
        columnMenu.active = true;
        columnMenu.item.channel = n;
        columnMenu.item.from = from;
        if (from)
            columnMenu.item.popup(from, 0, from.height);
        else
            columnMenu.item.popup();
    }
    function findChannels() {
        finder.channels = Array.from({length: count}, (_, i) => i).concat(buses);
        search.clear();
        finder.open();
    }
    function resetChannels() {
        sideTracks = [];
        sideEffects = ({});
        order = [];
        hidden = [];
        linked = [];
    }
    // Past the next channel shown: a hidden one in between is stepped over.
    function moveChannel(delta: int) {
        const list = order.length === count ? order.slice() : Array.from({length: count}, (_, i) => i);
        const shown = list.filter(i => !hidden.includes(i));
        const i = shown.indexOf(channel);
        const next = shown[i + delta];
        if (i >= 0 && next !== undefined) {
            list.splice(list.indexOf(next), 0, list.splice(list.indexOf(channel), 1)[0]);
            order = list;
        }
    }
    // Out of sight it waits, and only what asked for it then moves the list.
    property bool revealWaits: false
    function reveal() {
        revealWaits = !visible;
        const i = tracks.indexOf(channel);
        const strips = bank.item?.strips ?? null;
        if (visible && strips && i >= 0 && strips.count > i && strips.width >= strips.full) {
            strips.forceLayout();
            // A channel at a time: one that leaves is the next that comes, and
            // a jump would make them all.
            const step = strips.indexAt(strips.contentX + 1, 1) < i ? plan.columnWidth : -plan.columnWidth;
            for (let n = strips.count; n > 0 && !strips.itemAtIndex(i); --n)
                strips.contentX += step;
            strips.positionViewAtIndex(i, ListView.Contain);
        }
    }
    /// The next channels of a console out of sight; false with none left.
    function makeMore(): bool {
        if (tracks !== shownTracks) {
            tracks = shownTracks;
            return true;
        }
        return bank.item?.strips.lengthen() ?? false;
    }
    // How the console shows a song stays with it (SongMemory): it is there
    // after another tab, another song, or a track that came or went.
    property bool restoring: true
    property var restored: null
    function restoreView() {
        restoring = true;
        const kept = mixer.keptView();
        // Arrays of the engine's own: concat() puts a list of C++ in whole, as one.
        order = Array.from(kept.order ?? []);
        hidden = Array.from(kept.hidden ?? []);
        linked = Array.from(kept.linked ?? []);
        sideTracks = Array.from(kept.sides ?? []);
        sideEffects = Object.assign({}, kept.sideEffects);
        automating = kept.automating ?? false;
        // Another song, in the view it was left in and with nothing unfolded.
        if (mixer.document !== restored) {
            restored = mixer.document;
            mode = kept.mode === 1 ? 1 : 0;
            expanded = 0;
        }
        restoring = false;
        return kept;
    }
    function keepView() {
        if (!restoring)
            mixer.keepView({automating: automating, mode: mode, channel: channel, order: order, hidden: hidden,
                            linked: linked, sides: sideTracks, sideEffects: sideEffects});
    }
    onModeChanged: keepView()
    onDeskedChanged: settling.restart()
    onOrderChanged: keepView()
    onHiddenChanged: keepView()
    onLinkedChanged: keepView()
    onSideEffectsChanged: keepView()
    onChannelChanged: {
        expanded = 0;
        keepView();
        Qt.callLater(reveal);
    }
    // `tracks` in rows that stay: a new array would make every strip again for
    // one that comes, goes or moves.
    ListModel { id: columns }
    function syncColumns() {
        for (let i = columns.count - 1; i >= 0; --i) {
            if (!tracks.includes(columns.get(i).channel))
                columns.remove(i);
        }
        for (let i = 0; i < tracks.length; ++i) {
            let at = i;
            while (at < columns.count && columns.get(at).channel !== tracks[i])
                ++at;
            if (at === columns.count)
                columns.insert(i, {channel: tracks[i]});
            else if (at !== i)
                columns.move(at, i, 1);
        }
    }
    onTracksChanged: {
        syncColumns();
        Qt.callLater(reveal);
    }
    onSideTracksChanged: {
        keepView();
        Qt.callLater(reveal);
    }
    onAutomatingChanged: {
        keepView();
        if (automating && !restoring)
            makeRoom();
    }
    onInspectingChanged: {
        if (inspecting && editor.open < 0)
            openCurrent();
        else if (!inspecting && desked && expanded === 0)
            editor.openId = 0;
        Qt.callLater(reveal);
    }
    Component.onCompleted: {
        const kept = restoreView();
        // An effect asked for from elsewhere shows, whatever showed before.
        if (kept.channel !== channel)
            mode = 0;
        if (editor.open >= 0 && desked)
            inspecting = true;
        settling.restart();
        revealPart();
    }
    // The score shows the part of the track the panel is on, as it opens.
    function revealPart() {
        if (visible && channel >= 0 && panel.docked && panel.atBottom)
            panel.revealPartRequested();
    }
    Connections {
        target: root.editor
        ignoreUnknownSignals: true
        function onOpenChanged() { settling.restart(); }
        function onCountChanged() { settling.restart(); }
        function onChainChanged() { settling.restart(); }
        function onChainRequested() {
            if (!root.canDesk)
                root.changeMode(1);
        }
        function onInspectorRequested() {
            if (root.editor.open >= 0)
                root.inspect(root.channel, root.editor.open);
        }
    }
    Connections {
        target: root.editor.document
        function onSongReplaced() { root.restoreView(); }
    }
    function channelIcon(index: int): string {
        if (index < 0)
            return index === -3 ? Icons.sound : Icons.rigOutput;
        return Icons.instrument(editor.document?.tracks[index]?.icon ?? "");
    }
    function editIcon(index: int, from: Item) {
        if (index >= 0)
            iconPicker.openFor(index, from);
    }
    TrackIconPicker {
        id: iconPicker
        document: root.editor.document
    }
    MixConsole {
        id: mixer
        document: root.editor.document
        onTracksChanged: {
            if (!root.restoring)
                root.restoreView();
        }
    }
    // The selected channel's mix, for the M and S keys.
    ChannelMix {
        id: selectedMix
        document: root.editor.document
        channel: root.channel
        linked: root.linked
    }

    Loader {
        id: preferences
        active: MixerStyle.remember
        sourceComponent: Settings {
            category: "EffectsConsole"
            property bool inserts: true
            property bool sends: true
            property bool mix: true
            property bool inspecting: false
            property int inspector: 0
            property string layout: ""
        }
        onLoaded: {
            root.effectsShown = item.inserts;
            root.sendsShown = item.sends;
            root.mixShown = item.mix || (!item.inserts && !item.sends);
            root.inspecting = item.inspecting;
            root.inspectorWidth = Math.max(0, Math.min(1200, item.inspector));
            item.inserts = Qt.binding(() => root.effectsShown);
            item.sends = Qt.binding(() => root.sendsShown);
            item.mix = Qt.binding(() => root.mixShown);
            item.inspecting = Qt.binding(() => root.inspecting);
            item.inspector = Qt.binding(() => root.inspectorWidth);
        }
    }
    Keys.onPressed: event => {
        if (Window.window?.activeFocusItem instanceof TextInput)
            return;
        if (event.key === Qt.Key_C && event.modifiers === (Qt.ControlModifier | Qt.AltModifier)) {
            findChannels();
            event.accepted = true;
            return;
        }
        if (event.modifiers)
            return;
        if (desked && event.key === Qt.Key_R && channel >= 0) {
            if (!event.isAutoRepeat)
                toggleSide(channel);
        } else if (desked && event.key === Qt.Key_Escape && currentSide) {
            toggleSide(channel);
        } else if (desked && (event.key === Qt.Key_Left || event.key === Qt.Key_Right)) {
            walk(event.key === Qt.Key_Left ? -1 : 1);
        } else if (event.key === Qt.Key_I && desked) {
            toggleInspector();
        } else if (event.key === Qt.Key_A && desked && channel >= 0 && count) {
            automating = !automating;
        } else if (desked && channel >= 0 && (event.key === Qt.Key_M || event.key === Qt.Key_S)) {
            selectedMix.toggle(event.key === Qt.Key_M ? "mute" : "solo");
        } else if (event.key === Qt.Key_1 || event.key === Qt.Key_2) {
            changeMode(event.key - Qt.Key_1);
        } else {
            return;
        }
        event.accepted = true;
    }
    Loader {
        id: lane
        width: root.width - root.plan.inspector
        height: active ? Math.min(Theme.scaled(138), root.height * 0.46) : 0
        active: root.desked && root.automating && root.channel >= 0 && root.count > 0
        sourceComponent: ConsoleAutomation { desk: root }
    }
    Loader {
        id: bank
        y: lane.height
        width: root.width - root.plan.inspector
        height: Math.max(0, root.height - y)
        active: root.desked
        sourceComponent: Rectangle {
            readonly property alias strips: list
            readonly property int tall: height - root.plan.mapHeight
            color: Theme.bar
            ListView {
                id: list
                objectName: "consoleTracks"
                readonly property real full: Math.max(0, Math.min(root.widthOf(root.tracks), parent.width - buses.width))
                readonly property bool partial: width < full
                // A few channels wider at a time: they are made as they come
                // into it, and a whole console at once would hold the window.
                // One out of sight waits for makeMore() (ADR-0494).
                function lengthen(): bool {
                    const until = Date.now() + 8;
                    // Not `partial`, which may not have followed `full` yet.
                    while (width < full) {
                        width = Math.min(full, width + root.plan.columnWidth);
                        forceLayout();
                        if (Date.now() >= until)
                            break;
                    }
                    return width < full;
                }
                // Before it is whole it makes nothing, and all of it as it is.
                property bool whole: false
                function fit() {
                    if (width > full)
                        width = full;
                    else if (root.visible && whole)
                        lengthen();
                }
                onFullChanged: fit()
                Timer {
                    interval: 1
                    repeat: true
                    running: root.visible && list.partial
                    onTriggered: list.lengthen()
                }
                height: parent.tall
                model: columns
                orientation: ListView.Horizontal
                keyNavigationEnabled: false
                onWidthChanged: Qt.callLater(root.reveal)
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                // Tab reaches the strip past the edge, which has to be made.
                cacheBuffer: root.plan.columnWidth
                reuseItems: true
                SidewaysWheel { view: list }
                delegate: ConsoleStrip {
                    height: list.height
                    desk: root
                    ListView.onPooled: live = false
                    ListView.onReused: live = true
                }
                Component.onCompleted: {
                    whole = true;
                    fit();
                    Qt.callLater(root.reveal);
                }
            }
            Rectangle {
                x: list.width
                visible: x < buses.x
                width: 1
                height: list.height
                color: Theme.line
            }
            Loader {
                y: list.height
                width: list.width
                height: root.plan.mapHeight
                active: height > 0
                sourceComponent: ConsoleMap {
                    desk: root
                    view: list
                }
            }
            // The returns and the master, always in sight at the right.
            Row {
                id: buses
                anchors.right: parent.right
                width: root.widthOf(root.buses)
                height: parent.tall
                Repeater {
                    model: root.buses
                    ConsoleStrip {
                        required property int modelData
                        channel: modelData
                        desk: root
                        height: buses.height
                    }
                }
            }
        }
    }
    Loader {
        id: inspector
        anchors.right: parent.right
        width: root.plan.inspector
        height: root.height
        active: root.inspectorShown
        sourceComponent: ConsoleInspector { desk: root }
    }
    Loader {
        id: single
        anchors.fill: parent
        active: !root.desked
        sourceComponent: TrackView {
            objectName: "effectStrip"
            desk: root
            rigName: root.editor.track === root.editor.document.caretTrack ? root.rigName : ""
            onRigRequested: root.rigRequested()
        }
    }

    Loader {
        id: inputs
        active: false
        sourceComponent: ConsoleInputs { desk: root }
    }
    Loader {
        id: chains
        active: false
        sourceComponent: ConsoleChainList { desk: root }
    }
    Loader {
        id: columnMenu
        active: false
        sourceComponent: AppMenu {
            id: column
            property int channel: 0
            property Item from: null
            AppMenuItem {
                text: qsTr("Open its inspector")
                onTriggered: root.inspectChannel(column.channel)
            }
            AppMenuItem {
                text: qsTr("Open in Track view")
                onTriggered: root.openInTrack(column.channel, 0)
            }
            AppMenuItem {
                text: qsTr("Add an effect…")
                enabled: !root.editor.full
                onTriggered: root.addAt(column.channel, column.from ?? root)
            }
            AppMenuItem {
                text: qsTr("Chain presets…")
                onTriggered: root.showPresets(column.from ?? root)
            }
            AppMenuItem {
                text: qsTr("Change icon…")
                enabled: column.channel >= 0
                onTriggered: root.editIcon(column.channel, column.from ?? root)
            }
            AppMenuItem {
                text: qsTr("Hide %1").arg(root.nameOf(column.channel))
                enabled: column.channel >= 0 && root.tracks.length > 1
                onTriggered: root.hideChannel(column.channel)
            }
        }
    }
    EffectPresetPopup {
        id: presets
        chainEditor: root.editor
    }
    function showPresets(from: Item) {
        presets.parent = from;
        presets.y = from === root ? 0 : from.height;
        presets.open();
    }
    function hideChannel(n: int) {
        hidden = hidden.concat(n);
        if (channel === n)
            select(tracks[0]);
    }

    Loader {
        id: addMenu
        active: false
        sourceComponent: EffectAddMenu { desk: root }
    }
    Loader {
        id: tileMenu
        active: false
        sourceComponent: EffectMenu { desk: root }
    }
    Loader {
        id: channelsMenu
        active: false
        sourceComponent: ChannelMenu { desk: root }
    }
    Loader {
        id: sheet
        active: false
        sourceComponent: EffectSheet { desk: root }
    }
    /// What the columns show, and how they stand (the button View).
    function showViewMenu(from: Item) {
        views.active = true;
        views.item.popup(from, 0, from.height);
    }
    Loader {
        id: views
        active: false
        sourceComponent: AppMenu {
            component Part: AppMenuItem {
                property bool last: chosen && Number(root.effectsShown) + Number(root.sendsShown) + Number(root.mixShown) < 2
                enabled: !last
            }
            Part {
                text: qsTr("Effects")
                chosen: root.effectsShown
                onTriggered: root.effectsShown = !root.effectsShown
            }
            Part {
                text: qsTr("Sends")
                chosen: root.sendsShown
                onTriggered: root.sendsShown = !root.sendsShown
            }
            Part {
                text: qsTr("Mix")
                chosen: root.mixShown
                onTriggered: root.mixShown = !root.mixShown
            }
            AppMenuItem {
                objectName: "consoleAutomationToggle"
                text: qsTr("Automation")
                chosen: root.automating
                enabled: root.channel >= 0 && root.count > 0
                onTriggered: root.automating = !root.automating
            }
            AppMenuSeparator {}
            AppMenuItem {
                text: qsTr("Fold the chains beside")
                enabled: root.sideTracks.length > 0
                onTriggered: root.sideTracks = []
            }
            AppMenuItem {
                text: qsTr("Turn off the peak lights")
                onTriggered: root.clearPeaks()
            }
            AppMenuSeparator {}
            AppMenuItem {
                text: qsTr("Find a channel…")
                onTriggered: root.findChannels()
            }
            AppMenuItem {
                text: qsTr("Move %1 left").arg(root.nameOf(root.channel))
                enabled: root.tracks.indexOf(root.channel) > 0
                onTriggered: root.moveChannel(-1)
            }
            AppMenuItem {
                text: qsTr("Move %1 right").arg(root.nameOf(root.channel))
                enabled: root.channel >= 0 && root.tracks.indexOf(root.channel) < root.tracks.length - 1
                onTriggered: root.moveChannel(1)
            }
            AppMenuItem {
                text: qsTr("Hide %1").arg(root.nameOf(root.channel))
                enabled: root.channel >= 0 && root.tracks.length > 1
                onTriggered: root.hideChannel(root.channel)
            }
            AppMenuItem {
                text: qsTr("Show all in score order")
                enabled: root.hidden.length > 0 || root.order.length > 0
                onTriggered: root.resetChannels()
            }
            AppMenuItem {
                text: qsTr("Unlink channels")
                enabled: root.linked.length > 0
                onTriggered: root.linked = []
            }
            AppMenuItem {
                text: qsTr("Follow the score cursor")
                chosen: root.editor.pinnedTrack < 0
                onTriggered: {
                    root.editor.pinnedTrack = -1;
                    root.editor.chain = "track";
                    root.hidden = [];
                }
            }
            AppMenuItem {
                text: qsTr("Channel layouts…")
                enabled: !!preferences.item
                onTriggered: layouts.open()
            }
        }
    }

    Popup {
        id: finder
        property var channels: []
        anchors.centerIn: Overlay.overlay
        width: Math.min(344, root.width)
        height: 314
        padding: 12
        focus: true
        onOpened: search.forceActiveFocus()
        function pick(n: int) {
            close();
            root.chooseTrack(n);
            root.changeMode(0);
            root.reveal();
        }
        background: Rectangle { radius: Theme.radiusCard; color: Theme.surface; border.color: Theme.line }
        contentItem: Column {
            spacing: 5
            Field {
                id: search
                width: parent.width
                placeholderText: qsTr("Channel name or number")
                Accessible.name: placeholderText
                Keys.onDownPressed: matches.incrementCurrentIndex()
                Keys.onUpPressed: matches.decrementCurrentIndex()
                onAccepted: {
                    if (matches.currentItem)
                        finder.pick(matches.currentItem.modelData);
                }
            }
            ListView {
                id: matches
                width: parent.width
                height: parent.height - search.height - 6
                clip: true
                model: {
                    const term = search.text.trim().toLowerCase();
                    return finder.channels.filter(n => !term || root.nameOf(n).toLowerCase().includes(term)
                        || (n >= 0 && String(n + 1) === term));
                }
                currentIndex: count > 0 ? 0 : -1
                ScrollBar.vertical: Scroll {}
                delegate: ConsoleButton {
                    required property int modelData
                    id: match
                    width: matches.width - 8
                    path: root.channelIcon(modelData)
                    solid: modelData >= 0
                    function changeIcon() {
                        if (modelData >= 0) {
                            const index = modelData;
                            finder.close();
                            root.editIcon(index, root);
                        }
                    }
                    Keys.onMenuPressed: changeIcon()
                    TapHandler {
                        enabled: match.solid
                        acceptedButtons: Qt.RightButton
                        onTapped: match.changeIcon()
                    }
                    checked: ListView.isCurrentItem
                    tint: root.hue(modelData)
                    text: (modelData >= 0 ? String(modelData + 1) + " · " : "") + root.nameOf(modelData)
                    onClicked: finder.pick(modelData)
                }
                PlainLabel {
                    anchors.centerIn: parent
                    visible: !matches.count
                    text: qsTr("No matching channels")
                    color: Theme.inkSoft
                }
            }
        }
    }
    Popup {
        id: layouts
        anchors.centerIn: Overlay.overlay
        width: Math.min(360, root.width)
        height: Math.min(320, entries.height + Theme.control + 36)
        padding: 12
        focus: true
        property var saved: []
        onAboutToShow: {
            try {
                const data = JSON.parse(preferences.item.layout || "[]");
                saved = Array.isArray(data) ? data.filter(row => row?.title && Array.isArray(row.tracks)) : [];
            } catch (e) {
                saved = [];
            }
            title.clear();
        }
        function save() {
            const name = title.text.trim();
            if (!name)
                return;
            const row = {title: name, tracks: Array.from(root.names), order: root.order, hidden: root.hidden,
                         effects: root.effectsShown, sends: root.sendsShown, mix: root.mixShown,
                         inspector: root.inspecting, side: root.inspectorWidth};
            saved = [row].concat(saved.filter(entry => entry.title !== name));
            preferences.item.layout = JSON.stringify(saved);
            title.clear();
        }
        function restore(row: var) {
            root.effectsShown = row.effects;
            root.sendsShown = row.sends;
            root.mixShown = row.mix;
            root.inspectorWidth = row.side;
            root.inspecting = row.inspector;
            root.resetChannels();
            if (JSON.stringify(row.tracks) === JSON.stringify(Array.from(root.names))) {
                root.order = row.order;
                root.hidden = row.hidden;
                if (root.hidden.includes(root.channel))
                    root.select(root.tracks[0]);
            }
            close();
        }
        background: Rectangle { radius: Theme.radiusCard; color: Theme.surface; border.color: Theme.line }
        contentItem: Column {
            spacing: 8
            Row {
                width: parent.width
                Field {
                    id: title
                    width: parent.width - Theme.tool * 2
                    placeholderText: qsTr("Layout name")
                    onAccepted: layouts.save()
                }
                ConsoleButton {
                    width: Theme.tool
                    path: Icons.save
                    hint: qsTr("Save channel layout")
                    enabled: title.text.trim().length > 0
                    onClicked: layouts.save()
                }
                ConsoleButton {
                    width: Theme.tool
                    path: Icons.close
                    hint: qsTr("Close")
                    onClicked: layouts.close()
                }
            }
            Flickable {
                width: parent.width
                height: Math.min(240, entries.height)
                clip: true
                contentHeight: entries.height
                ScrollBar.vertical: Scroll {}
                Column {
                    id: entries
                    width: parent.width
                    Repeater {
                        model: layouts.saved
                        Row {
                            required property var modelData
                            required property int index
                            width: entries.width
                            ConsoleButton {
                                width: parent.width - Theme.tool
                                text: parent.modelData.title
                                hint: qsTr("Restore channel layout")
                                onClicked: layouts.restore(parent.modelData)
                            }
                            ConsoleButton {
                                width: Theme.tool
                                path: Icons.trash
                                hint: qsTr("Delete layout")
                                onClicked: {
                                    const i = parent.index;
                                    layouts.saved = layouts.saved.filter((entry, pos) => pos !== i);
                                    preferences.item.layout = JSON.stringify(layouts.saved);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
