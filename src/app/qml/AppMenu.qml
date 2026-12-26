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

    /// The bar it hangs from: its rows are drawn as they are pointed at, and
    /// those of its submenus (ADR-0502).
    property AppMenuBar bar: null
    /// It opens another group of menus on the bar.
    property bool startsGroup: false
    readonly property AppMenu owner: parent?.subMenu === root ? parent.menu : null
    /// How many menus deep it is, from 0 on the bar.
    readonly property int depth: owner ? owner.depth + 1 : 0
    readonly property MenuPreviews pictures: bar?.previews ?? owner?.pictures ?? null
    /// A row that cannot run, under the pointer: the menu tells why.
    property AppMenuItem pointed: null
    /// The drawing goes beside the list on the bar and under it in a submenu,
    /// where there is room for it.
    readonly property bool beside: !!pictures && depth === 0 && roomX >= listWidth + paneWidth + 24
    readonly property bool under: !!pictures && depth > 0 && roomY >= Theme.scaled(420)
    readonly property int listWidth: Theme.scaled(depth === 0 ? 300 : 318)
    readonly property int paneWidth: Theme.scaled(314)
    readonly property int stripHeight: Theme.scaled(194)
    readonly property real roomX: Overlay.overlay?.width ?? parent?.Window.width ?? 0
    readonly property real roomY: Overlay.overlay?.height ?? parent?.Window.height ?? 0
    onCurrentIndexChanged: pointed = null

    // Keep commands available to shortcuts and search from startup. Only
    // this menu needs its row visuals when it opens, even for a submenu.
    property bool rowsReady: false

    /// As wide as the widest item needs, measured when the menu opens: items
    /// arrive and change their text while it is closed.
    function fitWidth() {
        let widest = pictures ? listWidth : 180;
        let results = previewTitle.length > 0 || previewChoices;
        let selected = "";
        for (let at = 0; at < count; ++at) {
            const item = itemAt(at);
            if (!item || !item.visible)
                continue;
            // A long name is cut: its drawing says it whole.
            widest = Math.max(widest, pictures ? Math.min(item.implicitWidth, listWidth * 1.3) : item.implicitWidth);
            if (item.previewTitle)
                results = true;
            if (previewChoices && item.chosen)
                selected = item.text;
        }
        baseline = selected;
        const viewportHeight = Overlay.overlay?.height || parent?.Window.height;
        hasResults = results && !pictures && (!viewportHeight || viewportHeight > Theme.scaled(230));
        width = Math.max(widest, hasResults ? Theme.scaled(232) : 0) + leftPadding + rightPadding;
    }

    topPadding: 5
    bottomPadding: hasResults ? cardHeight + Theme.scaled(4) + 5 : under ? stripHeight + 5 : 5
    leftPadding: 5
    rightPadding: beside ? paneWidth + 5 : 5
    // Keep cascading menus in the same viewport and leave the parent
    // column clear, including the scroll indicator at its right edge.
    popupType: Popup.Item
    cascade: true
    margins: 4
    // Over the drawing of its row, which has its own: from its left edge and
    // its top, where the bottom margin keeps it.
    overlap: owner?.beside ? owner.rightPadding : -leftPadding
    property real roof: 0
    bottomMargin: owner?.beside ? Math.max(margins, roomY - roof - height) : margins
    onAboutToShow: {
        bar?.draw();
        rowsReady = true;
        fitWidth();
        leftMargin = margins;
        rightMargin = margins;
        if (owner?.beside) {
            roof = owner.contentItem.mapToItem(Overlay.overlay, 0, -owner.topPadding).y;
        } else if (owner) {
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
        // As tall as the menu it covers the drawing of, and no shorter than its own.
        implicitHeight: root.beside ? Theme.scaled(300) : root.under && root.owner?.beside ? root.owner.height : 0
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
        Loader {
            active: root.visible && (root.beside || root.under)
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 1
            width: root.beside ? root.paneWidth : parent.width - 2
            height: root.beside ? parent.height - 2 : root.stripHeight

            sourceComponent: MenuPane {
                objectName: "menuPane"
                strip: root.under
                row: root.pointed ?? (root.currentIndex >= 0 ? root.itemAt(root.currentIndex) : null)
                scene: root.pictures.of(row, root)
            }
        }
    }
}
