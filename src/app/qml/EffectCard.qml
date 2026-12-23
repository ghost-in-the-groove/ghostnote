// SPDX-License-Identifier: AGPL-3.0-or-later
// The card of one effect (ADR-0413), the same in the strip of a chain and in a
// rig's (ADR-0441): the switch, the name, the menu, the macros, the lights and
// the door to its full view. It reads a row of an EffectEditor and says what
// the user did through signals; where the card sits, what its menu holds and
// where a dragged card goes are the strip's.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: card

    objectName: "effectCard"

    /// What the card reads and writes: the strip's editor, and the card's row.
    required property EffectEditor editor
    /// The card's place in the strip it is shown in, and its row of the editor
    /// (the two are the same in a chain; a rig's strip shows its blocks
    /// section by section).
    required property int index
    required property int row
    required property string kind
    required property string name
    required property bool bypassed
    required property bool moves
    required property bool audible
    required property int effectId
    required property var macros
    /// The name of the file this block misses, when one does (ADR-0447): the
    /// card says "Missing: name" and the sound goes past it.
    property string missingName: ""

    /// What the strip says of itself: a full view is open (the cards fold to
    /// small ones), the cards have room for their macros, the colour of its
    /// track, and the room between two cards, where the line from the card
    /// before runs.
    property bool viewing: false
    property bool faces: false
    property color tint: Theme.accent
    property int gap: 20
    /// The card being dragged elsewhere dims.
    property bool dimmed: false
    /// The window's meters, whether they show, and the point a card's
    /// reduction is read from; none, no meter shows.
    property MeterHub meters: null
    property bool metering: false
    property string chainPoint
    /// A rig's block says what it costs and whether it clipped (ADR-0441, section
    /// 8); the Effects tab's cards leave them empty.
    property string costText
    property string costTip
    property bool clipped: false
    property string clipTip

    readonly property bool current: card.editor.current === row
    readonly property bool opened: card.editor.openId === effectId

    /// The card asks for its menu, under `anchor` or at the pointer for none.
    signal clipCleared
    signal menuRequested(Item anchor)
    /// A drag of the card began, moved to `sceneX` (in the window) or ended.
    signal dragBegan()
    signal dragMoved(real sceneX)
    signal dragEnded()

    function openMenu() {
        card.menuRequested(moreButton);
    }

    radius: Theme.radiusCard
    color: card.current ? Theme.accentWash : Theme.surface
    border.width: card.activeFocus || card.opened ? 2 : 1
    border.color: card.activeFocus ? Theme.accentInk
                                   : card.opened ? card.tint
                                   : card.current ? Qt.alpha(Theme.accentInk, 0.55)
                                                  : Theme.line
    opacity: card.dimmed ? 0.45 : 1
    // Tab reaches each card: Space chooses it, the menu key opens its
    // menu (ADR-0235).
    activeFocusOnTab: true
    Keys.onSpacePressed: card.editor.current = card.row
    Keys.onReturnPressed: card.editor.current = card.row
    Keys.onEnterPressed: card.editor.current = card.row
    Keys.onMenuPressed: card.openMenu()
    Keys.onPressed: event => {
        if (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)) {
            card.openMenu();
            event.accepted = true;
        }
    }
    Accessible.role: Accessible.ListItem
    Accessible.name: card.bypassed ? qsTr("%1, effect %2 of %3, off").arg(card.name)
                                     .arg(card.row + 1).arg(card.editor.count)
                                   : qsTr("%1, effect %2 of %3").arg(card.name)
                                     .arg(card.row + 1).arg(card.editor.count)
    Accessible.selected: card.current
    Accessible.description: card.missingName.length > 0
                            ? qsTr("Missing: %1. The sound goes past it.").arg(card.missingName) : ""

    // The line the sound takes from the card before.
    Rectangle {
        visible: card.index > 0
        x: -card.gap
        y: 20
        width: card.gap
        height: 1
        color: Theme.faint
    }

    // While a view is open, a card chosen shows its own.
    TapHandler {
        onTapped: {
            card.editor.current = card.row;
            if (card.viewing)
                card.editor.openId = card.effectId;
        }
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: card.menuRequested(null)
    }
    DragHandler {
        target: null
        yAxis.enabled: false
        cursorShape: active ? Qt.ClosedHandCursor : Qt.ArrowCursor
        onActiveChanged: {
            if (active) {
                card.editor.current = card.row;
                card.dragBegan();
            } else {
                card.dragEnded();
            }
        }
        onCentroidChanged: {
            if (active)
                card.dragMoved(centroid.scenePosition.x);
        }
    }

    IconButton {
        objectName: "effectPower"
        x: 4
        y: 4
        implicitWidth: 32
        implicitHeight: 32
        iconPath: Icons.power
        checked: !card.bypassed
        tip: card.bypassed ? qsTr("Turn %1 on").arg(card.name)
                           : qsTr("Turn %1 off").arg(card.name)
        onClicked: {
            card.editor.current = card.row;
            card.editor.setBypassed(card.row, !card.bypassed);
        }
    }
    PlainLabel {
        x: 40
        width: card.width - 40 - (card.viewing ? 4 : 36) - (card.clipped ? 18 : 0)
        y: 4
        height: 32
        verticalAlignment: Text.AlignVCenter
        text: card.name
        // A long name takes a second line before it is cut.
        wrapMode: Text.Wrap
        maximumLineCount: 2
        lineHeight: 0.9
        elide: Text.ElideRight
        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
        color: card.bypassed ? Theme.inkSoft : Theme.ink

        HoverHandler {
            id: nameHover
        }
        ToolTip.visible: nameHover.hovered && truncated
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: card.name
    }
    IconButton {
        id: moreButton

        objectName: "effectMore"
        visible: !card.viewing
        x: card.width - width - 4
        y: 4
        implicitWidth: 32
        implicitHeight: 32
        iconPath: Icons.more
        tip: qsTr("%1 menu").arg(card.name)
        onClicked: card.openMenu()
    }
    // The macros: up to four knobs, each moving several parameters
    // (ADR-0417); made only while the cards have room for them.
    MacroKnobs {
        objectName: "effectMacros"
        x: 8
        y: 42
        editor: card.editor
        macros: card.faces ? card.macros : []
        tint: card.tint
        opacity: card.bypassed ? 0.55 : 1
    }
    // What a compressor, a limiter or a multiband takes off, band by
    // band, read from the chain's point (ADR-0413).
    ReductionMeter {
        id: reduction

        objectName: "effectReduction"
        visible: card.metering
                 && (card.kind === "compressor" || card.kind === "limiter"
                     || card.kind === "multiband")
        x: 40
        y: Math.min(36, card.height - height - 2)
        width: card.width - 48
        height: card.kind === "multiband" ? 5 : 3
        hub: card.meters
        point: card.chainPoint
        effectId: card.effectId
        colour: card.bypassed ? Theme.faint : card.tint
        track: Qt.alpha(Theme.ink, 0.08)
        hot: Theme.danger
        Accessible.role: Accessible.Indicator
        Accessible.name: qsTr("%1 takes off %2 dB").arg(card.name)
                         .arg(reduction.reduction.toFixed(1))
    }
    // What the card cannot show yet, in a word.
    PlainLabel {
        visible: !card.viewing
        x: card.faces ? 30 : 12
        y: card.faces ? card.height - height - 6 : 44
        width: card.width - (!card.faces ? 24
                             : 30 + (cost.visible ? card.width - cost.x + 4 : 70))
        wrapMode: Text.Wrap
        maximumLineCount: card.faces ? 1 : 2
        elide: Text.ElideRight
        text: card.missingName.length > 0 ? qsTr("Missing: %1").arg(card.missingName)
            : card.bypassed ? qsTr("Off: the sound goes past it")
                            : !card.audible ? qsTr("Changes nothing yet")
                                            : card.moves ? qsTr("Changes during the song")
                                                         : ""
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
    }
    // A rig block's share of one core, at the right of the bottom row, and the
    // light that says it clipped, at the right of its name.
    PlainLabel {
        id: cost

        objectName: "effectCost"
        visible: !card.viewing && card.costText.length > 0
        anchors.right: openButton.left
        anchors.rightMargin: 6
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 6
        // What is left between the card's number and the door to its view.
        width: Math.min(implicitWidth, Math.max(0, openButton.x - anchors.rightMargin - 28))
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignRight
        text: card.costText
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true

        HoverHandler {
            id: costHover
        }
        ToolTip.visible: costHover.hovered && card.costTip.length > 0
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: card.costTip
    }
    ClipLight {
        objectName: "effectClip"
        visible: card.clipped
        x: card.width - width - (card.viewing ? 4 : 36)
        y: 11
        tip: card.clipTip
        onCleared: card.clipCleared()
    }
    PlainLabel {
        x: 12
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 6
        visible: !card.viewing
        text: card.row + 1
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        Accessible.ignored: true
    }
    // The door to its full view (ADR-0413).
    TextButton {
        id: openButton

        objectName: "effectOpen"
        visible: !card.viewing
        anchors.right: parent.right
        anchors.rightMargin: 6
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 4
        implicitHeight: 24
        text: qsTr("Open")
        Accessible.name: qsTr("Open %1").arg(card.name)
        onClicked: {
            card.editor.current = card.row;
            card.editor.openId = card.effectId;
        }
    }
}
