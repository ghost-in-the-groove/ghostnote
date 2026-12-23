// SPDX-License-Identifier: AGPL-3.0-or-later
// A slim scroll bar that shows whenever there is more than fits, so that a
// list cut by the edge of its panel says so. It also keeps what has the
// keyboard in view (ADR-0235): a view that has one needs nothing more for Tab.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

ScrollBar {
    id: root

    /// The view it is the bar of, found by itself where it is attached.
    property Flickable view: (parent as Flickable)
                             ?? ((parent as ScrollView)?.contentItem as Flickable) ?? null
    /// Off for a view that keeps a cursor of its own in sight.
    property bool follows: true
    /// What something that stays over the top of the view covers of it.
    property alias head: follower.head

    /// Scrolls the least that shows `item` whole, when it is in the view.
    function show(item: Item) {
        follower.show(item);
    }

    FocusFollower {
        id: follower
        view: root.view
        // One bar of a view follows for both: it moves the view either way.
        follows: root.follows && root.view !== null
                 && (root.orientation === Qt.Vertical || !root.parent?.ScrollBar.vertical)
    }

    implicitWidth: 8
    implicitHeight: 8
    padding: 2
    minimumSize: 0.1
    policy: ScrollBar.AsNeeded

    contentItem: Rectangle {
        implicitWidth: 4
        implicitHeight: 4
        radius: 2
        visible: root.size < 1.0
        color: root.pressed ? Theme.inkSoft : root.hovered ? Qt.alpha(Theme.inkSoft, 0.7) : Theme.faint
    }

    background: Item {}
}
