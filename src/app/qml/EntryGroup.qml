// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

// The tools keep their identity, bindings and keyboard actions as they move.
Rectangle {
    id: group

    Accessible.role: Accessible.Grouping
    activeFocusOnTab: true
    color: "transparent"
    radius: Theme.radiusSmall
    border.color: Theme.lilac
    border.width: activeFocus ? 1 : 0
    Keys.onReturnPressed: {
        if (sequence.length && activeFocus)
            tools[sequence[0]].forceActiveFocus(Qt.TabFocusReason);
    }

    Keys.onPressed: event => {
        if (!(event.modifiers & Qt.ShiftModifier) || !(event.modifiers & Qt.AltModifier)
                || (event.key !== Qt.Key_Left && event.key !== Qt.Key_Right))
            return;
        const from = sequence.findIndex(i => tools[i].activeFocus);
        if (from >= 0) {
            moveTool(from, from + (event.key === Qt.Key_Left ? -1 : 1));
            event.accepted = true;
        }
    }

    required property int groupIndex
    required property var order
    signal reordered(int groupIndex, var indices)
    property real spacing: 2
    readonly property var tools: Array.from(children).filter(c => c !== marker && c.visible && c.width > 0)
    readonly property var sequence: {
        const ids = tools.map((_, i) => i);
        return order.length === ids.length && ids.every(i => order.includes(i)) ? order : ids;
    }
    readonly property real extent: {
        let left = 0;
        for (const index of sequence) {
            const item = tools[index];
            item.x = left;
            left += item.width + spacing;
        }
        return Math.max(0, left - spacing);
    }
    implicitWidth: extent
    implicitHeight: Theme.toolSmall

    function moveTool(from: int, to: int) {
        if (from < 0 || to < 0 || to >= sequence.length || from === to)
            return;
        const next = sequence.slice();
        next.splice(to, 0, next.splice(from, 1)[0]);
        reordered(groupIndex, next);
    }
    function at(x: real): int {
        return sequence.findIndex(i => x <= tools[i].x + tools[i].width + spacing / 2);
    }
    DragHandler {
        id: drag
        target: null
        yAxis.enabled: false
        property int sourceIndex: -1
        property int destination: -1
        onActiveChanged: {
            if (active) {
                sourceIndex = group.at(centroid.pressPosition.x);
                destination = sourceIndex;
            } else {
                group.moveTool(sourceIndex, destination);
            }
        }
        onCentroidChanged: {
            if (active)
                destination = group.at(centroid.position.x);
        }
        onCanceled: sourceIndex = -1
    }
    Rectangle {
        id: marker
        visible: drag.active && drag.destination >= 0 && drag.destination < group.sequence.length
        x: visible ? group.tools[group.sequence[drag.destination]].x : 0
        width: 2
        height: parent.height
        color: Theme.accent
        z: 2
    }
}
