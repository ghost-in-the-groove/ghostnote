// SPDX-License-Identifier: AGPL-3.0-or-later
// The side panel closed down to a strip: looking for a symbol, those pinned
// and used lately, and opening it again.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property SymbolPanel panel

    signal opened(bool looking)
    signal chosen(PanelSymbolState symbol, Item over)
    signal menuRequested(PanelSymbolState symbol, Item over)
    signal rested(Item over, PanelSymbolState symbol)
    signal passed(Item over)

    component StripButton: AbstractButton {
        id: button

        property bool active: false
        property string tip

        width: Theme.scaled(36)
        height: width
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.name: tip
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        background: PaletteLit {
            radius: 7
            lit: button.active
            hovered: button.hovered
            focused: button.visualFocus
        }
    }

    StripButton {
        id: look

        objectName: "stripFind"
        anchors.horizontalCenter: parent.horizontalCenter
        y: 8
        tip: qsTranslate("EffectsPalette", "Find a symbol")
        onClicked: root.opened(true)
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                path: Icons.search
                color: look.hovered ? Theme.ink : Theme.inkSoft
            }
        }
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: tip
    }
    Rectangle {
        y: look.y + look.height + 4
        width: parent.width
        height: 1
        color: Theme.line
    }
    Item {
        y: look.y + look.height + 11
        width: parent.width
        height: wide.y - y - 7
        clip: true

        Column {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 2

            Repeater {
                model: root.panel.quick

                StripButton {
                    id: quick

                    required property PanelSymbolState modelData

                    objectName: "strip-" + modelData.id
                    active: modelData.form.length > 0
                    opacity: modelData.refusal.length > 0 ? 0.38 : 1
                    tip: modelData.title
                    Accessible.role: modelData.action ? Accessible.Button : Accessible.CheckBox
                    Accessible.checked: active
                    onClicked: root.chosen(modelData, quick)
                    onHoveredChanged: hovered ? root.rested(quick, modelData) : root.passed(quick)
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        enabled: quick.modelData.forms.length > 1
                        onTapped: root.menuRequested(quick.modelData, quick)
                    }
                    contentItem: Item {
                        PaletteSign {
                            anchors.centerIn: parent
                            sign: quick.modelData.formSign(quick.modelData.shown)
                            limit: Theme.scaled(21)
                            letters: Theme.scaled(11)
                            color: quick.active ? Theme.accentInk : Theme.ink
                        }
                    }
                }
            }
        }
    }
    Rectangle {
        y: wide.y - 5
        width: parent.width
        height: 1
        color: Theme.line
    }
    StripButton {
        id: wide

        objectName: "stripOpen"
        anchors.horizontalCenter: parent.horizontalCenter
        y: parent.height - height - 8
        tip: qsTranslate("EffectsPalette", "Open the panel")
        onClicked: root.opened(false)
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                path: Icons.chevronRight
                color: wide.hovered ? Theme.ink : Theme.inkSoft
            }
        }
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: tip
    }
}
