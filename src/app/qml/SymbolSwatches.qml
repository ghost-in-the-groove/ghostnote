// SPDX-License-Identifier: AGPL-3.0-or-later
// The colours of a symbol to choose from, as they look on the page, and one of
// the reader's own (ADR-0476). Tab goes to the chosen one and the arrows from
// one to the next.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Flow {
    id: root

    required property SymbolPreferences preferences
    /// The symbol: an entry of `preferences.symbols`.
    required property var symbol
    readonly property bool own: String(symbol.colour ?? "").startsWith("#")

    /// Another colour is asked for: whoever holds the colour dialog opens it.
    signal otherRequested(string symbol, color from)

    spacing: 4
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Colour: %1").arg(symbol.title ?? "")

    function step(from: int, delta: int) {
        const count = tones.count;
        const next = tones.itemAt((from + delta + count) % count);
        next.forceActiveFocus(Qt.TabFocusReason);
        next.clicked();
    }

    component Swatch: AbstractButton {
        id: swatch

        required property bool chosen
        required property color shown

        implicitWidth: Theme.scaled(24)
        implicitHeight: Theme.scaled(24)
        hoverEnabled: true
        Accessible.role: Accessible.RadioButton
        Accessible.name: text
        Accessible.checked: chosen
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        background: Rectangle {
            radius: width / 2
            color: Theme.page
            border.width: swatch.visualFocus || swatch.chosen ? 2 : 1
            border.color: swatch.visualFocus || swatch.chosen ? Theme.accentInk
                                                              : swatch.hovered ? Theme.faint : Theme.line
        }
        contentItem: Item {
            Rectangle {
                anchors.centerIn: parent
                width: Math.round(swatch.width * 0.58)
                height: width
                radius: width / 2
                color: swatch.shown
            }
        }

        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: text
    }

    Repeater {
        id: tones

        model: root.preferences.tones

        Swatch {
            required property int index
            required property var modelData

            objectName: "symbolColour-" + root.symbol.id + "-" + modelData.id
            text: modelData.name
            chosen: root.symbol.colour === modelData.id
            shown: root.preferences.shown(modelData.id, Theme.page, Theme.pageInk)
            // Not taken from the one with the keyboard: Qt refuses.
            focusPolicy: chosen || activeFocus || (root.own && index === 0) ? Qt.TabFocus : Qt.NoFocus
            onClicked: root.preferences.setColour(root.symbol.id, modelData.id)
            Keys.onLeftPressed: root.step(index, -1)
            Keys.onUpPressed: root.step(index, -1)
            Keys.onRightPressed: root.step(index, 1)
            Keys.onDownPressed: root.step(index, 1)
        }
    }
    Swatch {
        id: other

        objectName: "symbolColour-" + root.symbol.id + "-other"
        text: qsTr("Another colour…")
        chosen: root.own
        shown: root.own ? root.preferences.shown(root.symbol.colour, Theme.page, Theme.pageInk)
                        : "transparent"
        focusPolicy: Qt.TabFocus
        onClicked: root.otherRequested(root.symbol.id, root.own ? root.symbol.colour : "#7a5cff")

        Icon {
            anchors.centerIn: parent
            visible: !root.own
            width: 12
            height: 12
            path: Icons.plus
            color: Theme.pageInk
        }
    }
}
