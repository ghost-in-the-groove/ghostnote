// SPDX-License-Identifier: AGPL-3.0-or-later
// One column of the mixing console (ADR-0484): the channel's number and its
// switch, its effects, its sends, its pan and its fader, and its name under
// them. Every measure comes from the console's plan, so that the columns line
// up; what does not fit a short panel is dropped by the plan, never overlapped.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root
    required property var desk
    required property int channel
    property bool live: true
    readonly property ConsolePlan plan: desk.plan
    readonly property bool track: channel >= 0
    readonly property string point: track ? "track:" + channel : channel === -1 ? "reverb" : channel === -2 ? "delay" : "master"
    readonly property color hue: desk.hue(channel)
    /// The hue under what is on, and over it.
    readonly property color wash: Qt.alpha(hue, 0.19)
    readonly property color bright: Qt.tint(Theme.ink, Qt.alpha(hue, 0.55))
    readonly property bool selected: desk.channel === channel
    readonly property bool linked: desk.linked.includes(channel)
    readonly property string name: desk.nameOf(channel)
    /// Its number, or the way it is on.
    readonly property string code: track ? String(channel + 1).padStart(2, "0")
                                         : channel === -3 ? "OUT" : "FX " + (-channel)
    readonly property bool sideOpen: track && desk.sidesVisible && desk.sideTracks.includes(channel)
    readonly property int sideId: {
        const saved = desk.sideEffects[channel];
        return saved === 0 || inserts.some(e => e.effectId === saved) ? saved : inserts[0]?.effectId ?? 0;
    }
    readonly property bool tiny: plan.low
    /// The pointer is over it, or it is the one chosen: its small arrows show.
    readonly property bool lit: pointer.hovered || selected
    // A return's fader is kept in an effect of its chain, which is no insert to switch.
    readonly property var switched: inserts.filter(e => !e.fader)
    readonly property bool allOff: switched.length > 0 && switched.every(e => e.off)
    /// No effect of it is heard now, whatever its own switch says.
    readonly property bool silenced: allOff || (desk.dry && channel !== -3)
    /// Not heard: muted, or another track is alone.
    readonly property bool quiet: track && ((mix.mute ?? false) || (backendSoloing && !(mix.solo ?? false)))
    readonly property bool backendSoloing: desk.backend.soloing
    property var mix: ({})
    /// The chain's effects; `rows` has the same, one row each.
    property var inserts: []
    property real gain: 0
    /// The first equaliser of a track, whose curve shows under it.
    readonly property int curveId: track ? inserts.find(e => e.kind === "eq")?.effectId ?? 0 : 0
    /// The effect of its chain that shows its quick controls, 0 for none.
    readonly property int quickId: selected && !sideOpen && !plan.icons
                                   && inserts.some(e => e.effectId === desk.expanded) ? desk.expanded : 0
    /// How its chain goes into the height the console gives it.
    property var chain: ({row: 23, gap: 2, curve: 0, plus: 21, height: 0, more: 0, shown: 0, quick: 0})
    /// What the hand does to this channel's mix (ChannelMix).
    readonly property alias hand: channelMix
    /// What is to its left, and its own left and right margins.
    readonly property int inner: plan.columnWidth - 9

    objectName: "consoleChannel" + channel
    width: plan.columnWidth + (sideOpen ? plan.besideWidth : 0)
    color: Qt.tint(track ? Theme.bar : Theme.surface, Qt.alpha(hue, selected ? 0.14 : linked ? 0.09 : track ? 0.045 : 0.04))
    clip: true

    function fitChain() {
        chain = plan.chain(inserts.length, curveId > 0 ? 1 : 0, quickId > 0);
    }
    function updateChannel() {
        if (!live || !desk)
            return;
        const next = desk.backend.inserts(channel);
        if (next.length !== inserts.length || next.some((e, i) => e.effectId !== inserts[i].effectId
                || e.off !== inserts[i].off || e.kind !== inserts[i].kind || e.name !== inserts[i].name)) {
            inserts = next;
            fitChain();
            syncRows(next);
        }
        if (track)
            mix = desk.backend.channelMix(channel);
        else
            gain = channelMix.returnGain(channel);
    }
    // Only what changed: an insert that stays keeps the keyboard, the hand on
    // it and its menu.
    function syncRows(next: var) {
        for (let i = rows.count - 1; i >= 0; --i) {
            const id = rows.get(i).effectId;
            if (!next.some(e => e.effectId === id))
                rows.remove(i);
        }
        for (let i = 0; i < next.length; ++i) {
            const row = {effectId: next[i].effectId, kind: next[i].kind, name: next[i].name, off: next[i].off};
            let at = i;
            while (at < rows.count && rows.get(at).effectId !== row.effectId)
                ++at;
            if (at === rows.count) {
                rows.insert(i, row);
            } else {
                if (at !== i)
                    rows.move(at, i, 1);
                rows.set(i, row);
            }
        }
    }
    /// The keyboard to the insert at `row`, or the last one; with none, to the
    /// panel.
    function focusInsert(row: int) {
        const item = stackedInserts.itemAt(Math.min(row, stackedInserts.count - 1));
        if (item)
            item.takeKeyboard();
        else
            desk.keyboardRest.forceActiveFocus();
    }
    function revealInsert(item: Item) {
        Qt.callLater(() => {
            if (!item)
                return;
            stack.forceLayout();
            const top = item.mapToItem(stack, 0, 0).y;
            rack.contentY = Math.max(0, Math.min(rack.contentHeight - rack.height,
                Math.max(Math.min(rack.contentY, top), top + item.height - rack.height)));
        });
    }
    // Written into the automation while it is armed, kept in the mix otherwise.
    function change(field: string, value: real) {
        if (desk.writeControl(channel, field, value, true))
            channelMix.cancel();
        else
            channelMix.commit(field, value);
    }
    ListModel { id: rows }
    ChannelMix {
        id: channelMix
        document: root.desk.editor.document
        channel: root.channel
        linked: root.desk.linked
    }
    Component.onCompleted: {
        updateChannel();
        fitChain();
    }
    onChannelChanged: {
        if (rack)
            rack.contentY = 0;
        updateChannel();
    }
    onLiveChanged: updateChannel()
    onQuickIdChanged: fitChain()
    onSideOpenChanged: {
        if (rack)
            rack.contentY = 0;
    }
    Connections {
        target: root.plan
        function onChanged() { root.fitChain(); }
    }
    // Out of sight it reads nothing, and what changed as it shows.
    onVisibleChanged: {
        if (visible)
            updateChannel();
    }
    Connections {
        target: root.desk.backend
        enabled: root.visible
        function onChanged() { root.updateChannel(); }
    }
    Connections {
        target: root.desk
        function onWritingStopped() {
            if (root.channel === root.desk.channel)
                channelMix.rebound();
        }
    }
    HoverHandler { id: pointer }

    // Blank areas select the part, and open its inspector with a double click.
    // Controls above this area take their own gestures.
    ConsoleButton {
        id: ground
        anchors.fill: parent
        hint: root.name
        focusPolicy: Qt.NoFocus
        Accessible.ignored: true
        ToolTip.visible: false
        background: null
        onTriggered: link => root.desk.chooseTrack(root.channel, link)
        onDoubleClicked: root.desk.inspectChannel(root.channel)
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: root.desk.stripMenu(root.channel, null)
        }
    }
    DropArea {
        id: anywhere
        anchors.fill: parent
        keys: ["consoleEffect"]
        onDropped: drop => root.desk.dropInsert(drop.source, root.channel, root.inserts.length)
    }

    component Name: ConsoleButton {
        id: name
        small: true
        rounding: 0
        textSize: Theme.fontSmall
        text: root.desk.shortName(root.name, width - 5, textSize, true)
        hint: root.track ? qsTr("%1 · Double-click for its inspector · Ctrl+click to link channels").arg(root.name)
                         : qsTr("%1 · Double-click for its inspector").arg(root.name)
        Accessible.name: root.name
        checked: root.selected || root.linked
        tint: root.hue
        wash: "transparent"
        inkOn: Qt.tint(Theme.ink, Qt.alpha(root.hue, 0.35))
        onTriggered: link => root.desk.chooseTrack(root.channel, link)
        onDoubleClicked: root.desk.inspectChannel(root.channel)
        Keys.onReturnPressed: root.desk.inspectChannel(root.channel)
        Keys.onEnterPressed: root.desk.inspectChannel(root.channel)
        Keys.onMenuPressed: root.desk.stripMenu(root.channel, name)
    }

    Rectangle {
        id: header
        x: 1
        y: 2
        width: parent.width - 1
        height: root.plan.headerHeight - 2
        color: root.tiny ? Qt.alpha(root.hue, root.selected || root.linked ? 0.34 : 0.14)
             : pointer.hovered && !root.selected ? Qt.alpha(Theme.ink, 0.04) : "transparent"
        ConsoleButton {
            id: title
            objectName: "consoleSelect" + root.channel
            visible: !root.tiny
            height: parent.height
            width: parent.width - bypass.width - drawer.width
            small: true
            rounding: 0
            textSize: Theme.fontSmall
            text: root.sideOpen ? root.code + "  " + root.name : root.code
            solid: root.track
            path: root.desk.channelIcon(root.channel)
            checked: root.selected || root.linked
            tint: root.hue
            wash: root.wash
            inkOn: root.bright
            focusPolicy: Qt.NoFocus
            hint: low.hint
            // Its name at the foot is what the keyboard and screen readers reach.
            Accessible.ignored: true
            onTriggered: link => root.desk.chooseTrack(root.channel, link)
            onDoubleClicked: root.desk.inspectChannel(root.channel)
        }
        Name {
            id: low
            visible: root.tiny
            height: parent.height
            width: parent.width - bypass.width
        }
        ConsoleButton {
            id: bypass
            objectName: "consoleBypass" + root.channel
            anchors.right: drawer.left
            width: 22
            height: parent.height
            small: true
            rounding: 0
            text: "FX"
            hint: root.allOff ? qsTr("Turn on every effect of %1").arg(root.name)
                              : qsTr("Turn off every effect of %1").arg(root.name)
            checked: enabled && !root.silenced
            tint: root.hue
            wash: root.wash
            inkOn: root.bright
            ink: Theme.inkSoft
            enabled: root.switched.length > 0
            struck: root.allOff
            onClicked: root.desk.backend.bypass(root.channel, !root.allOff)
        }
        ConsoleButton {
            id: drawer
            objectName: "consoleDrawer" + root.channel
            anchors.right: parent.right
            small: true
            rounding: 0
            iconSize: 14
            width: visible ? 19 : 0
            visible: root.track && !root.tiny && root.desk.effectsShown
            opacity: root.lit || root.sideOpen || activeFocus ? 1 : 0
            height: parent.height
            path: Icons.chevronRight
            contentItem.rotation: root.sideOpen ? 180 : 0
            hint: root.sideOpen ? qsTr("Fold effects for %1 (R)").arg(root.name)
                                : qsTr("Show effects beside %1 (R)").arg(root.name)
            onClicked: root.desk.toggleSide(root.channel)
        }
    }

    // Its effects beside it: a board of their own from the header to the name.
    Rectangle {
        visible: root.sideOpen
        x: root.plan.columnWidth - 1
        y: root.plan.headerHeight
        width: root.plan.besideWidth
        height: parent.height - y - root.plan.footerHeight
        color: Theme.bar
        border.color: Qt.alpha(root.hue, 0.35)
    }
    Flickable {
        id: rack
        x: root.sideOpen ? root.plan.columnWidth + 3 : 5
        y: root.plan.headerHeight + (root.sideOpen ? 4 : 1)
        width: root.sideOpen ? root.plan.besideWidth - 9 : root.inner
        height: root.sideOpen ? root.height - y - root.plan.footerHeight - 4
                              : Math.max(0, root.chain.height - 1)
        visible: root.desk.effectsShown
        opacity: root.quiet ? 0.42 : 1
        contentHeight: stack.height
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height
        clip: interactive
        Flow {
            id: stack
            width: rack.width
            spacing: root.plan.icons ? 1 : root.sideOpen ? 2 : 0
            // While there is room for them, seen or not: a panel that folds or
            // closes keeps its columns, and opens again without making them.
            Repeater {
                id: stackedInserts
                model: root.desk.effectsShown ? rows : []
                ConsoleInsert {
                    required property int index
                    required property int effectId
                    required property string kind
                    required property string name
                    required property bool off
                    strip: root
                    row: index
                    effect: ({effectId: effectId, kind: kind, name: name, off: off})
                    visible: root.sideOpen || index < root.chain.shown
                }
            }
            ConsoleButton {
                id: rest
                objectName: "consoleRest" + root.channel
                visible: !root.sideOpen && root.chain.shown < root.inserts.length
                width: Theme.scaled(19)
                height: width
                small: true
                rounding: 3
                text: "+" + (root.inserts.length - root.chain.shown)
                background: Rectangle {
                    radius: 3
                    color: rest.hovered ? Theme.pressed : Theme.hover
                }
                hint: qsTr("See the %1 effects of %2").arg(root.inserts.length).arg(root.name)
                onClicked: root.desk.showChain(root, rest)
            }
            ConsoleButton {
                id: plus
                objectName: "consoleAdd" + root.channel
                visible: !rest.visible
                width: root.plan.icons ? Theme.scaled(19) : stack.width
                height: root.plan.icons ? width : root.sideOpen ? Theme.scaled(28) : root.chain.plus
                small: true
                rounding: 3
                iconSize: 14
                iconInk: hovered ? Theme.ink : root.lit ? Theme.inkSoft : Theme.faint
                textSize: Theme.fontSmall
                text: root.sideOpen ? qsTr("Add an effect") : ""
                path: Icons.plus
                hint: qsTr("Add an effect to %1").arg(root.name)
                enabled: root.desk.editor.ready && root.inserts.length < root.desk.editor.most
                onClicked: root.desk.addAt(root.channel, plus)
            }
        }
        ScrollBar.vertical: Scroll {
            visible: root.sideOpen && rack.interactive
            implicitWidth: 4
            padding: 0
        }
    }
    // A chain longer than its column scrolls in it, and says how much is out of
    // sight; a click goes to it.
    ConsoleButton {
        id: more
        objectName: "consoleMore" + root.channel
        readonly property bool end: rack.contentY >= rack.contentHeight - rack.height - 2
        readonly property int step: Math.max(1, root.chain.row + root.chain.gap)
        readonly property int above: Math.round(rack.contentY / step)
        readonly property int below: Math.max(0, root.inserts.length - above - Math.floor((rack.height + 2) / step))
        visible: !root.sideOpen && root.desk.effectsShown && root.chain.more > 0
        x: 1
        y: rack.y + rack.height
        width: root.plan.columnWidth - 1
        height: root.chain.more
        small: true
        rounding: 0
        iconSize: 12
        path: end ? Icons.chevronUp : Icons.chevronDown
        text: end ? qsTr("%1 more").arg(above) : below > 0 ? qsTr("%1 more").arg(below) : qsTr("more")
        ink: Qt.tint(Theme.ink, Qt.alpha(root.hue, 0.45))
        hint: end ? qsTr("%n effect(s) further up", "", above)
                  : below > 0 ? qsTr("%n effect(s) further down", "", below) : qsTr("Add an effect, further down")
        onClicked: {
            glide.to = Math.max(0, Math.min(rack.contentHeight - rack.height,
                rack.contentY + (end ? -1 : 1) * Math.max(20, rack.height - 20)));
            glide.restart();
        }
        NumberAnimation {
            id: glide
            target: rack
            property: "contentY"
            duration: Theme.calm
            easing.type: Easing.OutCubic
        }
    }

    Item {
        id: sends
        x: 5
        y: root.plan.headerHeight + root.plan.effectsHeight
        width: root.inner
        height: root.plan.sendsHeight
        visible: height > 0
        opacity: root.quiet ? 0.42 : 1
        Repeater {
            model: root.track && sends.height > 0 ? ["reverb", "delay"] : []
            ConsoleSend {
                required property int index
                strip: root
                brief: !root.plan.roomy
                x: root.plan.roomy ? 0 : index * (width + 2)
                y: root.plan.roomy ? index * height : 0
                width: root.plan.roomy ? parent.width : (parent.width - 2) / 2
                height: root.plan.roomy ? Theme.scaled(26) : parent.height - (root.tiny ? 1 : 2)
            }
        }
        // What comes into a return, at a glance.
        Loader {
            active: !root.track && root.channel !== -3 && sends.height > 0
            anchors.fill: parent
            sourceComponent: ConsoleGlance { strip: root }
        }
    }

    Item {
        id: mixing
        x: 5
        y: sends.y + sends.height
        width: root.inner
        height: root.plan.mixHeight
        visible: height > 0
        Loader {
            id: balance
            width: parent.width
            height: !root.track ? 0 : Theme.scaled(root.tiny ? 14 : 35)
            active: root.track && mixing.height > 0
            opacity: root.quiet ? 0.42 : 1
            sourceComponent: ConsolePan { strip: root }
        }
        ConsoleSwitches {
            id: switches
            strip: root
            y: balance.height + (root.tiny ? 1 : 0)
            width: root.plan.tall ? parent.width : Theme.scaled(36)
            height: root.track ? Theme.scaled(20) : 0
            visible: height > 0
            textSize: root.plan.tall ? Theme.fontSmall : Theme.fontCaption
        }
        ConsoleFader {
            strip: root
            lying: !root.plan.tall
            opacity: root.quiet ? 0.42 : 1
            readonly property int beside: lying && root.track ? switches.width + 3 : 0
            x: beside + (lying ? 0 : (parent.width - width) / 2)
            width: lying ? parent.width - beside : Math.min(parent.width, Theme.scaled(92))
            y: lying ? parent.height - height : switches.y + switches.height + 3
            height: lying ? Theme.scaled(root.tiny ? 20 : 37) : Math.max(0, parent.height - y)
        }
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: root.plan.footerHeight
        visible: height > 0
        color: Qt.alpha(root.hue, root.selected || root.linked ? 0.34 : 0.14)
        Name {
            objectName: "consoleName" + root.channel
            width: parent.width
            height: parent.height - 3
        }
        Rectangle { width: parent.width; height: 3; color: root.hue; anchors.bottom: parent.bottom }
    }
    Rectangle { width: 1; height: parent.height; color: Theme.line }
    Rectangle { width: parent.width; height: 2; color: root.hue }
    Rectangle {
        anchors.fill: parent
        visible: anywhere.containsDrag || root.insertOver
        color: "transparent"
        border.width: 2
        border.color: root.hue
    }
    /// An effect is held over one of its inserts.
    property bool insertOver: false
}
