// SPDX-License-Identifier: AGPL-3.0-or-later
// The app's scroll bar: a thin line that shows whenever there is more than fits,
// so that a list cut by the edge of its panel says so, and grows with its track
// as the pointer comes near (ADR-0491). It also keeps what has the keyboard in
// view (ADR-0235): a view that has one needs nothing more for Tab.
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

    /// The pointer is by it, or drags it.
    readonly property bool near: (enabled && hovered) || pressed

    implicitWidth: 14
    implicitHeight: 14
    padding: 0
    minimumSize: 0.1
    policy: ScrollBar.AsNeeded

    HoverHandler { cursorShape: Qt.ArrowCursor }

    contentItem: Item {
        implicitWidth: 14
        implicitHeight: 14
        visible: root.size < 1.0

        Rectangle {
            property real thick: root.near ? 10 : 4
            readonly property real edge: root.near ? 2 : 3
            readonly property bool upright: root.vertical

            x: upright ? parent.width - width - edge : 2
            y: upright ? 2 : parent.height - height - edge
            width: upright ? thick : parent.width - 4
            height: upright ? parent.height - 4 : thick
            radius: thick / 2
            color: root.pressed ? Theme.accent : root.near ? Theme.inkSoft : Theme.faint

            Behavior on thick { NumberAnimation { duration: Theme.quick } }
        }
    }

    background: Rectangle {
        visible: root.size < 1.0
        color: root.near ? Theme.hover : "transparent"
    }
}
