// SPDX-License-Identifier: AGPL-3.0-or-later
// A card of a rig's board (ADR-0441, section 6): the colour and the icon of its
// block's category, its name, its switch, and room for its share of the
// processor and the light that says it clipped. It has no knobs: the board is
// for what goes where, and the block chosen has its full view under the board.
// The rig's input and its output are cards too, with no switch. The card is made
// once for its block and moved when the board lays out again; it reads a row of
// the board's model and says what the user did through signals, taps and keys
// being the board's.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: card

    objectName: "rigBoardCard"

    required property int index
    /// "input", "block" or "output", and a block's identifier and its place in
    /// the rig's list.
    required property string type
    required property int blockId
    required property int row
    required property string name
    required property int category
    required property bool bypassed
    required property bool audible
    required property bool moves
    required property bool missing
    /// The file it misses, by name (the board knows only that one is).
    property string missingName: ""
    required property real cardX
    required property real cardY
    required property string speech
    required property real share
    required property bool clipped
    required property string costText
    required property string costTip
    required property bool costLoud
    required property string clipTip
    required property bool inRange

    /// The keyboard is on this card, whether the board holds the keyboard, and
    /// whether the block's full view is open.
    property bool cursor: false
    property bool held: false
    property bool opened: false
    /// The pointer has the card and is carrying it somewhere.
    property bool dragging: false

    readonly property bool isBlock: type === "block"
    readonly property color hue: isBlock ? Theme.categoryHue(category) : Theme.inkSoft

    /// The switch was clicked, and the clip light.
    signal switched()
    signal clipCleared()

    x: cardX
    y: cardY
    width: Theme.boardCardWidth
    height: Theme.boardCardHeight
    radius: Theme.radiusCard
    color: card.cursor || card.inRange ? Theme.accentWash : Theme.surface
    border.width: card.cursor && card.held || card.opened || card.dragging ? 2 : 1
    border.color: card.dragging ? Theme.accentInk
                  : card.cursor && card.held ? Theme.accentInk
                                           : card.opened ? card.hue
                                           : card.cursor || card.inRange ? Qt.alpha(Theme.accentInk, 0.55)
                                                         : Theme.line

    Accessible.role: Accessible.ListItem
    Accessible.name: card.speech
    Accessible.selected: card.cursor
    Accessible.focusable: true
    Accessible.focused: card.cursor && card.held

    // The stripe of its category's colour.
    Rectangle {
        x: 6
        y: 8
        width: 3
        height: parent.height - 16
        radius: 1.5
        color: card.hue
        opacity: card.bypassed ? 0.45 : 1
        Accessible.ignored: true
    }
    Icon {
        x: 15
        y: 7
        width: 16
        height: 16
        lineWidth: 1.6
        path: card.type === "input" ? Icons.rigInput
              : card.type === "output" ? Icons.rigOutput
              : Icons.categories[card.category]
        color: card.hue
        opacity: card.bypassed ? 0.5 : 1
        Accessible.ignored: true
    }
    PlainLabel {
        x: 36
        y: 4
        width: card.width - 36 - 8
        height: 20
        verticalAlignment: Text.AlignVCenter
        text: card.name
        elide: Text.ElideRight
        // A long name shrinks a little before it is cut.
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: Theme.fontCaption
        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
        color: card.bypassed ? Theme.inkSoft : Theme.ink
        Accessible.ignored: true

        HoverHandler {
            id: nameHover
        }
        ToolTip.visible: nameHover.hovered && truncated
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: card.name
    }
    // The switch: the block heard, or passed by. A click turns it; the keyboard's
    // Space does the same from the board, so this is no stop of Tab.
    IconButton {
        objectName: "rigBoardPower"
        visible: card.isBlock
        x: 11
        y: card.height - height - 5
        implicitWidth: 26
        implicitHeight: 26
        padding: 5
        iconPath: Icons.power
        checked: !card.bypassed
        focusPolicy: Qt.NoFocus
        tip: card.bypassed ? qsTr("Turn %1 on").arg(card.name) : qsTr("Turn %1 off").arg(card.name)
        Accessible.ignored: true
        onClicked: card.switched()
    }
    // What the card says of itself in a word: its state, else its share of the
    // processor (measured while the song plays, "about" while it is stopped).
    PlainLabel {
        id: stateLabel

        visible: card.isBlock
        x: 42
        y: card.height - height - 7
        width: card.width - 42 - 26
        height: 18
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        font.pixelSize: Theme.fontCaption
        color: card.missing ? Theme.dangerInk : Theme.inkSoft
        text: card.missing ? qsTr("Missing: %1").arg(card.missingName)
                           : card.bypassed ? qsTr("Off")
                           : card.costLoud ? card.costText
                           : !card.audible ? qsTr("Changes nothing yet")
                           : card.moves ? qsTr("Changes during the song")
                                        : card.costText
        Accessible.ignored: true

        HoverHandler {
            id: costHover
        }
        ToolTip.visible: costHover.hovered && !card.missing && !card.bypassed && card.costLoud
                         && card.costTip.length > 0
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: card.costTip
    }
    // The light that says the block clipped: lit until clicked.
    ClipLight {
        visible: card.clipped
        x: card.width - width - 4
        y: card.height - height - 6
        tip: card.clipTip
        onCleared: card.clipCleared()
    }
}
