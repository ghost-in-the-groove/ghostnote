// SPDX-License-Identifier: AGPL-3.0-or-later
// The colour and the drawing of the track being set up (ADR-0485). It stays
// open while they are tried: the window behind shows each.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Sheet {
    id: root

    required property TrackDraft draft
    /// The colours the song's tracks have, as the song keeps them.
    property var used: []
    property int paletteIndex: 0

    readonly property var palettes: Themes.trackPalettes
    readonly property var shades: palettes[paletteIndex] ?? ({colours: [], shown: []})

    component Caption: PlainLabel {
        font.pixelSize: Theme.fontCaption
        font.weight: Font.DemiBold
        color: Theme.inkSoft
    }

    objectName: "addTrackLook"
    y: parent ? parent.height + 4 : 0
    margins: 8
    padding: 12
    topPadding: 10
    focus: true

    contentItem: Column {
        spacing: 8

        Caption {
            text: qsTr("Colour")
        }
        Row {
            spacing: 4

            Repeater {
                id: swatches

                model: root.shades.colours

                delegate: AbstractButton {
                    id: swatch

                    required property string modelData
                    required property int index
                    readonly property color shown: root.shades.shown[index] ?? modelData
                    readonly property bool chosen: Qt.colorEqual(modelData, root.draft.colour)
                    readonly property bool taken: root.used.some(colour => Qt.colorEqual(colour, modelData))

                    objectName: "addTrackColour-" + index
                    implicitWidth: Theme.scaled(24)
                    implicitHeight: implicitWidth
                    hoverEnabled: true
                    focusPolicy: Qt.TabFocus
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: taken ? qsTr("%1, another track has it").arg(modelData) : modelData
                    Accessible.checked: chosen
                    ToolTip.visible: hovered && taken
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: qsTr("Another track has it")
                    onClicked: root.draft.colour = modelData

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: swatch.shown
                        border.width: swatch.visualFocus || swatch.chosen ? 2 : swatch.hovered ? 1 : 0
                        border.color: swatch.visualFocus ? Theme.accentInk : Theme.ink
                    }
                    contentItem: Item {
                        Rectangle {
                            anchors.centerIn: parent
                            visible: swatch.taken
                            width: 6
                            height: 6
                            radius: 3
                            color: Theme.tintText
                        }
                    }
                }
            }
        }
        Row {
            spacing: 2

            Repeater {
                model: root.palettes

                delegate: AbstractButton {
                    id: chip

                    required property var modelData
                    required property int index
                    readonly property bool chosen: index === root.paletteIndex

                    text: modelData.name
                    implicitWidth: words.implicitWidth + Theme.scaled(14)
                    implicitHeight: Theme.scaled(24)
                    hoverEnabled: true
                    focusPolicy: Qt.TabFocus
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: chosen
                    onClicked: root.paletteIndex = index

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: chip.chosen ? Theme.accentWash : chip.hovered ? Theme.hover : "transparent"
                        border.width: chip.visualFocus ? 2 : 0
                        border.color: Theme.accentInk
                    }
                    contentItem: Item {
                        PlainLabel {
                            id: words

                            anchors.centerIn: parent
                            text: chip.text
                            font.pixelSize: Theme.fontSmall
                            color: chip.chosen ? Theme.accentInk : Theme.inkSoft
                        }
                    }
                }
            }
        }
        Caption {
            visible: drawings.count > 1
            text: qsTr("Icon")
        }
        Flickable {
            visible: drawings.count > 1
            width: icons.width + 10
            height: Math.min(icons.height, Theme.scaled(154))
            contentWidth: icons.width
            contentHeight: icons.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroll {}

            Grid {
                id: icons

                columns: 8
                spacing: 2

                Repeater {
                    id: drawings

                    model: root.draft.icons

                    delegate: AbstractButton {
                        id: drawing

                        required property string modelData
                        required property int index
                        readonly property bool chosen: modelData === root.draft.icon

                        objectName: "addTrackDrawing-" + modelData
                        implicitWidth: Theme.scaled(40)
                        implicitHeight: Theme.scaled(36)
                        hoverEnabled: true
                        focusPolicy: Qt.TabFocus
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: TrackIconNames.label(root.draft.icons[0] ?? "", modelData, index)
                        Accessible.checked: chosen
                        ToolTip.visible: hovered
                        ToolTip.delay: Theme.tipDelay
                        ToolTip.text: Accessible.name
                        onClicked: root.draft.icon = modelData

                        HoverHandler {
                            cursorShape: Qt.PointingHandCursor
                        }
                        background: Rectangle {
                            radius: Theme.radiusSmall
                            color: drawing.chosen ? Theme.accentWash : drawing.hovered ? Theme.hover : "transparent"
                            border.width: drawing.visualFocus ? 2 : drawing.chosen ? 1 : 0
                            border.color: drawing.visualFocus ? Theme.accentInk : Qt.alpha(Theme.accentInk, 0.4)
                        }
                        contentItem: Item {
                            Icon {
                                anchors.centerIn: parent
                                width: Theme.scaled(24)
                                height: width
                                solid: true
                                path: Icons.instrument(drawing.modelData)
                                color: drawing.chosen ? Theme.accentInk : Theme.ink
                            }
                        }
                    }
                }
            }
        }
    }
}
