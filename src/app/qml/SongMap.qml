// SPDX-License-Identifier: AGPL-3.0-or-later
// The whole song under the piano roll (ADR-0487): its notes in little, what of
// it the panel shows, and where playback stands. A drag takes the view there.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    property TimeAxis axis: null
    property alias document: map.document
    property alias slim: map.slim
    property alias showSections: map.showSections
    property alias stringHues: map.stringHues
    /// With the piano roll folded: a click moves playback, not the view.
    property bool alone: false
    property real loopFrom: 0
    property real loopTo: 0

    signal seekRequested(real seconds)

    readonly property real scale: axis && axis.duration > 0 ? width / axis.duration : 0
    readonly property bool hovered: area.containsMouse

    clip: true
    Accessible.role: Accessible.ScrollBar
    Accessible.name: qsTr("The whole song")
    activeFocusOnTab: true
    Keys.onLeftPressed: axis?.scrollBy(-axis.span / 4)
    Keys.onRightPressed: axis?.scrollBy(axis.span / 4)

    Rectangle {
        x: root.loopFrom * root.scale
        width: (root.loopTo - root.loopFrom) * root.scale
        height: parent.height
        visible: root.loopTo > root.loopFrom
        color: Qt.alpha(Theme.accentInk, 0.18)
    }
    SongMapView {
        id: map

        anchors.fill: parent
        axis: root.axis
        line: Theme.line
        ink: Theme.ink
        inkSoft: Theme.inkSoft
    }
    Rectangle {
        objectName: "songMapWindow"
        x: (root.axis?.start ?? 0) * root.scale
        y: 1
        // The map is as wide as the time that shows; the axis is wider while an
        // edge moves.
        width: Math.max(6, Math.min(root.axis ? root.width / root.axis.pixelsPerSecond * root.scale : 0, parent.width - x))
        height: parent.height - 2
        radius: 3
        color: root.alone ? "transparent" : Theme.accentWash
        border.width: 1
        border.color: Qt.alpha(Theme.accentInk, 0.7)
    }
    Rectangle {
        // The position counts seconds of what plays, at its own speed.
        x: (root.axis?.position ?? 0) * (root.axis?.positionSpeed ?? 1) * root.scale - 0.75
        y: 2
        width: 1.5
        height: parent.height - 4
        visible: (root.axis?.position ?? -1) >= 0
        color: Theme.beatInk
    }
    FocusRing {}
    MouseArea {
        id: area

        function go(x) {
            if (!root.axis || !(root.scale > 0))
                return;
            const at = Math.max(0, Math.min(root.axis.duration, x / root.scale));
            if (root.alone)
                root.seekRequested(at);
            else
                root.axis.scrollTo(at - root.axis.span / 2);
        }

        Accessible.ignored: true
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.PointingHandCursor
        onPressed: mouse => go(mouse.x)
        onPositionChanged: mouse => {
            if (pressed)
                go(mouse.x);
        }
    }
}
