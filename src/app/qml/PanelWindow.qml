// SPDX-License-Identifier: AGPL-3.0-or-later
// A panel in a window of its own (ADR-0421). Closed, the panel goes back to
// its edge, hidden; Back in the main window puts it back there, shown. It
// opens where it was last and keeps where it is in the layout. The main
// window's commands run with their keys here too: it belongs to that window,
// whose shortcuts Qt matches while either has the keyboard. It must have none
// for the same keys, or Qt would run neither.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Window {
    id: root

    required property string panel
    property PanelLayout layout: null
    readonly property PanelEntry entry: layout ? layout.panel(panel) : null
    /// Whether it has the keyboard.
    readonly property bool hasKeyboard: activeFocusItem !== null
    /// Whether a popup of its own has the keyboard, which holds the commands'
    /// keys as a popup of the main window does.
    readonly property bool popupHasKeyboard: windowKeyboard.inPopup
    /// Where the panel's item goes.
    readonly property Item slot: slotItem
    /// Its size and its centre on the desktop the first time it opens.
    property size firstSize: Qt.size(480, 560)
    property point firstCentre: Qt.point(firstSize.width / 2 + 80, firstSize.height / 2 + 80)
    /// Its place and size are kept once it has been placed.
    property bool placed: false
    /// Makes the lower panel, for a panel that is one of its tabs.
    property Component lowerComponent: null

    /// The lower panel was made in it.
    signal lowerMade(Item panel)

    title: qsTr("%1 — Ghostnote").arg(PanelNames.title(panel))
    color: Theme.bar
    minimumWidth: 240
    minimumHeight: 160

    /// Whether something typed in a field of its own is not in the song yet.
    readonly property bool typed: windowKeyboard.typed

    /// Has the field of its own that has the keyboard write what is typed in it.
    function writeField() {
        windowKeyboard.writeField();
    }

    function keep() {
        if (placed && entry && visibility === Window.Windowed)
            entry.windowGeometry = Qt.rect(x, y, width, height);
    }

    Component.onCompleted: {
        const kept = entry ? entry.windowGeometry : Qt.rect(0, 0, 0, 0);
        const wanted = kept.width > 0 ? kept
                                      : Qt.rect(Math.round(firstCentre.x - firstSize.width / 2),
                                                Math.round(firstCentre.y - firstSize.height / 2),
                                                firstSize.width, firstSize.height);
        const where = layout ? layout.onScreen(wanted) : wanted;
        x = where.x;
        y = where.y;
        width = where.width;
        height = where.height;
        placed = true;
        visible = true;
        keep();
    }
    onXChanged: keep()
    onYChanged: keep()
    onWidthChanged: keep()
    onHeightChanged: keep()
    // Closed, by its own button or the panel's, the panel goes back to its
    // edge, hidden; the layout then lets the window go. The app quitting closes
    // the main window first: the panel then stays in its window for the next run.
    onClosing: close => {
        if (root.entry && root.entry.detached && (root.transientParent?.visible ?? true))
            root.layout.hide(root.panel);
    }

    WindowKeyboard {
        id: windowKeyboard

        overlay: root.Overlay.overlay
        home: slotItem
    }

    Rectangle {
        id: header

        objectName: "panelWindowHeader"
        width: parent.width
        height: Theme.panelRow
        color: Theme.bar

        PlainLabel {
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.right: backButton.left
            anchors.verticalCenter: parent.verticalCenter
            text: PanelNames.title(root.panel)
            elide: Text.ElideRight
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.ink
        }

        IconButton {
            id: backButton

            objectName: "panelWindowBack"
            anchors.right: parent.right
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            iconPath: Icons.popIn
            tip: qsTr("Back in the main window")
            onClicked: root.layout.dock(root.panel)
        }

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.line
        }
    }

    Item {
        id: slotItem

        objectName: "panelWindowSlot"
        // Without a song, as empty as its edge would be.
        visible: !root.entry?.needsSong || root.layout.hasSong
        anchors.top: header.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        clip: true

        PanelLoader {
            objectName: "panelWindowLower"
            anchors.fill: parent
            tabs: [root.panel]
            panel: root.panel
            docked: false
            // The window shows at once and is filled between frames.
            asynchronous: true
            sourceComponent: root.lowerComponent
            active: PanelNames.isLower(root.panel) && root.lowerComponent !== null
            onLoaded: root.lowerMade(item)
        }
    }
}
