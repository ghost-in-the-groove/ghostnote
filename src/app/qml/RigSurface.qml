// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs as Dialogs
import Ghostnote.App
import "RigLayout.js" as Layout

FocusScope {
    id: root
    required property RigEditor editor
    required property var workspace
    property bool grid: true
    property real zoom: 1
    property real panX: 0
    property real panY: 0
    readonly property real room: Math.max(50, height - 58)
    property var points: ({})
    property var devices: ({})
    property var nodes: []
    property var cables: []
    property int moving: -2
    property point start
    property point dragPoint
    property int highlighted: -1
    property int insertion: -1
    property point dropPoint
    property bool automatic: true
    property bool dragged: false
    property bool unrestricted: false
    property var undoLayout: []
    property var redoLayout: []
    property string identity: ""
    property var chosen: null

    function remember() {
        return {
            identity: identity,
            points: points,
            grid: grid,
            zoom: zoom,
            x: panX,
            y: panY,
            automatic: automatic
        };
    }
    /// Keeps the layout with the editor, which outlives the surface.
    function keepLayout() {
        if (identity && editor)
            editor.keepLook(identity, "layout", remember());
    }
    function recall(view) {
        if (identity !== view.identity || nodes.some(n => !view.points[n.id]))
            return
        points = view.points;
        grid = view.grid;
        zoom = view.zoom;
        panX = view.x;
        panY = view.y;
        automatic = view.automatic;
    }
    function keep() {
        undoLayout = undoLayout.slice(-29).concat([remember()]);
        redoLayout = [];
    }
    function history(back: bool) {
        const source = back ? undoLayout : redoLayout;
        if (!source.length)
            return;
        const destination = back ? redoLayout : undoLayout;
        destination.push(remember());
        recall(source.pop());
    }
    function setPoint(block: int, x: real, y: real) {
        const copy = Object.assign({}, points);
        copy[block] = {
            x: x,
            y: y
        };
        points = copy;
        automatic = false;
    }
    function nudge(block: int, dx: real, dy: real) {
        keep();
        setPoint(block, points[block].x + dx, points[block].y + dy);
    }
    function center(box) {
        panX = width / 2 - box.x * zoom;
        panY = room / 2 - box.y * zoom;
    }
    function fit() {
        if (!nodes.length)
            return;
        const box = Layout.bounds(nodes, points);
        zoom = Layout.fitted(box, width, room);
        center(box);
    }
    function pack(initial: bool) {
        if (!nodes.length || width <= 0 || height <= 0)
            return;
        const packed = Layout.arrange(nodes, width, room, grid, initial ? 0 : zoom);
        points = packed.points;
        if (initial)
            zoom = packed.fit;
        center(packed.box);
        automatic = initial;
    }
    function arrange() {
        keep();
        pack(false);
    }
    function restore() {
        keep();
        grid = true;
        pack(true);
    }
    function scaleAt(next: real, x: real, y: real) {
        next = Math.max(0.08, Math.min(2.5, next));
        panX = x - (x - panX) * next / zoom;
        panY = y - (y - panY) * next / zoom;
        zoom = next;
        automatic = false;
    }
    function scaleBy(factor: real) {
        scaleAt(zoom * factor, width / 2, room / 2);
    }
    function resize() {
        // The view can be unloaded between the resize and the deferred layout.
        if (automatic && editor && editor.freeView && visible)
            pack(true);
    }
    onWidthChanged: Qt.callLater(resize)
    onHeightChanged: Qt.callLater(resize)

    function sync() {
        if (!editor || !editor.freeView || !editor.hasRig || cards.count !== editor.count)
            return;
        const key = editor.lookKey();
        const ends = {
            "0": input,
            "-1": output
        };
        const items = [input];
        for (let i = 0; i < cards.count; ++i) {
            const card = cards.itemAt(i);
            if (!card)
                return;
            ends[card.block] = card;
            items.push(card);
        }
        items.push(output);
        const next = items.map(card => ({
                    id: card.block,
                    kind: card.kind,
                    w: card.width,
                    h: card.height
                }));
        const rearranged = key !== identity || next.length !== nodes.length || next.some((n, i) => n.id !== nodes[i].id || n.kind !== nodes[i].kind || n.w !== nodes[i].w);
        const structural = rearranged || next.some(n => devices[n.id] !== ends[n.id]);
        const wires = editor.surfaceCables();
        if (structural || wires.length !== cables.length || wires.some((c, i) => c.from !== cables[i].from || c.to !== cables[i].to || c.sourcePort !== cables[i].sourcePort || c.targetPort !== cables[i].targetPort))
            cables = wires;
        if (!structural)
            return;
        devices = ends;
        nodes = next;
        // Moves made by hand stay undoable while the same blocks stand.
        if (rearranged) {
            undoLayout = [];
            redoLayout = [];
        }
        // A rig laid out before comes back as it was left.
        let unseen = false;
        if (identity !== key) {
            keepLayout();
            identity = key;
            const kept = editor.keptLook(key, "layout");
            unseen = kept.identity !== key;
            if (!unseen) {
                points = kept.points;
                grid = kept.grid;
                zoom = kept.zoom;
                panX = kept.x;
                panY = kept.y;
                automatic = kept.automatic;
            }
        }
        if (unseen || automatic) {
            pack(true);
        } else {
            const copy = Object.assign({}, points)
            let added = -2
            // A new one stands between those before and after it in the signal, which
            // the input and the output end.
            for (let i = 0; i < nodes.length; ++i) {
                const n = nodes[i]
                if (copy[n.id])
                    continue
                const from = copy[nodes[i - 1].id]
                const to = copy[nodes.find((m, at) => at > i && copy[m.id]).id]
                copy[n.id] = Layout.vacant(nodes, copy, n.id, n, (from.x + to.x) / 2, (from.y + to.y) / 2, grid)
                added = n.id
            }
            points = copy
            if (added > 0)
                reveal(added)
        }
    }

    function cableAt(p: point, except: int): int {
        const x = (p.x - panX) / zoom;
        const y = (p.y - panY) / zoom;
        for (let i = 0; i < wires.count; ++i) {
            const cable = wires.itemAt(i);
            if (cable && cables[i].from !== except && cables[i].to !== except && cable.near(x, y, 10 / zoom))
                return i;
        }
        return -1;
    }
    function beginMove(item, p: point) {
        if (!points[item.block])
            return;
        item.select();
        item.forceActiveFocus();
        start = p;
        dragged = false;
        const at = points[item.block];
        dragPoint = Qt.point(at.x, at.y);
        moving = item.block;
    }
    function moveTo(p: point, modifiers: int) {
        if (moving === -2 || !points[moving])
            return;
        if (!dragged && Math.hypot(p.x - start.x, p.y - start.y) < 4)
            return;
        dragged = true;
        unrestricted = !!(modifiers & Qt.AltModifier)
        const snap = grid && !unrestricted;
        const at = points[moving];
        dragPoint = Qt.point(Layout.snap(at.x + (p.x - start.x) / zoom, snap), Layout.snap(at.y + (p.y - start.y) / zoom, snap));
        highlighted = moving > 0 && !(modifiers & Qt.AltModifier) ? cableAt(p, moving) : -1;
    }
    function cancelMove() {
        moving = -2;
        dragged = false;
        highlighted = -1;
    }
    function endMove() {
        if (moving !== -2 && dragged) {
            const block = moving;
            const point = dragPoint;
            if (highlighted < 0 || editor.patchCable(highlighted, "", block)) {
                keep();
                const target = unrestricted ? point : Layout.vacant(nodes, points, block, devices[block].dimensions, point.x, point.y, grid)
                setPoint(block, target.x, target.y);
            }
        }
        cancelMove();
    }
    function reveal(block: int) {
        const card = devices[block]
        const pos = points[block]
        if (!pos)
            return
        const dx = Math.min(width / 2, (card ? card.width / 2 : 80) * zoom + 12)
        const dy = Math.min(room / 2, (card ? card.height / 2 : 80) * zoom + 28)
        const x = pos.x * zoom + panX
        const y = pos.y * zoom + panY
        panX += Math.min(width - dx, Math.max(dx, x)) - x
        panY += Math.min(room - dy, Math.max(dy, y)) - y
    }
    function insertAt(p: point, cable: int) {
        if (editor.full)
            return;
        insertion = cable;
        dropPoint = Qt.point(Layout.snap((p.x - panX) / zoom, grid), Layout.snap((p.y - panY) / zoom, grid));
        catalog.x = Math.max(0, Math.min(width - catalog.width, p.x));
        catalog.y = Math.max(0, Math.min(height - catalog.height, p.y));
        catalog.open();
    }
    function add(kind: string) {
        const added = insertion >= 0 ? editor.patchCable(insertion, kind, 0) : editor.addAfterCurrent(kind);
        if (!added)
            return;
        const at = Layout.vacant(nodes, points, editor.currentId, Layout.size(kind), dropPoint.x, dropPoint.y, grid)
        setPoint(editor.currentId, at.x, at.y)
        reveal(editor.currentId)
        if (kind === "capture" || kind === "cabinet") {
            editor.openId = editor.currentId;
            chooseFile(kind === "capture");
        }
    }
    function options(item, x: real, y: real) {
        if (item.terminal) {
            endpoint(item.block);
            return;
        }
        item.select();
        chosen = item;
        const p = item.mapToItem(root, x, y);
        menu.popup(root, p.x, p.y);
    }
    function inspect() {
        workspace.inspect();
    }
    function chooseFile(capture: bool) {
        fileDialog.capture = capture;
        fileDialog.block = editor.openId;
        fileDialog.open();
    }
    function endpoint(block: int) {
        if (block === 0)
            workspace.trim();
        else
            workspace.effectsRequested();
    }

    objectName: "rigSurface"
    focus: true
    clip: true
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Free rig")
    // While there is a move of its own to undo or redo, the keys are the
    // view's; else they are the window's, which undoes in the song. Only the
    // item with the keyboard is asked, so a block asks here.
    function claims(event): bool {
        return (event.matches(StandardKey.Undo) && undoLayout.length > 0) || (event.matches(StandardKey.Redo) && redoLayout.length > 0);
    }
    Keys.onShortcutOverride: event => event.accepted = claims(event)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Escape) {
            workspace.expanded = false;
        } else if (event.key === Qt.Key_Plus || event.key === Qt.Key_Insert) {
            insertAt(Qt.point(width / 2, room / 2), -1);
        } else if (event.key === Qt.Key_G && event.modifiers === Qt.NoModifier) {
            grid = !grid;
        } else if (event.matches(StandardKey.Undo) && undoLayout.length) {
            history(true);
        } else if (event.matches(StandardKey.Redo) && redoLayout.length) {
            history(false);
        } else {
            return;
        }
        event.accepted = true;
    }
    HeldDrag {
        held: root.moving !== -2
        history: root.editor
        onEscaped: root.cancelMove()
        onStepping: root.cancelMove()
    }
    Component.onCompleted: Qt.callLater(sync)
    Component.onDestruction: keepLayout()
    Connections {
        target: root.editor
        function onRigSynced() {
            Qt.callLater(root.sync);
        }
    }

    Rectangle {
        anchors.fill: parent
        color: "#121619"
    }
    Image {
        visible: root.grid
        source: "../rig/grid.png"
        fillMode: Image.Tile
        readonly property real pitch: 24 * root.zoom
        x: (root.panX % pitch) - pitch * 1.5
        y: (root.panY % pitch) - pitch * 1.5
        width: (root.width + 3 * pitch) / root.zoom
        height: (root.height + 3 * pitch) / root.zoom
        scale: root.zoom
        transformOrigin: Item.TopLeft
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        hoverEnabled: true
        cursorShape: pressed ? Qt.ClosedHandCursor : root.highlighted >= 0 ? Qt.PointingHandCursor : Qt.OpenHandCursor
        property point down
        property point origin
        onPressed: mouse => {
            root.forceActiveFocus();
            down = Qt.point(mouse.x, mouse.y);
            origin = Qt.point(root.panX, root.panY);
            if (mouse.button === Qt.RightButton)
                root.insertAt(down, root.cableAt(down, -2));
        }
        onPositionChanged: mouse => {
            if (!pressed) {
                root.highlighted = root.cableAt(Qt.point(mouse.x, mouse.y), -2);
            } else if (pressedButtons & (Qt.LeftButton | Qt.MiddleButton)) {
                root.panX = origin.x + mouse.x - down.x;
                root.panY = origin.y + mouse.y - down.y;
                root.automatic = false;
            }
        }
        onExited: root.highlighted = -1
        onReleased: mouse => {
            if (mouse.button === Qt.LeftButton && Math.hypot(mouse.x - down.x, mouse.y - down.y) < 4) {
                const cable = root.cableAt(down, -2);
                if (cable >= 0)
                    root.insertAt(down, cable);
            }
        }
        onDoubleClicked: mouse => root.insertAt(Qt.point(mouse.x, mouse.y), -1)
        onWheel: wheel => root.scaleAt(root.zoom * Math.pow(1.12, wheel.angleDelta.y / 120), wheel.x, wheel.y)
    }

    Item {
        x: root.panX
        y: root.panY
        scale: root.zoom
        transformOrigin: Item.TopLeft
        Repeater {
            id: wires
            model: root.cables
            delegate: RigCable {
                required property var modelData
                required property int index
                source: root.devices[modelData.from] ?? null
                target: root.devices[modelData.to] ?? null
                sourcePort: modelData.sourcePort
                targetPort: modelData.targetPort
                lit: index === root.highlighted
            }
        }
        RigHardware {
            id: input
            surface: root
            block: 0
            kind: "input"
            name: qsTr("Input")
        }
        Repeater {
            id: cards
            model: root.editor
            onItemAdded: Qt.callLater(root.sync)
            onItemRemoved: Qt.callLater(root.sync)
            delegate: RigHardware {
                required property int effectId
                required property int index
                required property var model
                block: effectId
                surface: root
                row: index
                kind: model.kind
                name: model.name
                bypassed: model.bypassed
            }
        }
        RigHardware {
            id: output
            surface: root
            block: -1
            kind: "output"
            name: qsTr("Output")
        }
    }

    RigCatalog {
        id: catalog
        editor: root.editor
        onPicked: kind => root.add(kind)
    }
    Dialogs.FileDialog {
        id: fileDialog
        property bool capture: false
        property int block: 0
        nameFilters: capture ? [qsTr("Neural Amp Modeler (*.nam)")] : [qsTr("Impulse responses (*.wav)")]
        onAccepted: {
            if (root.editor.openId === block)
                root.editor.files.choose(0, selectedFile);
        }
    }

    AppMenu {
        id: menu
        AppMenuItem {
            text: qsTr("Edit block")
            onTriggered: root.inspect()
        }
        AppMenuItem {
            text: root.chosen?.bypassed ? qsTr("Enable") : qsTr("Bypass")
            onTriggered: root.chosen?.toggle()
        }
        AppMenuItem {
            text: qsTr("Add parallel path")
            onTriggered: root.editor.addPathAroundCurrent()
        }
        AppMenuItem {
            text: qsTr("Reset controls")
            onTriggered: root.editor.resetOpen()
        }
        AppMenuItem {
            text: qsTr("Remove block")
            iconPath: Icons.trash
            onTriggered: {
                if (root.chosen)
                    root.editor.remove(root.chosen.row);
            }
        }
    }
}
