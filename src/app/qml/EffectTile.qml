// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect of the chain in the Track view (ADR-0484). The one chosen is wide:
// its drawing, which edits it, and as many of its controls as fit, the rest a
// click away. The others show their drawing and the control that matters most,
// or stand as a spine with their name where there is no room.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property var desk
    /// The room (ConsolePlan.track()), and the chain's editor.
    required property var laid
    required property EffectChainEditor chain
    required property int index
    required property int effectId
    required property string kind
    required property string name
    required property bool bypassed
    property color tint: Theme.accent
    property string chainPoint
    property MeterHub meters: null
    /// How it is called where there is little room.
    property string brief: name

    readonly property bool chosen: chain.open === index
    /// The track whose chain this is; -1 on a bus or the master.
    readonly property int ownTrack: chain.chain === "track" ? chain.track : -1
    readonly property bool low: laid.kind === "low"
    readonly property bool side: laid.kind === "side"
    readonly property bool slim: !chosen && laid.slim
    readonly property bool on: !bypassed
    readonly property color hue: on ? tint : Theme.faint
    readonly property bool reduces: ["compressor", "limiter", "multiband"].includes(kind)
    /// What draws it and turns it: the chain's editor while it is the one
    /// chosen, its own otherwise.
    readonly property EffectEditor editor: chosen ? chain : own.item ?? chain
    /// The keyboard came with the pointer: no ring.
    property bool byHand: false
    signal menuRequested(Item from)

    /// The value that tells most of the chosen effect: a ratio, a ceiling, a style,
    /// a decay or a time.
    readonly property string fact: {
        const values = chosen ? chain.openValues : [];
        const place = ({"compressor": 1, "limiter": 1, "saturation": 1, "reverb": 2, "delay": values[1] > 0 ? 1 : 0})[kind];
        return values[place] === undefined ? "" : chain.formatValue(place, values[place]);
    }

    function choose() {
        chain.current = index;
        chain.openId = effectId;
    }
    function turn() {
        chain.setBypassed(index, on);
    }
    /// Its controls in order, the ones that show first at the front.
    function controls(page: int): var {
        const e = root.editor;
        if (!e || e.open < 0)
            return [];
        const pages = kind === "eq" ? [page] : Array.from({length: e.openPages.length}, (_, i) => i);
        const all = [];
        for (const p of pages)
            for (const row of e.pageRows(p))
                all.push(...row);
        return all;
    }

    objectName: "effectCard"
    activeFocusOnTab: true
    onActiveFocusChanged: {
        if (!activeFocus)
            byHand = false;
    }
    Accessible.role: Accessible.ListItem
    Accessible.name: on ? qsTr("%1, effect %2 of %3").arg(name).arg(index + 1).arg(chain.count)
                        : qsTr("%1, effect %2 of %3, off").arg(name).arg(index + 1).arg(chain.count)
    Accessible.selected: chosen
    Accessible.onPressAction: choose()
    Keys.onPressed: event => {
        if (!root.activeFocus)
            return;
        const by = event.key === Qt.Key_Left ? -1 : event.key === Qt.Key_Right ? 1 : 0;
        if (by !== 0 && (event.modifiers & Qt.AltModifier)) {
            if (index + by >= 0 && index + by < chain.count)
                chain.move(index, index + by);
        } else if (by !== 0) {
            root.desk.stepTile(index + by);
        } else if (event.key === Qt.Key_Delete) {
            chain.remove(index);
        } else if (event.key === Qt.Key_Space) {
            chosen ? turn() : choose();
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            choose();
            root.desk.openSheet();
        } else if (event.key === Qt.Key_Menu) {
            root.menuRequested(root);
        } else {
            return;
        }
        event.accepted = true;
    }

    Loader {
        id: own
        active: !root.chosen && !root.slim
        sourceComponent: EffectChainEditor {
            document: root.chain.document
            chain: root.chain.chain
            pinnedTrack: root.ownTrack
            openId: root.effectId
            // Another song closes a view and lets go of its track; a tile that stays goes
            // on showing its effect.
            onDocumentChanged: {
                pinnedTrack = Qt.binding(() => root.ownTrack);
                openId = Qt.binding(() => root.effectId);
            }
        }
    }
    // The chain says so before it shows another song, which takes this tile and what
    // its bars have not kept yet.
    Connections {
        target: root.chain
        function onHistoryStepping() { own.item?.historyStepping(); }
    }

    Rectangle {
        id: shell
        anchors.fill: parent
        radius: 9
        color: root.chosen ? root.tint
             : over.hovered ? Qt.tint(Theme.surface, Theme.hover) : Theme.surface
        opacity: grip.dragging ? 0.35 : 1
        border.width: root.activeFocus && !root.byHand ? 2 : 0
        border.color: Theme.accentInk
        // The chosen one, under an edge of its channel's colour that follows
        // its corners.
        Rectangle {
            visible: root.chosen
            anchors.fill: parent
            anchors.topMargin: 2
            radius: 9
            color: Qt.tint(Theme.surface, Qt.alpha(Theme.accent, 0.07))
        }
    }
    HoverHandler { id: over }
    TapHandler {
        enabled: !root.chosen
        onTapped: root.choose()
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: root.menuRequested(null)
    }

    // ---- Its head: the switch, the name and what it is taken by -------------------------
    component Power: ConsoleButton {
        id: power
        objectName: "effectPower"
        path: Icons.power
        iconSize: Theme.scaled(root.low && !root.chosen ? 15 : 17)
        rounding: Theme.radiusSmall
        checked: root.on !== hold.comparing
        tint: Theme.bar
        hint: root.on ? qsTr("Turn %1 off; hold it to hear the difference").arg(root.name)
                      : qsTr("Turn %1 on; hold it to hear the difference").arg(root.name)
        background: Rectangle {
            radius: power.rounding
            color: power.checked ? Qt.tint(root.tint, Qt.alpha(Theme.ink, power.hovered ? 0.2 : 0)) : power.hovered ? Theme.hover : "transparent"
            border.width: power.visualFocus ? 2 : power.checked ? 0 : 1
            border.color: power.visualFocus ? Theme.accentInk : Theme.faint
        }
        onClicked: {
            if (hold.clicked())
                root.turn();
        }
        HoldToCompare {
            id: hold
            button: power
            meters: root.desk.meters
            channel: root.desk.channel
            effectId: root.effectId
        }
    }

    Power {
        id: power
        x: root.low && !root.chosen ? 5 : root.low ? body.leftWidth + 14 : root.slim ? (root.width - width) / 2 : 6
        y: root.low && !root.chosen ? (root.slim ? 5 : Theme.scaled(26)) : root.side && !root.chosen ? (parent.height - height) / 2 : 6
        width: Theme.scaled(root.low && !root.chosen ? 24 : 28)
        height: root.low && !root.chosen && !root.slim ? parent.height - y - 5 : Theme.scaled(root.low && !root.chosen ? 22 : 28)
        implicitHeight: height
    }
    EffectGrip {
        id: grip
        x: root.chosen && root.low ? power.x + power.width : 0
        width: root.slim ? parent.width : (root.chosen ? buttons.x : parent.width) - x
        height: root.slim ? parent.height : root.chosen ? Theme.scaled(36) : name.y + name.height + 2
        z: -1
        desk: root.desk
        effectId: root.effectId
        name: root.name
        tint: root.tint
        onPressed: {
            root.byHand = true;
            root.forceActiveFocus(Qt.MouseFocusReason);
        }
        onClicked: root.choose()
        onDoubleClicked: root.desk.openSheet()
    }
    PlainLabel {
        id: name
        readonly property bool beside: root.chosen || root.side
        visible: !root.slim
        x: beside ? power.x + power.width + 8 : 6
        y: root.side && !root.chosen ? (parent.height - height) / 2
           : root.chosen ? (root.low || subtitle.text.length === 0 ? 6 + (power.height - height) / 2 : 5)
           : root.low ? 5 : power.y + power.height + 4
        width: Math.max(0, (root.chosen ? buttons.x - 4 : root.side ? Math.min(parent.width * 0.42, x + Math.ceil(implicitWidthOf(root.brief)) + 2) : parent.width - 4) - x)
        height: Theme.scaled(root.low && !root.chosen ? 17 : 18)
        padding: 0
        text: (root.side && !root.chosen) || implicitWidthOf(root.name) > width ? root.brief : root.name
        function implicitWidthOf(words: string): real {
            return ruler.advanceWidth(words);
        }
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        font.pixelSize: root.chosen ? Theme.fontBody : Theme.fontSmall
        font.weight: Font.DemiBold
        color: root.on ? Theme.ink : Theme.inkSoft
        FontMetrics {
            id: ruler
            font: name.font
        }
    }
    PlainLabel {
        id: subtitle
        visible: root.chosen && !root.low && text.length > 0
        x: name.x
        y: name.y + name.height - 2
        width: name.width
        height: Theme.scaled(14)
        padding: 0
        text: !root.chosen ? "" : root.kind === "eq" ? qsTr("%n band(s)", "", face.item?.bands?.count ?? 0)
              : root.chain.openPreset || root.fact
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
    }
    // A spine reads downwards.
    PlainLabel {
        visible: root.slim
        readonly property int room: parent.height - power.y - power.height - (root.low ? 8 : 12)
        anchors.horizontalCenter: parent.horizontalCenter
        y: power.y + power.height + (root.low ? 3 : 6) + (room - height) / 2
        width: room
        height: Theme.scaled(16)
        padding: 0
        rotation: 90
        text: root.low ? root.brief : root.name
        elide: Text.ElideRight
        horizontalAlignment: root.low ? Text.AlignHCenter : Text.AlignLeft
        verticalAlignment: Text.AlignVCenter
        font.pixelSize: Theme.fontSmall
        font.weight: Font.DemiBold
        color: root.on ? Theme.ink : Theme.inkSoft
    }
    Row {
        id: buttons
        visible: root.chosen
        x: parent.width - width - 6
        y: 6
        spacing: 4
        ConsoleButton {
            id: rest
            readonly property int count: root.chosen ? body.all.length - body.shown : 0
            objectName: "effectOpen"
            visible: root.low || count > 0
            height: Theme.scaled(28)
            path: root.low ? Icons.expandWidth : ""
            text: root.low ? "" : qsTr("%1 more").arg(count)
            ink: hovered ? Theme.ink : Theme.inkSoft
            hint: qsTr("All the settings of %1").arg(root.name)
            onClicked: root.desk.openSheet()
        }
        ConsoleButton {
            id: preset
            objectName: "effectCardPresets"
            visible: !root.low && root.width >= Theme.scaled(300)
            height: Theme.scaled(28)
            path: Icons.chevronDown
            iconSize: 14
            trailing: true
            text: qsTr("Presets")
            ink: hovered ? Theme.ink : Theme.inkSoft
            hint: qsTr("Presets of %1").arg(root.name)
            background: Rectangle {
                radius: Theme.radiusSmall
                color: preset.down ? Theme.pressed : preset.hovered ? Qt.tint(Theme.hover, Theme.hover) : Theme.hover
                border.width: preset.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            onClicked: {
                presets.active = true;
                presets.item.open();
            }
        }
        ConsoleButton {
            id: more
            objectName: "effectMore"
            visible: !root.low
            width: Theme.scaled(26)
            height: Theme.scaled(28)
            path: Icons.more
            hint: qsTr("%1 menu").arg(root.name)
            onClicked: root.menuRequested(more)
        }
    }
    Loader {
        id: presets
        active: false
        sourceComponent: EffectPresetPopup {
            parent: preset
            y: preset.height + 2
            editor: root.chain
        }
    }

    // ---- What it does, and what turns it -------------------------------------------------------
    Item {
        id: body
        readonly property int leftWidth: root.low ? Math.max(Theme.scaled(70), Math.round(root.width * 0.34)) : 0
        readonly property int barHeight: Theme.scaled(root.low ? 25 : 28)
        readonly property int spacing: 4
        readonly property int cols: root.chosen ? root.laid.columns : 1
        readonly property var all: root.slim ? [] : root.controls(tabs.item?.page ?? -1)
        readonly property int shown: root.slim ? 0 : root.chosen ? Math.min(all.length, cols * root.laid.lines)
                                                   : root.low ? 0 : Math.min(all.length, root.side ? 1 : root.laid.bars)
        anchors.fill: parent
        visible: !root.slim

        Loader {
            id: face
            active: !root.slim && !(root.side && !root.chosen)
            x: root.chosen && root.low ? 6 : root.low ? Theme.scaled(24) + 10 : 6
            y: root.chosen ? (root.low ? 6 : Theme.scaled(28) + 12) : root.low ? Theme.scaled(26) : name.y + name.height + 6
            width: root.chosen && root.low ? body.leftWidth : root.width - x - (root.low ? 5 : 6)
            height: Math.max(0, root.low ? root.height - y - 6
                                : root.side ? Theme.scaled(136)
                                : bars.y - (tabs.active ? tabs.height + 6 : 0) - 6 - y)
            sourceComponent: EffectFace {
                editor: root.editor
                meters: root.chosen ? root.meters : null
                chainPoint: root.chainPoint
                tint: root.tint
                lit: bars.pointed
                // The others are chosen with a click, not turned by it.
                enabled: root.chosen
            }
        }
        Loader {
            id: tabs
            active: root.chosen && root.kind === "eq"
            visible: active && !root.low
            x: 6
            y: bars.y - height - 6
            width: root.width - 12
            height: active ? Theme.scaled(26) : 0
            sourceComponent: EffectTabs {
                editor: root.chain
                bands: face.item?.bands ?? null
                tint: root.tint
            }
        }
        Grid {
            id: bars
            property int pointed: -1
            readonly property real cell: (width - body.spacing * (columns - 1)) / columns
            x: root.chosen && root.low ? body.leftWidth + 14 : root.side && !root.chosen ? name.x + name.width + 8 : 6
            y: root.chosen ? (root.low ? Theme.scaled(28) + 10 : root.side ? face.y + face.height + 6 + (tabs.active ? tabs.height + 6 : 0)
                                                               : root.height - height - 6)
               : root.side ? (root.height - height) / 2 : root.height - height - 6
            width: root.width - x - 6
            columns: Math.max(1, Math.min(body.cols, Math.max(1, body.shown)))
            columnSpacing: body.spacing
            rowSpacing: body.spacing
            opacity: root.on ? 1 : 0.6
            Repeater {
                model: body.shown
                Item {
                    id: cell
                    required property int index
                    readonly property var parameter: body.all[index]
                    readonly property bool caption: !root.chosen && !root.side
                    width: bars.cell
                    height: body.barHeight + (caption ? Theme.scaled(17) : 0)
                    PlainLabel {
                        visible: cell.caption
                        width: parent.width
                        height: Theme.scaled(16)
                        padding: 0
                        text: cell.parameter?.name ?? ""
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                    }
                    EffectBar {
                        id: control
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: body.barHeight
                        editor: root.editor
                        parameter: cell.parameter ?? ({})
                        wordless: cell.caption
                        tint: root.tint
                        lit: (face.item?.touched ?? -1) >= 0 && face.item.touched === place
                        onPointedChanged: {
                            if (pointed)
                                bars.pointed = place;
                            else if (bars.pointed === place)
                                bars.pointed = -1;
                        }
                    }
                }
            }
        }
    }
    // What it takes off, along its foot.
    Loader {
        active: root.reduces && root.meters !== null
        objectName: "effectReduction"
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1
        x: 8
        width: parent.width - 16
        height: 2
        sourceComponent: ReductionMeter {
            line: true
            hub: root.meters
            point: root.chain.reductionPoint(root.chainPoint)
            effectId: root.effectId
            colour: Theme.solo
        }
    }
    DropArea {
        id: target
        anchors.fill: parent
        keys: ["consoleEffect"]
        readonly property bool after: root.side ? drag.y > height / 2 : drag.x > width / 2
        onDropped: drop => root.desk.dropInsert(drop.source, root.desk.channel, root.index + (after ? 1 : 0))
        Rectangle {
            visible: target.containsDrag
            x: root.side || !target.after ? 0 : target.width - 2
            y: root.side && target.after ? target.height - 2 : 0
            width: root.side ? parent.width : 2
            height: root.side ? 2 : parent.height
            color: Theme.accentInk
        }
    }
}
