// SPDX-License-Identifier: AGPL-3.0-or-later
// The volumes of the microphones the sampled kit was recorded with (ADR-0515).
// They move while the song plays, as a track's volume does.
import QtQuick
import Ghostnote.App

Column {
    id: root

    required property PercussionEditor editor
    /// The groups of microphones of the kit that plays (AudioController.drumMicrophones).
    required property var microphones
    /// The fader of one moves, before the song keeps it.
    signal moved(int controller, int level)

    topPadding: microphones.length > 0 ? 4 : 0
    bottomPadding: 3 * topPadding

    Repeater {
        // By number, so that a level that changes keeps its row, and the
        // keyboard on the fader that changed it.
        model: root.microphones.length
        delegate: Row {
            id: row
            required property int index
            readonly property var own: root.microphones[index]
                ?? { "controller": 0, "level": 0, "full": 1, "name": "" }
            readonly property int level: root.editor.microphones[own.controller] ?? own.level
            height: Theme.toolSmall + 5
            spacing: 5

            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                width: 179 // the faders over those of the drums
                text: row.own.name
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
                elide: Text.ElideRight
            }
            Fader {
                id: fader
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(240, root.width * 0.35)
                from: 0
                to: 127
                stepSize: 1
                value: row.level
                tip: qsTr("Volume of %1").arg(row.own.name)
                onMoved: root.moved(row.own.controller, value)
                onReleased: {
                    if (value !== row.level)
                        root.editor.mixMicrophone(row.own.controller, value === row.own.level ? -1 : value);
                }
            }
            PlainLabel {
                objectName: "microphoneLevel"
                // By tenths, + 0 so that none is written "-0.0".
                readonly property real db: Math.round(200 * Math.log10(fader.value / 127 * row.own.full)) / 10 + 0
                anchors.verticalCenter: parent.verticalCenter
                width: 64
                color: Theme.inkSoft
                font: Theme.figuresCaption
                text: isFinite(db) ? (db > 0 ? "+" : "") + db.toLocaleString(Qt.locale(), "f", 1) + " dB" : "−∞ dB"
            }
            Chip {
                anchors.verticalCenter: parent.verticalCenter
                visible: row.level !== row.own.level
                text: qsTr("Reset")
                tip: qsTr("As loud as the kit has it")
                Accessible.name: qsTr("Reset %1").arg(row.own.name)
                onClicked: root.editor.mixMicrophone(row.own.controller, -1)
            }
        }
    }
}
