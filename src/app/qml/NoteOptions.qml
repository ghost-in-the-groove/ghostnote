// SPDX-License-Identifier: AGPL-3.0-or-later
// One snapshot when the user opens the sheet. Hover and focus only move
// the ghost note. A button invokes the same document command as the menu.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property ScoreDocument document
    /// What puts the effects on.
    required property CaretEditor editor
    property var note: ({})
    property string candidate
    property int dynamicIndex: -1
    /// The effects of the sheet, as CaretEditor counts them.
    readonly property var effects: ({ accent: 10, staccato: 11, vibrato: 4 })
    readonly property var dynamics: ["ppp", "pp", "p", "mp", "mf", "f", "ff", "fff"]
    readonly property bool single: !!note.pitch
    readonly property int shift: candidate === "pitchDown" ? -1 : candidate === "pitchUp" ? 1 : 0
    readonly property string proposedPitch: shift ? (note[candidate] || "") : (note.pitch || "")
    readonly property string summary: {
        if (!single)
            return qsTr("%1 notes").arg(document?.rollSelectionCount ?? 0);
        if (dynamicIndex >= 0)
            return dynamics[note.dynamic] + " → " + dynamics[dynamicIndex];
        if (candidate === "delete")
            return qsTr("Remove %1").arg(note.pitch);
        if (["staccato", "accent", "vibrato"].includes(candidate))
            return note[candidate] ? qsTr("On → Off") : qsTr("Off → On");
        if (candidate.length && note[candidate] !== undefined)
            return note[candidate.replace(/Up$|Down$/, "")] + " → " + (note[candidate] || "—");
        return note.pitch + "   ·   " + note.length + "   ·   " + qsTr("Velocity %1").arg(note.velocity);
    }

    parent: Overlay.overlay
    margins: 6
    focus: true
    implicitWidth: Math.max(Theme.scaled(308), body.implicitWidth + leftPadding + rightPadding)

    function present(paper: Item, atX: real, atY: real) {
        if (document.rollSelectionCount < 1)
            return;
        note = document.selectedNotePreview();
        candidate = "";
        dynamicIndex = -1;
        const pos = paper.mapToItem(Overlay.overlay, atX, atY);
        x = pos.x;
        y = pos.y;
        open();
    }

    Connections {
        target: root.visible ? root.document : null
        function onSelectionChanged() { root.close(); }
    }

    function perform(action: string) {
        close();
        if (document.rollSelectionCount < 1)
            return;
        switch (action) {
        case "pitchUp": document.transposeSelection(1); break;
        case "pitchDown": document.transposeSelection(-1); break;
        case "lengthUp": document.resizeRollSelectionBy(1); break;
        case "lengthDown": document.resizeRollSelectionBy(-1); break;
        case "velocityUp": document.offsetSelectedVelocities(10); break;
        case "velocityDown": document.offsetSelectedVelocities(-10); break;
        case "delete": document.removeRollSelection(); break;
        default: editor.toggleEffect(effects[action]);
        }
    }

    component Choice: AbstractButton {
        id: choice

        required property string actionName
        property bool selected: false
        readonly property bool hot: hovered || visualFocus
        hoverEnabled: true
        implicitWidth: Math.max(Theme.toolSmall, label.implicitWidth + Theme.scaled(13))
        implicitHeight: Theme.control
        Accessible.checked: selected
        Keys.onReturnPressed: click()
        onHotChanged: {
            if (hot && actionName) {
                root.dynamicIndex = -1;
                root.candidate = actionName;
            } else if (root.candidate === actionName) {
                root.candidate = "";
            }
        }
        onClicked: if (actionName) root.perform(actionName)

        background: Rectangle {
            radius: Theme.radiusSmall
            color: choice.hot || choice.selected ? Theme.accentWash : Theme.hover
            border.color: choice.visualFocus ? Theme.accentInk : "transparent"
        }
        contentItem: PlainLabel {
            id: label
            text: choice.text
            color: choice.actionName === "delete" ? Theme.dangerInk
                  : choice.hot || choice.selected ? Theme.accentInk : Theme.ink
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: Theme.fontSmall
            opacity: choice.enabled ? 1 : 0.45
        }
    }

    component Pair: RowLayout {
        id: pair

        required property string caption
        required property string field
        required property string less
        required property string more

        PlainLabel {
            Layout.fillWidth: true
            text: pair.caption
            font.pixelSize: Theme.fontBody
            color: Theme.ink
        }
        Choice {
            Layout.minimumWidth: Theme.scaled(57)
            actionName: pair.field + "Down"
            enabled: !root.single || !!root.note[actionName]
            text: pair.less
            Accessible.name: pair.caption + " " + text
        }
        Choice {
            Layout.minimumWidth: Theme.scaled(57)
            actionName: pair.field + "Up"
            enabled: !root.single || !!root.note[actionName]
            text: pair.more
            Accessible.name: pair.caption + " " + text
        }
    }

    ColumnLayout {
        id: body

        spacing: Theme.scaled(7)

        RowLayout {
            PlainLabel {
                Layout.fillWidth: true
                text: root.single ? root.note.pitch + "   ·   MIDI " + root.note.midi : qsTr("Notes")
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            IconButton {
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Theme.scaled(70)
            color: Theme.hover
            radius: Theme.radiusCard

            // A relative piano roll. Show a semitone as a lane, not as a
            // change of staff position (two accidentals can share a line).
            Item {
                id: lanes

                visible: root.single
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Theme.scaled(8)
                height: Theme.scaled(33)

                Repeater {
                    model: 4
                    Rectangle {
                        required property int index
                        width: lanes.width
                        height: 1
                        y: index * lanes.height / 3
                        color: Theme.line
                    }
                }
                Rectangle {
                    id: original

                    x: parent.width / 5
                    y: parent.height / 3 + 1
                    width: parent.width * 0.38
                    height: parent.height / 3 - 2
                    color: Theme.faint
                    radius: 2
                }
                Rectangle {
                    visible: root.candidate !== "delete"
                    x: original.x
                    y: original.y - root.shift * parent.height / 3
                    height: original.height
                    width: original.width * (root.candidate.startsWith("length") && root.single
                          ? Math.min(2, root.ratio(root.note[root.candidate]) / root.ratio(root.note.length)) : 1)
                    radius: 2
                    color: Theme.accentInk
                    opacity: root.candidate.startsWith("velocity") && root.single
                             ? 0.35 + root.note[root.candidate] / 200 : 1
                }
            }

            PlainLabel {
                objectName: "noteResult"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: root.single ? 6 : parent.height / 3
                text: root.summary
                font.pixelSize: Theme.fontSmall
                color: root.candidate === "delete" ? Theme.dangerInk : Theme.accentInk
            }
        }

        Pair { caption: qsTr("Transpose"); field: "pitch"; less: "−1"; more: "+1" }
        Pair { caption: qsTr("Duration"); field: "length"; less: qsTr("Shorten"); more: qsTr("Lengthen") }
        Pair { caption: qsTr("Velocity"); field: "velocity"; less: "−10"; more: "+10" }

        RowLayout {
            visible: root.single
            spacing: 4

            Repeater {
                model: [qsTr("Accent"), qsTr("Staccato"), qsTr("Vibrato")]
                Choice {
                    required property int index
                    required property string modelData
                    Layout.fillWidth: true
                    text: modelData
                    actionName: ["accent", "staccato", "vibrato"][index]
                    selected: !!root.note[actionName]
                }
            }
        }

        RowLayout {
            visible: root.single
            spacing: 3

            Repeater {
                model: root.dynamics
                Choice {
                    required property int index
                    required property string modelData
                    Layout.fillWidth: true
                    actionName: ""
                    selected: index === root.note.dynamic
                    text: modelData
                    onHotChanged: {
                        if (hot)
                            root.candidate = "";
                        if (hot || root.dynamicIndex === index)
                            root.dynamicIndex = hot ? index : -1;
                    }
                    onClicked: {
                        root.close();
                        root.editor.setNoteDynamic(index);
                    }
                }
            }
        }

        Choice {
            actionName: "delete"
            text: root.single ? qsTr("Delete note") : qsTr("Delete selection")
        }
    }

    function ratio(value: string): real {
        const parts = value.split("/");
        return Number(parts[0]) / Number(parts[1]);
    }
}
