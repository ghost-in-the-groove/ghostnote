// SPDX-License-Identifier: AGPL-3.0-or-later
// The colour and the strength of a mark over the score, in Settings
// (ADR-0491): the colours to choose from, one of the reader's own, how strong
// it is and, when it would be hard to tell, why.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Column {
    id: root

    required property var entry
    required property PreferenceValues values
    /// How wide it may be.
    required property real room
    readonly property real em: Theme.fontBody
    readonly property var look: Theme.marks[entry.mark]
    readonly property var colours: ScoreMarks.swatches(Theme.pageDark, Themes.page)
    readonly property bool own: String(look.id).startsWith("#")
    readonly property Item focusItem: swatches.children.length > 1
                                      ? tones.itemAt(Math.max(0, colours.findIndex(tone => tone.id === look.id))) : null

    /// A colour is under the pointer without being chosen; undefined as it
    /// stops being.
    signal tried(var value)
    signal used
    signal colourRequested(color from)

    function choose(id: string) {
        values.write(entry.prefId, values.markText(id, look));
        used();
    }

    spacing: 0.5 * em

    Row {
        id: swatches

        spacing: 4
        Accessible.role: Accessible.Grouping
        Accessible.name: qsTr("Colour: %1").arg(root.entry.title)

        Repeater {
            id: tones

            model: root.colours

            ColourSwatch {
                id: tone

                required property int index
                required property var modelData

                function step(delta: int) {
                    const next = tones.itemAt((index + delta + tones.count) % tones.count);
                    next.forceActiveFocus(Qt.TabFocusReason);
                    next.clicked();
                }

                objectName: "prefChoice-" + root.entry.prefId + "-" + modelData.id
                text: modelData.name
                chosen: root.look.id === modelData.id
                shown: modelData.colour
                // Not taken from the one with the keyboard: Qt refuses.
                focusPolicy: chosen || activeFocus || (root.own && index === 0) ? Qt.TabFocus : Qt.NoFocus
                onClicked: root.choose(modelData.id)
                onHoveredChanged: root.tried(hovered ? root.values.markText(modelData.id, root.look) : undefined)
                Keys.onLeftPressed: step(-1)
                Keys.onRightPressed: step(1)
            }
        }
        ColourSwatch {
            objectName: "prefChoice-" + root.entry.prefId + "-other"
            text: qsTr("Another colour…")
            chosen: root.own
            shown: root.own ? root.look.colour : "transparent"
            focusPolicy: Qt.TabFocus
            onClicked: root.colourRequested(root.look.colour)

            Icon {
                anchors.centerIn: parent
                visible: !root.own
                width: 12
                height: 12
                path: Icons.plus
                color: Theme.pageInk
            }
        }
    }
    Row {
        spacing: 0.6 * root.em

        PlainLabel {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Opacity")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        Fader {
            objectName: "markStrength-" + root.entry.mark
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: 11 * root.em
            from: 2
            to: 80
            stepSize: 1
            snapMode: Slider.SnapAlways
            value: root.look.strength
            Accessible.name: qsTr("Opacity of %1").arg(root.entry.title)
            onMoved: {
                root.values.setMarkStrength(root.entry.mark, Math.round(value));
                root.used();
            }
        }
        PlainLabel {
            anchors.verticalCenter: parent.verticalCenter
            width: 3 * root.em
            horizontalAlignment: Text.AlignRight
            text: root.look.strength + " %"
            font: Theme.figures(Theme.fontBody)
            color: Theme.ink
        }
        // Beside it: a line of its own would move the marks below under the pointer.
        PlainLabel {
            objectName: "markWarning-" + root.entry.mark
            anchors.verticalCenter: parent.verticalCenter
            visible: text.length > 0
            width: Math.min(implicitWidth, root.room - x)
            text: root.look.warning
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSmall
            color: Theme.dangerInk
        }
    }
}
