// SPDX-License-Identifier: AGPL-3.0-or-later
// Keeps what has the keyboard in view (ADR-0235). Carried by the scroll bar
// (`Scroll`) of a Flickable, a list or a grid, it scrolls the least that shows
// whole the item of its content that takes the focus, and shows it still when
// the view gets shorter or its row gets another place. Nothing else moves it:
// never the wheel or a flick, nor a press, which would move what is under the
// hand and the value it drags.
import QtQuick
import Ghostnote.App

QtObject {
    id: root

    required property Flickable view
    /// Off, it follows nothing; `show()` still works.
    property bool follows: true
    /// The room left between the item shown and the edge it was past.
    property real margin: 8
    /// What something that stays over the top of the view covers of it.
    property real head: 0
    /// The last one followed: a window that gets the keyboard back does not
    /// scroll back to it.
    property Item followed: null
    // A ScrollView has no view until it has something to scroll.
    readonly property bool watching: follows && (view?.visible ?? false)
    /// Whether the view makes its rows as they come into view.
    readonly property bool makesRows: typeof view?.["forceLayout"] === "function"

    onWatchingChanged: followed = null

    /// The last one shown and where that left the view: until it is scrolled
    /// from there, less room shows it again.
    property Item shown: null
    property real shownAt: 0
    readonly property real room: view?.height ?? 0
    onRoomChanged: showStill()
    /// The row of a list it is in: one reached while it is still being made gets
    /// its place afterwards.
    property Item row: null
    property Connections place: Connections {
        target: root.row
        function onYChanged() {
            root.showStill();
        }
    }

    function showStill() {
        if (root.shown && root.shown === root.followed && root.shown.activeFocus
                && root.view.contentY === root.shownAt)
            root.show(root.shown);
    }

    property Connections keyboard: Connections {
        target: root.watching ? root.view.Window.window : null
        function onActiveFocusItemChanged() {
            root.follow();
        }
    }
    property Connections rows: Connections {
        target: root.watching && root.makesRows ? root.view.contentItem : null
        function onChildrenChanged() {
            Qt.callLater(root.order);
        }
    }

    function follow() {
        const item = root.view.Window.activeFocusItem;
        if (item && item !== root.followed) {
            root.followed = item;
            // A picker hands the keyboard back to where it was, which the
            // player may have scrolled away from.
            const reason = item["focusReason"];
            if (reason !== Qt.PopupFocusReason && reason !== Qt.MouseFocusReason
                    && !TabOrder.pressing())
                root.show(item);
        }
        root.order();
    }

    /// Lets Tab walk the rows in their order.
    function order() {
        if (root.makesRows && root.watching)
            TabOrder.byPosition(root.view.contentItem);
    }

    /// Scrolls the least that shows `item` whole, when it is in the content.
    function show(item: Item) {
        const view = root.view;
        if (!view || !item)
            return;
        const content = view.contentItem;
        const box = item.mapToItem(content, 0, 0, item.width, item.height);
        let row = item;
        let at = item.parent;
        for (; at && at !== content; at = at.parent) {
            row = at;
            // A view within this one brings the item into its own room, which
            // is what this one has to show.
            if (at instanceof Flickable) {
                const room = at.mapToItem(content, 0, 0, at.width, at.height);
                box.height = Math.min(box.height, room.height);
                box.y = Math.max(room.y, Math.min(box.y, room.y + room.height - box.height));
            }
        }
        if (!at)
            return;
        if (view.contentHeight > view.height)
            view.contentY = root.reached(view.contentY + root.head, view.height - root.head, box.y, box.height,
                                         view.originY - view.topMargin + root.head,
                                         view.originY + view.contentHeight + view.bottomMargin - view.height + root.head)
                            - root.head;
        if (view.contentWidth > view.width)
            view.contentX = root.reached(view.contentX, view.width, box.x, box.width,
                                         view.originX - view.leftMargin,
                                         view.originX + view.contentWidth + view.rightMargin - view.width);
        root.shown = item;
        root.shownAt = view.contentY;
        root.row = root.makesRows ? row : null;
    }

    /// Where a view at `at`, `size` long, goes to show what is `length` long
    /// from `start`, without passing `least` and `most`.
    function reached(at: real, size: real, start: real, length: real, least: real, most: real): real {
        const end = start + length;
        // Whole in view, or filling it: it stays.
        if ((start >= at && end <= at + size) || (start <= at && end >= at + size))
            return at;
        // The start first, of one longer than the view.
        const next = start < at ? start - root.margin
                                : Math.min(end + root.margin - size, start - root.margin);
        // A list only estimates how long it is.
        return Math.max(least, Math.min(next, Math.max(most, end - size)));
    }
}
