// SPDX-License-Identifier: AGPL-3.0-or-later
// A tab of the lower panel (ADR-0488), in the style chosen in Settings: a
// folder that is one piece with what it shows, a pill, or a line under it.
// Its width is worked out from its parts, so that the panel knows what every
// tab would take with and without its name before it lays them out.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root

    /// Its drawing in Icons.tabs.
    required property string kind
    /// "folder", "pill" or "line".
    property string look: "line"
    /// The one open, and whether its panel is folded: folded, none is lit.
    property bool chosen: false
    property bool folded: false
    readonly property bool lit: chosen && !folded
    /// Which tabs say their name: 2 all, 1 only the open one, 0 none.
    property int names: 2
    readonly property bool named: names === 2 || (names === 1 && chosen)
    property string tip
    property bool draggable: false

    /// The names it may come to show. It is as wide as the widest needs, so
    /// that what is beside it stays where it is.
    property var texts: []

    /// Its width with its name, with its icon, and squeezed.
    readonly property real wide: Math.ceil(Theme.scaled(49) + [text, ...texts].reduce(
        (widest, each) => Math.max(widest, ruler.advanceWidth(each)), 0))
    readonly property real slim: Theme.scaled(38)
    readonly property real least: Theme.scaled(30)

    signal menuRequested
    signal dragMoved(point scenePoint)
    signal dropped(point scenePoint)

    implicitWidth: named ? wide : names === 0 ? least : slim
    implicitHeight: Theme.panelRow
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.role: Accessible.PageTab
    Accessible.name: text
    Accessible.selected: lit
    ToolTip.visible: hovered && tip.length > 0
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: tip
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu
                || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
            menuRequested();
            event.accepted = true;
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: root.menuRequested()
    }
    DragHandler {
        property point last

        target: null
        enabled: root.draggable
        onCentroidChanged: {
            if (active) {
                last = centroid.scenePosition;
                root.dragMoved(last);
            }
        }
        onActiveChanged: {
            if (!active)
                root.dropped(last);
        }
    }

    // The name in the weight of the open tab: choosing one moves no other.
    FontMetrics {
        id: ruler

        font.family: label.font.family
        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
    }

    background: Item {
        // A folder has its foot under the row's line, which its fill covers.
        Rectangle {
            id: sheet

            readonly property bool folder: root.look === "folder"

            clip: true
            visible: root.look !== "line" || (root.hovered && !root.lit)
            y: folder ? parent.height - Theme.scaled(35) : root.look === "pill" ? (parent.height - height) / 2 : 0
            width: parent.width
            height: folder ? Theme.scaled(35) : root.look === "pill" ? Theme.scaled(30) : parent.height
            topLeftRadius: folder ? 8 : root.look === "pill" ? height / 2 : 0
            topRightRadius: topLeftRadius
            bottomLeftRadius: folder ? 0 : topLeftRadius
            bottomRightRadius: bottomLeftRadius
            color: root.lit ? (folder ? Theme.bar : Theme.accentWash)
                 : root.hovered ? Theme.hover : "transparent"
        }
        // The outline of the open folder, without its foot.
        Item {
            anchors.fill: sheet
            visible: sheet.folder && root.lit
            clip: true

            Rectangle {
                width: parent.width
                height: parent.height + 10
                topLeftRadius: 8
                topRightRadius: 8
                color: "transparent"
                border.width: 1
                border.color: Theme.line
            }
            Rectangle {
                x: 9
                width: parent.width - 18
                height: 2
                bottomLeftRadius: 2
                bottomRightRadius: 2
                color: Theme.accentInk
            }
        }
        Rectangle {
            visible: root.look === "line" && root.lit
            x: 6
            y: parent.height - height
            width: parent.width - 12
            height: 2
            radius: 1
            color: Theme.accentInk
        }
        Rectangle {
            anchors.fill: sheet
            anchors.margins: 1
            visible: root.visualFocus
            radius: root.look === "pill" ? height / 2 : 6
            color: "transparent"
            border.width: 2
            border.color: Theme.accentInk
        }
    }

    contentItem: Item {
        TabIcon {
            id: drawing

            x: root.named ? Theme.scaled(10) : (parent.width - width) / 2
            y: (parent.height - height) / 2
            kind: root.kind
            color: root.lit || root.hovered ? Theme.ink : Theme.inkSoft
            lit: root.lit ? Theme.accentInk : color
        }
        PlainLabel {
            id: label

            visible: root.named
            tells: false
            x: drawing.x + drawing.width + Theme.scaled(7)
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            font.pixelSize: Theme.fontBody
            font.weight: root.lit ? Font.DemiBold : Font.Normal
            color: root.lit || root.hovered ? Theme.ink : Theme.inkSoft
        }
    }
}
