// SPDX-License-Identifier: AGPL-3.0-or-later
// A menu on the interface's own surface, as wide as its widest item.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Menu {
    id: root

    property string disabledReason
    /// Whether, as a submenu, it has a row in the menu that holds it.
    property bool shown: true
    property string previewTitle
    property string previewDetail
    /// The lines the card keeps for its detail.
    property int detailLines: 1
    readonly property int cardHeight: Theme.scaled(54 + 15 * (detailLines - 1))
    property string previewIcon
    // For mutually exclusive choices, the selected row is the baseline.
    property bool previewChoices: false
    property string baseline
    property bool hasResults: false
    readonly property var candidate: visible && hasResults && currentIndex >= 0
                                     ? itemAt(currentIndex) : null
    readonly property bool proposed: candidate?.enabled === true &&
                                      ((candidate.previewTitle ?? "").length > 0
                                       || (previewChoices && !!candidate.text && !candidate.subMenu))
    readonly property string resultTitle: proposed ? (candidate.previewTitle || candidate.text)
                                                   : (previewTitle || baseline || title)
    readonly property string resultDetail: proposed && candidate.previewDetail
                                          ? candidate.previewDetail
                                          : proposed && previewChoices && baseline && resultTitle !== baseline
                                            ? qsTr("Current: %1").arg(baseline) : previewDetail

    // Keep commands available to shortcuts and search from startup. Only
    // this menu needs its row visuals when it opens, even for a submenu.
    property bool rowsReady: false

    /// As wide as the widest item needs, measured when the menu opens: items
    /// arrive and change their text while it is closed.
    function fitWidth() {
        let widest = 180;
        let results = previewTitle.length > 0 || previewChoices;
        let selected = "";
        for (let at = 0; at < count; ++at) {
            const item = itemAt(at);
            if (!item || !item.visible)
                continue;
            widest = Math.max(widest, item.implicitWidth);
            if (item.previewTitle)
                results = true;
            if (previewChoices && item.chosen)
                selected = item.text;
        }
        baseline = selected;
        const viewportHeight = Overlay.overlay?.height || parent?.Window.height;
        hasResults = results && (!viewportHeight || viewportHeight > Theme.scaled(230));
        width = Math.max(widest, hasResults ? Theme.scaled(232) : 0) + leftPadding + rightPadding;
    }

    topPadding: 5
    bottomPadding: hasResults ? cardHeight + Theme.scaled(4) + 5 : 5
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

    // The style's own list, with a bar that stays: a menu cut by a short
    // window would otherwise end as if there were no more of it.
    contentItem: ListView {
        implicitHeight: contentHeight
        model: root.contentModel
        currentIndex: root.currentIndex
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        ScrollBar.vertical: Scroll { follows: false }
    }

    enter: Transition {
        NumberAnimation {
            property: "opacity"
            from: 0
            to: 1
            duration: Theme.quick
        }
    }
    // No fade as it goes: gone at once, it has given the keyboard back before
    // the menu beside it opens. A menu still fading out would take the
    // keyboard from that one to the score.
    exit: null

    background: Rectangle {
        implicitWidth: 180
        radius: Theme.radiusCard
        color: Theme.surface
        border.color: Theme.line

        Elevation {
            radius: parent.radius
        }

        // Reserve one fixed strip outside the list. Neither keyboard navigation
        // nor hovering a longer result moves the command under the pointer.
        Loader {
            active: root.visible && root.hasResults
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 5
            height: root.cardHeight

            sourceComponent: PreviewCard {
                objectName: "menuResult"
                title: root.resultTitle === root.title ? root.title.replace("&", "") : root.resultTitle
                detail: root.resultDetail
                detailLines: root.detailLines
                swatches: root.candidate?.swatches ?? null
                icon: root.proposed ? (root.candidate.previewIcon || root.previewIcon) : root.previewIcon
                visible: title.length > 0
            }
        }
    }
}
