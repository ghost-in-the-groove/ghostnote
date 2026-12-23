// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App
import QtCore

FocusScope {
    id: root
    required property var panel
    required property EffectChainEditor editor
    required property MeterHub meters
    property string trackName
    property string rigName
    signal rigRequested()

    property int mode: 0
    property bool effectsShown: true
    property bool sendsShown: true
    property bool mixShown: true
    property bool inspecting: false
    signal clearPeaks()
    property int inspectorWidth: Theme.scaled(324)
    property bool automating: false
    property bool pinBuses: true
    property bool pinMaster: true
    property int density: 0
    property var linked: []
    property var order: []
    property var hidden: []
    property int expanded: 0
    // Keep view state outside the recycled delegates. Zero folds all inserts in a rack.
    property var sideTracks: []
    property var sideEffects: ({})
    readonly property real sideWidth: Math.max(0, Math.min(2 * pitch, strips.width - pitch))
    readonly property bool sidesVisible: effectsShown && (mixShown || sendsShown) && sideWidth >= Theme.scaled(114)
    readonly property bool currentSide: sidesVisible && sideTracks.includes(channel)
    readonly property alias backend: mixer
    readonly property var names: editor.document ? editor.document.trackNames : []
    readonly property var colours: editor.document ? editor.document.trackColours : []
    readonly property int count: names.length
    readonly property int channel: editor.chain === "track" ? Math.max(0, editor.track)
                                   : editor.chain === "reverb" ? -1 : editor.chain === "delay" ? -2 : -3
    readonly property int pitch: Theme.scaled([96, 82, 118][density])
    readonly property bool pinned: pinBuses && bank.width >= pitch * 6
    readonly property bool fixedMaster: pinMaster && bank.width >= pitch * 4
    readonly property var fixedChannels: (pinned ? [-1, -2] : []).concat(fixedMaster ? [-3] : [])
    readonly property var tracks: {
        const list = (order.length === count ? order : Array.from({length: count}, (_, i) => i))
                      .filter(i => !hidden.includes(i));
        return list.concat(pinned ? [] : [-1, -2], fixedMaster ? [] : [-3]);
    }
    readonly property bool narrow: width < Theme.scaled(1130)
    readonly property bool overlay: width < inspectorWidth + 3 * pitch
    readonly property bool compact: bank.height < Theme.scaled(210)
    readonly property int toolHeight: Theme.toolSmall + 6
    /// Has the keyboard when what had it in the panel goes (WindowKeyboard): the
    /// panel's keys go on working, and nothing typed lands in the score.
    readonly property Item keyboardRest: rest
    clip: true

    Item { id: rest }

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
            if (panel.atBottom && panel.docked && panel.height >= Theme.scaled(465))
                panel.heightChosen(Theme.scaled(420));
            panel.revealPartRequested();
        }
        forceActiveFocus(Qt.MouseFocusReason);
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
            if (overlay)
                inspecting = false;
            if (!effectsShown || (!mixShown && !sendsShown))
                sideTracks = [];
            effectsShown = true;
            if (!mixShown && !sendsShown)
                mixShown = true;
            if (panel.atBottom && panel.docked && panel.height < Theme.scaled(360))
                panel.heightChosen(Theme.scaled(420));
            if (!sideTracks.includes(n))
                sideTracks = sideTracks.concat(n);
            if (editor.document.caretTrack === n)
                panel.revealPartRequested();
        }
        forceActiveFocus(Qt.ShortcutFocusReason);
        Qt.callLater(reveal);
    }
    function setSideEffect(n: int, id: int) {
        const next = Object.assign({}, sideEffects);
        next[n] = id;
        sideEffects = next;
    }
    function openCurrent() {
        if (editor.count && editor.current < 0)
            editor.current = 0;
        editor.openId = editor.currentId;
    }
    function makeRoom() {
        if (panel.atBottom && panel.docked && panel.height < Theme.scaled(270))
            panel.heightChosen(Theme.scaled(400));
    }
    function inspect(n: int, row: int) {
        makeRoom();
        select(n);
        editor.current = row;
        openCurrent();
        inspecting = true;
    }
    function changeMode(next: int) {
        mode = next;
        if (next === 1)
            editor.openId = 0;
        else if (next === 2 || inspecting)
            openCurrent();
    }
    function dropInsert(src: var, destination: int, slot: int) {
        // The edit can remove the dragged delegate. Let Qt finish the drop first.
        Qt.callLater(mixer.transfer, src.origin, src.identity, destination, slot, src.copying);
    }
    function showAdded(row: int) {
        if (currentSide) {
            editor.current = row;
            setSideEffect(channel, editor.currentId);
            if (inspecting)
                openCurrent();
        } else {
            inspect(channel, row);
        }
    }
    function addAt(n: int, button: Item) {
        select(n);
        addMenu.popup(button, 0, button.height);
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
    function findChannels(bus: int) {
        finder.source = bus;
        finder.channels = bus === -1 || bus === -2 ? mixer.senders(bus)
            : Array.from({length: count}, (_, i) => i).concat([-1, -2, -3]);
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
    function reveal() {
        const i = tracks.indexOf(channel);
        if (strips.item && i >= 0 && strips.item.count > i) {
            strips.item.forceLayout();
            strips.item.positionViewAtIndex(i, ListView.Contain);
        }
    }
    // How the console shows a song stays with it (SongMemory): it is there
    // after another tab, another song, or a track that came or went.
    property bool restoring: true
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
        restoring = false;
        return kept;
    }
    function keepView() {
        if (!restoring)
            mixer.keepView({automating: automating, mode: mode, channel: channel, order: order, hidden: hidden,
                            linked: linked, sides: sideTracks, sideEffects: sideEffects});
    }
    onModeChanged: keepView()
    onOrderChanged: keepView()
    onHiddenChanged: keepView()
    onLinkedChanged: keepView()
    onSideEffectsChanged: keepView()
    onChannelChanged: {
        expanded = 0;
        keepView();
        Qt.callLater(reveal);
    }
    onTracksChanged: Qt.callLater(reveal)
    onSideWidthChanged: Qt.callLater(reveal)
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
        else if (!inspecting && mode === 0)
            editor.openId = 0;
        Qt.callLater(reveal);
    }
    Component.onCompleted: {
        const kept = restoreView();
        // An effect asked for from elsewhere shows, whatever showed before.
        const fits = kept.channel === channel && (kept.mode === (editor.open >= 0 ? 2 : 1) || kept.mode === 0);
        if (fits)
            mode = kept.mode;
        else if (editor.chain !== "track" && editor.open < 0)
            mode = 1;
        if (mode === 0 && editor.open >= 0)
            inspecting = true;
        if (channel >= 0 && panel.docked && panel.atBottom)
            panel.revealPartRequested();
    }
    Connections {
        target: root.editor
        ignoreUnknownSignals: true
        function onChainRequested() { root.changeMode(1); }
        function onInspectorRequested() {
            if (root.mode === 0 && root.editor.open >= 0)
                root.inspect(root.channel, root.editor.open);
        }
        function onOpenChanged() {
            if (root.mode !== 0)
                root.mode = root.editor.open < 0 ? 1 : 2;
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
            property bool pinned: true
            property bool master: true
            property int size: 0
            property int side: 324
            property string layout: ""
        }
        onLoaded: {
            root.effectsShown = item.inserts;
            root.sendsShown = item.sends;
            root.mixShown = item.mix;
            root.pinBuses = item.pinned;
            root.pinMaster = item.master;
            root.density = Math.max(0, Math.min(2, item.size));
            root.inspectorWidth = Math.max(260, Math.min(560, item.side));
            item.inserts = Qt.binding(() => root.effectsShown);
            item.sends = Qt.binding(() => root.sendsShown);
            item.mix = Qt.binding(() => root.mixShown);
            item.pinned = Qt.binding(() => root.pinBuses);
            item.master = Qt.binding(() => root.pinMaster);
            item.size = Qt.binding(() => root.density);
            item.side = Qt.binding(() => root.inspectorWidth);
        }
    }
    Keys.onPressed: event => {
        if (Window.window?.activeFocusItem instanceof TextInput)
            return;
        if (event.key === Qt.Key_C && event.modifiers === (Qt.ControlModifier | Qt.AltModifier)) {
            findChannels(0);
            event.accepted = true;
            return;
        }
        if (event.modifiers)
            return;
        if (mode === 0 && event.key === Qt.Key_R && channel >= 0) {
            if (!event.isAutoRepeat)
                toggleSide(channel);
        } else if (mode === 0 && event.key === Qt.Key_Escape && currentSide) {
            toggleSide(channel);
        } else if (mode === 0 && (event.key === Qt.Key_Left || event.key === Qt.Key_Right)) {
            walk(event.key === Qt.Key_Left ? -1 : 1);
        } else if (event.key === Qt.Key_I && mode === 0) {
            if (!inspecting)
                makeRoom();
            inspecting = !inspecting;
        } else if (event.key === Qt.Key_A && mode === 0 && channel >= 0 && count) {
            automating = !automating;
        } else if (mode === 0 && channel >= 0 && (event.key === Qt.Key_M || event.key === Qt.Key_S)) {
            selectedMix.toggle(event.key === Qt.Key_M ? "mute" : "solo");
        } else if (event.key >= Qt.Key_1 && event.key <= Qt.Key_3 && (event.key !== Qt.Key_3 || editor.count)) {
            changeMode(event.key - Qt.Key_1);
        } else {
            return;
        }
        event.accepted = true;
    }
    Flickable {
        id: toolbar
        width: parent.width
        height: root.toolHeight
        contentWidth: Math.max(width, left.width + right.width + 16)
        contentHeight: height
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.HorizontalFlick
        clip: true
        // As the row of tabs above: a bar says that there is more, and a wheel
        // turned either way goes to it.
        ScrollBar.horizontal: Scroll {
            implicitHeight: 4
            padding: 0
        }
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => {
                const turned = event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x;
                const last = Math.max(0, toolbar.contentWidth - toolbar.width);
                toolbar.contentX = Math.max(0, Math.min(last, toolbar.contentX - turned / 2));
            }
        }
        Row {
            id: left
            x: 4
            y: 3
            spacing: 3
            Repeater {
                model: [qsTr("Console"), qsTr("Chain"), qsTr("Editor")]
                ConsoleButton {
                    required property int index
                    required property string modelData
                    text: !root.narrow || root.mode === index ? modelData : ""
                    hint: modelData
                    path: [Icons.effectSliders, Icons.rig, Icons.knob][index]
                    checked: root.mode === index
                    enabled: index !== 2 || root.editor.count > 0
                    onClicked: root.changeMode(index)
                }
            }
            Rectangle { width: 1; height: Theme.toolSmall; color: Theme.line }
            Repeater {
                model: root.mode === 0 ? [qsTr("Effects"), qsTr("Sends"), qsTr("Mix")] : []
                ConsoleButton {
                    required property int index
                    required property string modelData
                    path: [Icons.knob, Icons.rigOutput, Icons.effectSliders][index]
                    text: root.narrow ? "" : modelData
                    hint: modelData
                    checked: [root.effectsShown, root.sendsShown, root.mixShown][index]
                    enabled: !checked || Number(root.effectsShown) + Number(root.sendsShown) + Number(root.mixShown) > 1
                    onClicked: {
                        if (index === 0)
                            root.effectsShown = !root.effectsShown;
                        if (index === 1)
                            root.sendsShown = !root.sendsShown;
                        if (index === 2)
                            root.mixShown = !root.mixShown;
                    }
                }
            }
            ConsoleButton {
                objectName: "consoleSideToggle"
                visible: root.mode === 0
                enabled: root.channel >= 0 && root.count > 0
                path: Icons.panelRight
                checked: root.currentSide
                text: enabled ? (root.narrow ? "" : qsTr("Side") + " ")
                      + String(root.channel + 1).padStart(2, "0") + "  R" : ""
                hint: enabled ? qsTr("Side effects rack for %1 (R)").arg(root.nameOf(root.channel))
                              : qsTr("Choose a track to open its effects")
                onClicked: root.toggleSide(root.channel)
            }
            ConsoleButton {
                objectName: "consoleAutomationToggle"
                visible: root.mode === 0
                path: Icons.lanes
                text: root.narrow ? "" : hint
                hint: qsTr("Automation")
                checked: root.automating
                enabled: root.channel >= 0 && root.count > 0
                onClicked: root.automating = !root.automating
            }
        }
        Row {
            id: right
            x: toolbar.contentWidth - width - 4
            y: 3
            spacing: 3
            ConsoleButton {
                visible: root.mode === 0
                path: Icons.search
                hint: qsTr("Find channel (Ctrl+Alt+C)")
                onClicked: root.findChannels(0)
            }
            ConsoleButton {
                visible: root.mode === 0
                path: Icons.trackDensity
                hint: qsTr("Arrange channels")
                onClicked: arrange.popup(this, 0, height)
            }
            ConsoleButton {
                visible: root.mode === 0
                enabled: root.editor.ready
                path: Icons.open
                text: root.width > Theme.scaled(1440) ? hint : ""
                hint: qsTr("Chain presets")
                onClicked: presets.open()
                EffectPresetPopup {
                    id: presets
                    y: parent.height
                    chainEditor: root.editor
                }
            }
            ConsoleButton {
                objectName: "consoleInspectorToggle"
                visible: root.mode === 0
                checked: root.inspecting
                text: root.narrow ? "" : qsTr("Inspector")
                hint: qsTr("Inspector (I)")
                path: Icons.panelRight
                onClicked: {
                    if (!root.inspecting)
                        root.makeRoom();
                    root.inspecting = !root.inspecting;
                }
            }
            Repeater {
                model: root.panel.atBottom && root.panel.docked ? [qsTr("Compact"), qsTr("Normal"), qsTr("Expanded")] : []
                ConsoleButton {
                    required property int index
                    required property string modelData
                    path: [Icons.roomLess, Icons.panelBottom, Icons.roomMore][index]
                    hint: modelData
                    checked: index === (root.panel.height < 270 ? 0 : root.panel.height < 465 ? 1 : 2)
                    onClicked: {
                        if (index === 0) {
                            root.inspecting = false;
                            root.automating = false;
                        }
                        root.panel.heightChosen(Theme.scaled([240, 420, 580][index]));
                    }
                }
            }
        }
    }

    Loader {
        id: lane
        y: toolbar.height
        width: bank.width
        height: active ? Math.min(Theme.scaled(138), (root.height - y) * 0.46) : 0
        active: root.mode === 0 && root.automating && root.channel >= 0 && root.count > 0
        sourceComponent: ConsoleAutomation { desk: root }
    }
    Item {
        id: bank
        y: lane.y + lane.height
        width: root.width - (root.overlay ? 0 : inspector.width)
        height: Math.max(0, root.height - y)
        visible: root.mode === 0
        Loader {
            id: strips
            width: parent.width - buses.width
            height: parent.height
            active: bank.visible
            sourceComponent: ListView {
                id: list
                model: root.tracks
                orientation: ListView.Horizontal
                keyNavigationEnabled: false
                onWidthChanged: Qt.callLater(root.reveal)
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                // Tab reaches the strip past the edge, which has to be made.
                cacheBuffer: root.pitch
                reuseItems: true
                ScrollBar.horizontal: Scroll {}
                delegate: ConsoleStrip {
                    required property int modelData
                    channel: modelData
                    width: root.pitch + (sideOpen ? root.sideWidth : 0)
                    height: list.height
                    desk: root
                    ListView.onPooled: live = false
                    ListView.onReused: live = true
                }
                Component.onCompleted: Qt.callLater(root.reveal)
            }
        }
        Row {
            id: buses
            anchors.right: parent.right
            height: parent.height
            Repeater {
                model: bank.visible ? root.fixedChannels : []
                ConsoleStrip {
                    required property int modelData
                    channel: modelData
                    desk: root
                    width: root.pitch
                    height: bank.height
                }
            }
        }
    }
    Loader {
        id: inspector
        anchors.right: parent.right
        y: toolbar.height
        width: active ? Math.min(root.width, root.inspectorWidth) : 0
        height: Math.max(0, root.height - y)
        active: root.mode === 0 && root.inspecting
        sourceComponent: ConsoleInspector { desk: root }
    }
    Loader {
        y: toolbar.height
        width: parent.width
        height: Math.max(0, parent.height - y)
        active: root.mode !== 0
        sourceComponent: EffectChain {
            objectName: "effectStrip"
            editor: root.editor
            meters: root.meters
            trackName: root.nameOf(root.channel)
            rigName: root.editor.track === root.editor.document.caretTrack ? root.rigName : ""
            onRigRequested: root.rigRequested()
        }
    }

    AppMenu {
        id: addMenu
        AppMenuItem {
            text: qsTr("Paste effect")
            enabled: mixer.canPaste && !root.editor.full
            onTriggered: {
                if (mixer.pasteEffect(root.channel))
                    root.showAdded(root.editor.count - 1);
            }
        }
        Instantiator {
            model: root.editor.kinds
            delegate: AppMenuItem {
                required property var modelData
                text: modelData.name
                enabled: !root.editor.full
                onTriggered: {
                    if (root.editor.add(modelData.kind))
                        root.showAdded(root.editor.current);
                }
            }
            onObjectAdded: (index, object) => addMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => addMenu.removeItem(object)
        }
    }
    AppMenu {
        id: arrange
        AppMenuItem {
            text: qsTr("Fold all side racks")
            enabled: root.sideTracks.length > 0
            onTriggered: root.sideTracks = []
        }
        AppMenuItem {
            text: qsTr("Previous track (←)")
            onTriggered: root.walk(-1)
        }
        AppMenuItem {
            text: qsTr("Next track (→)")
            onTriggered: root.walk(1)
        }
        AppMenuItem {
            text: qsTr("Reset all peaks")
            onTriggered: root.clearPeaks()
        }
        AppMenuItem {
            text: qsTr("Pin master")
            chosen: root.pinMaster
            onTriggered: root.pinMaster = !root.pinMaster
        }
        AppMenuItem {
            text: qsTr("Pin returns")
            chosen: root.pinBuses
            onTriggered: root.pinBuses = !root.pinBuses
        }
        AppMenuItem {
            text: qsTr("Channel width · %1").arg(root.pitch)
            onTriggered: root.density = (root.density + 1) % 3
        }
        AppMenuItem {
            text: qsTr("Move left")
            enabled: root.tracks.indexOf(root.channel) > 0 && root.channel >= 0
            onTriggered: root.moveChannel(-1)
        }
        AppMenuItem {
            text: qsTr("Move right")
            enabled: root.tracks.indexOf(root.channel) < root.count - root.hidden.length - 1 && root.channel >= 0
            onTriggered: root.moveChannel(1)
        }
        AppMenuItem {
            text: qsTr("Hide %1").arg(root.nameOf(root.channel))
            enabled: root.channel >= 0 && root.count - root.hidden.length > 1
            onTriggered: {
                root.hidden = root.hidden.concat(root.channel);
                root.select(root.tracks[0]);
            }
        }
        AppMenuItem {
            text: qsTr("Show all in score order")
            onTriggered: root.resetChannels()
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
            text: qsTr("Unlink channels")
            enabled: root.linked.length > 0
            onTriggered: root.linked = []
        }
        AppMenuItem {
            text: qsTr("Channel layouts")
            enabled: !!preferences.item
            onTriggered: layouts.open()
        }
    }

    Popup {
        id: finder
        property int source: 0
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
                placeholderText: finder.source === -1 || finder.source === -2
                    ? qsTr("Inputs to %1").arg(root.nameOf(finder.source)) : qsTr("Channel name or number")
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
                         density: root.density, inspector: root.inspecting, side: root.inspectorWidth,
                         master: root.pinMaster, buses: root.pinBuses};
            saved = [row].concat(saved.filter(entry => entry.title !== name));
            preferences.item.layout = JSON.stringify(saved);
            title.clear();
        }
        function restore(row: var) {
            root.effectsShown = row.effects;
            root.sendsShown = row.sends;
            root.mixShown = row.mix;
            root.density = row.density;
            root.inspectorWidth = row.side;
            root.inspecting = row.inspector;
            root.pinMaster = row.master;
            root.pinBuses = row.buses;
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
