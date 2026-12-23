// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: button

    required property PercussionPane pane
    required property int code
    required property int order
    required property bool illustration
    required property bool list
    readonly property bool selected: pane.variation === code
    readonly property bool lit: pane.flashed === code || pane.editor.active.includes(code)
    readonly property int midi: pane.catalog[code]?.midi ?? code
    readonly property string hint: (code === 35 ? pane.pieceTitle(code) : pane.editor.label(code))
        + " · " + qsTr("Stroke %1").arg(code)
        + " · " + qsTr("MIDI %1").arg(midi)

    objectName: "stroke" + code
    text: pane.strokeTitle(code)
    Accessible.name: hint
    Accessible.checked: selected
    Accessible.role: Accessible.RadioButton
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    ToolTip.visible: hovered
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: hint
    onClicked: pane.play(code)
    padding: 0

    background: Rectangle {
        radius: button.list ? Theme.radiusSmall : Theme.radiusCard
        border.width: button.visualFocus ? 2 : 1
        border.color: button.selected || button.visualFocus || button.lit ? Theme.accentInk
            : button.hovered ? Theme.gauge : button.list ? "transparent" : Theme.line
        color: button.down ? Qt.tint(Theme.surface, Qt.alpha(Theme.accentInk, 0.3))
            : button.selected ? Qt.tint(Theme.surface, Theme.accentWash)
            : button.hovered ? Qt.tint(Theme.surface, Theme.hover)
            : button.list ? "transparent" : Theme.surface
    }
    contentItem: Item {
        Loader {
            active: button.illustration
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(3, (title.y - height) / 2)
            width: Math.min(parent.width * 0.65, Theme.scaled(76))
            height: Math.max(0, Math.min(title.y - 6, Theme.scaled(48)))
            sourceComponent: StrokeDiagram {
                code: button.code
                piece: button.pane.selected
                electronic: button.pane.preset === 2
                selected: button.selected
            }
        }
        Icon {
            id: mark
            visible: !button.illustration
            anchors.verticalCenter: parent.verticalCenter
            x: Theme.scaled(8)
            width: Theme.scaled(16)
            height: width
            path: button.pane.symbol(button.code)
            filled: path === Icons.strokeHead
            color: button.selected ? Theme.accentInk : Theme.inkSoft
        }
        PlainLabel {
            id: title
            x: button.illustration ? 5 : mark.x + mark.width + 5
            width: Math.max(0, (button.illustration ? parent.width : number.x) - x - 5)
            y: button.illustration ? parent.height - height - Math.min(12, parent.height * 0.1)
                                   : (parent.height - height) / 2
            text: button.text
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            horizontalAlignment: button.illustration ? Text.AlignHCenter : Text.AlignLeft
            color: Theme.ink
            elide: Text.ElideRight
        }
        PlainLabel {
            id: number
            visible: button.list && button.width > Theme.scaled(195)
            anchors.verticalCenter: parent.verticalCenter
            x: cap.x - (visible ? width + 8 : 0)
            text: qsTr("MIDI %1").arg(button.midi)
            color: Theme.inkSoft
            font.pixelSize: Theme.fontCaption
        }
        Rectangle {
            id: cap
            visible: button.pane.showKeys
            width: visible ? Theme.scaled(19) : 0
            height: width
            x: parent.width - width - 7
            y: button.illustration ? 7 : (parent.height - height) / 2
            radius: 3
            color: button.selected ? Theme.accent : Theme.bar
            border.color: button.selected ? Theme.accent : Theme.line
            PlainLabel {
                anchors.centerIn: parent
                text: button.pane.keyFor(button.order)
                font.pixelSize: Theme.fontCaption
                color: button.selected ? Theme.accentText : Theme.inkSoft
            }
        }
    }
}
