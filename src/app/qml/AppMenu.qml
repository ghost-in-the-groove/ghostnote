// SPDX-License-Identifier: AGPL-3.0-or-later
// A menu on the interface's own surface, as wide as its widest item.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Menu {
    id: root

    property string disabledReason

    // Keep commands available to shortcuts and search from startup. Only
    // this menu needs its row visuals when it opens, even for a submenu.
    property bool rowsReady: false

    /// As wide as the widest item needs, measured when the menu opens: items
    /// arrive and change their text while it is closed.
    function fitWidth() {
        let widest = 180;
        for (let at = 0; at < count; ++at) {
            const item = itemAt(at);
            if (item && item.visible)
                widest = Math.max(widest, item.implicitWidth);
        }
        width = widest + leftPadding + rightPadding;
    }

    topPadding: 5
    bottomPadding: 5
    leftPadding: 5
    rightPadding: 5
    // Keep cascading menus in the same viewport and leave the parent
    // column clear, including the scroll indicator at its right edge.
    popupType: Popup.Item
    cascade: true
    margins: 4
    overlap: -leftPadding
    onAboutToShow: {
        rowsReady = true;
        fitWidth();
        leftMargin = margins;
        rightMargin = margins;
        if (parent?.subMenu === root && parent.menu) {
            const owner = parent.menu;
            const view = owner.contentItem;
            view.forceLayout();
            view.positionViewAtIndex(owner.currentIndex, ListView.Contain);
            const viewport = Overlay.overlay;
            const left = view.mapToItem(viewport, -owner.leftPadding, 0).x;
            const right = left + owner.width;
            // Constrain the popup positioner even when it also has to
            // shift the submenu up to fit the bottom of a short window.
            const available = viewport.width - right;
            if (available >= width + margins || (available >= left && available > margins + 160))
                leftMargin = right;
            else if (left > margins + 160)
                rightMargin = viewport.width - left;
        }
    }

    delegate: AppMenuItem {}

    enter: Transition {
        NumberAnimation {
            property: "opacity"
            from: 0
            to: 1
            duration: Theme.quick
        }
    }
    exit: Transition {
        NumberAnimation {
            property: "opacity"
            to: 0
            duration: 80
        }
    }

    background: Rectangle {
        implicitWidth: 180
        radius: Theme.radiusCard
        color: Theme.surface
        border.color: Theme.line

        Elevation {
            radius: parent.radius
        }
    }
}
