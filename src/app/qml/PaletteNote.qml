// SPDX-License-Identifier: AGPL-3.0-or-later
// The note the side panel works on: which it is, where, and what it has, each
// with a cross to take it off.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Column {
    id: root

    required property SymbolPanel panel
    required property CaretEditor editor
    /// The number of the caret's measure, from 1.
    property int measure: 1
    property bool narrow: false

    signal shown(PanelSymbolState symbol)
    signal menuRequested(PanelSymbolState symbol, Item over)

    spacing: 2

    component Semitone: AbstractButton {
        id: semitone

        required property int step
        required property string tip
        property string sign

        width: Theme.scaled(28)
        height: width
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        opacity: enabled ? 1 : 0.45
        Accessible.name: tip
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
        onClicked: root.panel.shift(step)

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        background: PaletteLit {
            hovered: semitone.hovered
            focused: semitone.visualFocus
        }
        contentItem: Item {
            PaletteSign {
                anchors.centerIn: parent
                sign: semitone.sign
                limit: Theme.scaled(17)
            }
        }
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: KeyMap.tip(tip, KeyNames.native(step > 0 ? "Alt+Up" : "Alt+Down"))
    }

    Item {
        width: parent.width
        height: Theme.scaled(28)

        PlainLabel {
            id: name

            anchors.baseline: where.baseline
            text: root.panel.note
            font.pixelSize: Theme.fontTitle
            font.weight: Font.Bold
            color: Theme.ink
        }
        PlainLabel {
            id: where

            anchors.verticalCenter: parent.verticalCenter
            anchors.left: name.right
            anchors.leftMargin: 6
            anchors.right: semitones.left
            readonly property string bar: qsTranslate("EffectsPalette", "measure %1").arg(root.measure)

            text: root.panel.place.length === 0 ? bar
                  : root.narrow ? root.panel.place : bar + ", " + root.panel.place
            font.pixelSize: Theme.fontBody
            elide: Text.ElideRight
            color: Theme.inkSoft
        }
        Row {
            id: semitones

            anchors.right: parent.right
            spacing: 2
            visible: root.panel.player !== "drums"

            Semitone {
                objectName: "lowerPitchTile"
                step: -1
                sign: "g:e260"
                enabled: root.panel.canLower
                tip: qsTranslate("EffectsPalette", "Down a semitone")
            }
            Semitone {
                objectName: "raisePitchTile"
                step: 1
                sign: "g:e262"
                enabled: root.panel.canRaise
                tip: qsTranslate("EffectsPalette", "Up a semitone")
            }
        }
    }

    Flow {
        width: parent.width
        spacing: 4

        Repeater {
            // By their place: a chip that stays keeps the keyboard.
            model: root.panel.present.length

            Rectangle {
                id: chip

                required property int index
                readonly property var modelData: root.panel.present[index]
                                                 ?? ({id: "", label: "", title: "", usual: false, effect: -1})
                readonly property bool active: true
                readonly property string key: modelData.usual && modelData.effect >= 0
                                              ? root.editor.effectKey(modelData.effect) : ""
                readonly property string tip: key.length > 0
                                              ? qsTranslate("EffectsPalette", "%1 (%2)").arg(modelData.label).arg(key)
                                              : modelData.label

                objectName: "chip-" + modelData.id
                width: Math.min(root.width, face.implicitWidth + off.width)
                height: Theme.scaled(26)
                radius: height / 2
                color: Qt.alpha(Theme.accentInk, 0.15)

                AbstractButton {
                    id: face

                    anchors.left: parent.left
                    anchors.right: off.left
                    height: parent.height
                    leftPadding: 10
                    rightPadding: 3
                    focusPolicy: Qt.TabFocus
                    hoverEnabled: true
                    Accessible.name: chip.modelData.title
                    Accessible.description: qsTranslate("EffectsPalette", "Show in the panel")
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()
                    Keys.onDeletePressed: off.clicked()
                    onClicked: root.shown(chip.modelData)

                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: root.menuRequested(chip.modelData, chip)
                    }

                    contentItem: PlainLabel {
                        text: chip.modelData.title
                        font.pixelSize: Theme.fontBody
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                        color: face.hovered ? Theme.accentInk : Theme.ink
                    }
                }
                AbstractButton {
                    id: off

                    objectName: "chipOff-" + chip.modelData.id
                    anchors.right: parent.right
                    width: Theme.scaled(24)
                    height: parent.height
                    focusPolicy: Qt.TabFocus
                    hoverEnabled: true
                    Accessible.name: qsTranslate("EffectsPalette", "Remove %1").arg(chip.modelData.title)
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()
                    onClicked: root.panel.remove(chip.modelData.id)

                    HoverHandler { cursorShape: Qt.PointingHandCursor }

                    contentItem: Item {
                        Icon {
                            anchors.centerIn: parent
                            width: Theme.scaled(14)
                            height: width
                            path: Icons.close
                            color: off.hovered ? Theme.accentInk : Theme.ink
                        }
                    }
                }
                Rectangle {
                    anchors.fill: parent
                    visible: face.visualFocus || off.visualFocus
                    radius: parent.radius
                    color: "transparent"
                    border.width: 2
                    border.color: Theme.accentInk
                }
            }
        }
        PlainLabel {
            visible: root.panel.present.length === 0
            height: Theme.scaled(26)
            text: qsTranslate("EffectsPalette", "No symbols yet.")
            font.pixelSize: Theme.fontBody
            verticalAlignment: Text.AlignVCenter
            color: Theme.inkSoft
        }
    }
}
