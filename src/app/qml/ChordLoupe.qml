// SPDX-License-Identifier: AGPL-3.0-or-later
// The notes of a chord too crowded to point at, one under the other at a size
// the hand can hit (ADR-0503): a click chooses one, a drag several, and the last
// line all of them. It shows by itself beside the chord the pointer rests on.
// The keyboard has Shift and the arrows for the same.
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    property ScoreDocument document: null
    property int page: -1
    property point place
    property var notes: []
    readonly property alias hovered: hover.hovered
    signal chosen

    /// Shows the chord under `at` of page `index`, with its left edge at `beside`.
    function show(index: int, at: point, crowd: var, beside: point) {
        page = index;
        place = at;
        notes = crowd;
        x = beside.x + implicitWidth > parent.width - 8 ? beside.x - implicitWidth - 48 : beside.x;
        y = Math.max(8, Math.min(parent.height - implicitHeight - 8, beside.y - implicitHeight / 2));
        visible = true;
    }

    visible: false
    width: implicitWidth
    height: implicitHeight
    implicitWidth: lines.width + 8
    implicitHeight: lines.height + 8
    radius: Theme.radiusCard
    color: Theme.surface
    border.color: Theme.line
    Accessible.ignored: true

    Elevation {
        radius: parent.radius
    }
    HoverHandler { id: hover }

    Column {
        id: lines

        x: 4
        y: 4
        width: Theme.scaled(190)

        Repeater {
            // The whole chord, last.
            model: root.notes.length + 1

            delegate: Rectangle {
                required property int index
                readonly property bool all: index === root.notes.length
                readonly property bool lit: pick.from < 0 ? index === pick.over
                    : index >= Math.min(pick.from, pick.over) && index <= Math.max(pick.from, pick.over)

                objectName: "loupeNote"
                width: parent.width
                height: Theme.scaled(28)
                radius: Theme.radiusSmall
                color: lit ? Theme.accentWash
                     : !all && root.notes[index].chosen ? Qt.alpha(Theme.marks.selection.colour, 0.3) : "transparent"

                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    x: 10
                    width: parent.width - 20
                    elide: Text.ElideRight
                    text: parent.all ? qsTr("The whole chord") : root.notes[parent.index].name
                    font.pixelSize: Theme.fontSmall
                    font.weight: parent.all ? Font.DemiBold : Font.Normal
                    color: Theme.ink
                }
            }
        }
    }
    MouseArea {
        id: pick

        property int from: -1
        readonly property int over: containsMouse || pressed
            ? Math.max(0, Math.min(root.notes.length, Math.floor((mouseY - lines.y) / Theme.scaled(28)))) : -1

        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onPressed: from = over
        onCanceled: from = -1
        onReleased: {
            const whole = from === root.notes.length || (from === over && over === root.notes.length);
            ScoreNotePicker.chooseOf(root.document, root.page, root.place, whole ? 0 : from,
                                     whole ? root.notes.length - 1 : Math.min(over, root.notes.length - 1));
            from = -1;
            root.visible = false;
            root.chosen();
        }
    }
}
