// SPDX-License-Identifier: AGPL-3.0-or-later
// The dynamics, from the softest to the loudest, on one strip.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Column {
    id: root

    required property PanelSymbolState symbol
    property bool narrow: false

    readonly property int columns: narrow ? 4 : 8

    signal chosen(string form)
    signal rested(Item over, string form)
    signal passed(Item over)

    spacing: 1

    Rectangle {
        width: parent.width
        height: strip.height
        radius: 7
        color: Theme.surface

        Grid {
            id: strip

            width: parent.width
            columns: root.columns
            Accessible.role: Accessible.Grouping
            Accessible.name: root.symbol.name

            Repeater {
                model: root.symbol.forms

                AbstractButton {
                    id: level

                    required property var modelData
                    readonly property bool active: root.symbol.form === modelData.id
                    readonly property string tip: modelData.name

                    objectName: "form-dynamic-" + modelData.id
                    width: root.width / root.columns
                    height: Theme.scaled(38)
                    focusPolicy: Qt.TabFocus
                    hoverEnabled: true
                    opacity: root.symbol.refusal.length > 0 && !active ? 0.45 : 1
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: tip
                    Accessible.checked: active
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()
                    onClicked: root.chosen(modelData.id)
                    onHoveredChanged: hovered ? root.rested(level, modelData.id) : root.passed(level)
                    onVisualFocusChanged: visualFocus ? root.rested(level, modelData.id) : root.passed(level)

                    HoverHandler { cursorShape: Qt.PointingHandCursor }

                    background: PaletteLit {
                        lit: level.active
                        hovered: level.hovered
                        focused: level.visualFocus
                    }
                    contentItem: Item {
                        PaletteSign {
                            anchors.centerIn: parent
                            sign: level.modelData.sign
                            limit: Theme.scaled(30)
                            color: level.active ? Theme.accentInk : Theme.ink
                        }
                    }
                }
            }
        }
    }
    Item {
        width: parent.width
        height: softer.implicitHeight

        PlainLabel {
            id: softer

            x: 3
            text: qsTranslate("EffectsPalette", "softer")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        PlainLabel {
            anchors.right: parent.right
            anchors.rightMargin: 3
            text: qsTranslate("EffectsPalette", "louder")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
    }
}
