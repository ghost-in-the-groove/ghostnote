// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtCore as Core
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    required property real position
    property Item toolbarHost
    /// The kit's tools, and how tight the header they are in is (HeadTools).
    readonly property alias controls: toolbar
    property int tight: 0
    property real toolRoom: 10000
    signal audition(int midi)
    /// The groups of microphones of the sampled kit that plays, and a fader of one moving.
    property var microphones: []
    signal microphoneMoved(int controller, int level)
    property int chosen: -1
    property int preset: 0
    property int design: 0
    property int variation: 42
    property bool editing: false
    property bool mirrored: false
    property bool labels: false
    property bool showNext: true
    property bool showKeys: true
    property bool showPattern: true
    property bool follow: true
    property int flashed: -1
    readonly property alias editor: kit
    readonly property int page: chosen < 0 ? (kit.padsFirst ? 1 : 0) : chosen
    readonly property int track: document ? document.caretTrack : -1
    /// The colours of what sounds and of what comes next.
    readonly property color lit: kit.padsFirst ? "#ffd08a" : "#bb9cff"
    readonly property color next: "#6ee2cb"
    readonly property bool playing: position >= 0
    readonly property var catalog: {
        const rows = {};
        for (const stroke of kit.strokes)
            rows[stroke.code] = stroke;
        return rows;
    }
    readonly property int selected: groupOf(variation)
    readonly property var pieces: {
        const ids = [];
        for (const row of kit.strokes) {
            const id = groupOf(row.code);
            if (!ids.includes(id))
                ids.push(id);
        }
        const common = [42, 38, 36, 35, 50, 47, 45, 43, 41, 49, 57, 51, 52, 55, 54, 56];
        return common.filter(id => ids.includes(id)).concat(ids.filter(id => !common.includes(id)));
    }
    readonly property var options: {
        const rows = kit.strokes.filter(row => groupOf(row.code) === selected
            && (row.used || row.source || row.code === variation || ![29, 31, 126].includes(row.code)));
        return rows.sort((a, b) => (a.code === 44 ? 6 : a.order) - (b.code === 44 ? 6 : b.order));
    }
    readonly property var litPieces: {
        const hits = kit.active.map(code => targetOf(code));
        if (flashed >= 0)
            hits.push(targetOf(flashed));
        return hits;
    }
    readonly property var nextPieces: {
        const next = kit.pattern[kit.currentStep + 1];
        return showNext && next ? next.codes.map(code => targetOf(code)) : [];
    }

    function targetOf(code: int): int {
        const piece = catalog[code]?.piece ?? code;
        return piece === 99 || piece === 102 ? 56 : piece;
    }
    function groupOf(code: int): int {
        return code === 44 ? 42 : targetOf(code);
    }
    function pieceTitle(piece: int): string {
        if (piece === 35 && page === 0)
            return qsTr("Second kick pedal");
        if (piece === 42)
            return qsTr("Hi-hat");
        if (piece === 63)
            return qsTr("High conga");
        return kit.label(piece);
    }
    function strokeTitle(code: int): string {
        switch (code) {
        case 42: return qsTr("Closed");
        case 92: return qsTr("Half-open");
        case 46: return qsTr("Open");
        case 44: return qsTr("Pedal");
        case 38: return qsTr("Centre");
        case 51: return qsTr("Bow");
        case 53: case 127: return qsTr("Bell");
        case 93: return qsTr("Edge");
        case 94: case 95: case 96: case 97: case 98: return qsTr("Choke");
        case 111: case 117: case 118: case 120: case 122: case 123: return qsTr("Return");
        case 112: return qsTr("Roll");
        case 113: return qsTr("Hand");
        case 62: case 78: case 80: case 87: case 104: case 106: case 109: return qsTr("Muted");
        case 105: case 107: case 108: case 110: return qsTr("Slap");
        case 63: case 79: case 81: return qsTr("Open");
        case 101: return qsTr("Tip");
        default: return code === selected ? qsTr("Hit") : kit.label(code);
        }
    }
    function keyFor(index: int): string {
        return options[index]?.code === 44 ? "P" : String(index + 1);
    }
    function symbol(code: int): string {
        if (code === 46)
            return Icons.strokeOpen;
        if (code === 92)
            return Icons.strokeHalf;
        if (code === 44)
            return Icons.strokePedal;
        if ([53, 91, 127].includes(code))
            return Icons.strokeDiamond;
        if ([37, 42, 49, 51, 52, 55, 57, 59, 93].includes(code))
            return Icons.close;
        return Icons.strokeHead;
    }

    function chooseLane() {
        if (!follow || playing || !kit.choices.length)
            return;
        const id = kit.choices[0];
        variation = kit.active.find(code => targetOf(code) === id) ?? id;
    }
    function selectPiece(id: int) {
        variation = id;
        preview();
    }
    function preview() {
        flashed = variation;
        fade.restart();
        audition(variation);
    }
    function play(code: int) {
        if (page < 2 && !activeFocus)
            forceActiveFocus(Qt.MouseFocusReason);
        variation = code;
        preview();
        if (editing && !playing) {
            kit.hit(code);
            variation = code;
        }
    }
    function selectStep(index: int) {
        if (playing)
            return;
        const code = variation;
        kit.goToStep(index);
        if (editing)
            play(code);
    }
    function shortcut(event: var): int {
        if (page > 1 || (event.modifiers & ~Qt.KeypadModifier))
            return -1;
        if (event.key === Qt.Key_P && selected === 42)
            return 44;
        const index = event.key - Qt.Key_1;
        return index >= 0 && index < options.length && options[index].code !== 44
            ? options[index].code : -1;
    }
    Keys.onShortcutOverride: event => event.accepted = shortcut(event) >= 0
    Keys.onPressed: event => {
        const code = shortcut(event);
        if (code >= 0) {
            event.accepted = true;
            if (!event.isAutoRepeat)
                play(code);
        }
    }
    /// Starts at what the track plays: a kit's hi-hat, or the first piece of
    /// a table of hand percussion.
    function settle() {
        variation = kit.active[0] ?? kit.strokes.find(row => row.used)?.code ?? 42;
        if (!kit.padsFirst && !kit.active.includes(variation))
            variation = 42;
    }
    onTrackChanged: {
        chosen = -1;
        editing = false;
        variation = 42;
        flashed = -1;
        // Once the kit is this track's.
        Qt.callLater(root.settle);
    }
    onFollowChanged: chooseLane()
    Component.onCompleted: settle()
    // Keep view preferences between tracks, but always open in audition mode.
    Loader {
        active: MixerStyle.remember
        sourceComponent: Core.Settings {
            category: "PercussionView"
            property int preset: 0
            property int design: 0
            property bool mirrored: false
            property bool labels: false
            property bool showNext: true
            property bool showKeys: true
            property bool showPattern: true
            property bool follow: true
        }
        onLoaded: {
            root.preset = Math.max(0, Math.min(2, item.preset));
            root.design = Math.max(0, Math.min(2, item.design));
            root.mirrored = item.mirrored;
            root.labels = item.labels;
            root.showNext = item.showNext;
            root.showKeys = item.showKeys;
            root.showPattern = item.showPattern;
            root.follow = item.follow;
            item.preset = Qt.binding(() => root.preset);
            item.design = Qt.binding(() => root.design);
            item.mirrored = Qt.binding(() => root.mirrored);
            item.labels = Qt.binding(() => root.labels);
            item.showNext = Qt.binding(() => root.showNext);
            item.showKeys = Qt.binding(() => root.showKeys);
            item.showPattern = Qt.binding(() => root.showPattern);
            item.follow = Qt.binding(() => root.follow);
        }
    }
    Timer { id: fade; interval: 165; onTriggered: root.flashed = -1 }
    PercussionEditor {
        id: kit
        document: root.document
        position: root.position
        onLaneChanged: root.chooseLane()
        onHitsChanged: {
            if (root.follow && !root.playing && kit.choices.length
                && kit.active.some(code => root.targetOf(code) === kit.choices[0]))
                root.chooseLane();
        }
    }
    Connections {
        target: root.document
        function onPercussionRequested() {
            root.chosen = 2;
        }
    }

    // LowerPanel hosts the same controls in its header.
    Flickable {
        id: localBar
        width: parent.width
        height: root.toolbarHost ? 0 : Theme.panelRow
        contentWidth: toolbar.width
        visible: !root.toolbarHost
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        Rectangle {
            z: -1
            width: Math.max(localBar.width, localBar.contentWidth)
            height: localBar.height
            color: Theme.bar
        }
    }
    PercussionControls {
        id: toolbar
        pane: root
        parent: root.toolbarHost ?? localBar.contentItem
        anchors.verticalCenter: parent.verticalCenter
        tight: root.tight
        most: root.toolRoom
    }
    Loader {
        y: localBar.height
        width: parent.width
        height: Math.max(0, parent.height - y)
        clip: true
        sourceComponent: root.page < 2 ? stage : root.page === 2 ? map : mixer
    }
    Component {
        id: stage
        PercussionStage { pane: root }
    }
    Component {
        id: map
        PercussionMap {
            editor: kit
            playing: root.playing
            onStrike: code => root.play(code)
        }
    }
    Component {
        id: mixer
        Item {
            PercussionMicrophones {
                id: volumes
                width: parent.width
                editor: kit
                microphones: root.microphones
                onMoved: (controller, level) => root.microphoneMoved(controller, level)
            }
            PercussionMixer {
                anchors { fill: parent; topMargin: volumes.height }
                editor: kit
                playing: root.playing
            }
        }
    }
}
