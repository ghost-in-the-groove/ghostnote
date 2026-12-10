// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's colour, chosen from palettes, from the other tracks' colours or
// typed as #rrggbb (ADR-0419). Each swatch shows the colour as the theme
// will: the song keeps the colour chosen, the window brings it to what reads
// on its surfaces.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property ScoreDocument document
    /// The track whose colour is chosen; -1 before the first opening.
    property int track: -1
    /// The palette shown, kept from one opening to the next.
    property int paletteIndex: 0

    readonly property var palettes: Themes.trackPalettes
    readonly property var palette: palettes[Math.min(paletteIndex, palettes.length - 1)] ?? ({})
    readonly property color current: document.trackColours[track] ?? "transparent"
    readonly property string trackName: document.trackNames[track] ?? ""
    // The colours the song's other tracks have, each once.
    readonly property var songColours: {
        const seen = new Set();
        const list = [];
        const stored = document.trackColours;
        for (let t = 0; t < stored.length; ++t) {
            const hex = stored[t].toString();
            if (t !== track && !seen.has(hex)) {
                seen.add(hex);
                list.push({stored: hex, shown: Theme.trackHue(t), name: document.trackNames[t] ?? ""});
            }
        }
        return list;
    }

    /// Opens under `from` for `track`.
    function openFor(track: int, from: Item) {
        root.track = track;
        parent = from;
        x = 0;
        y = from.height + 4;
        custom.text = current.toString();
        open();
    }

    // Closes first: the change rebuilds the track lists, `from` among them.
    function choose(stored: string) {
        const chosen = track;
        close();
        document.setTrackColour(chosen, stored);
    }

    objectName: "trackColourPopup"
    width: 236
    margins: 8
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    component Swatch: AbstractButton {
        id: swatch

        required property string stored
        required property color shown
        property string name
        readonly property bool chosen: Qt.colorEqual(stored, root.current)

        implicitWidth: 28
        implicitHeight: 28
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.RadioButton
        Accessible.name: name.length > 0 ? name : stored
        Accessible.checked: chosen
        onClicked: root.choose(stored)
        Keys.onReturnPressed: root.choose(stored)
        Keys.onEnterPressed: root.choose(stored)

        background: Rectangle {
            radius: Theme.radiusSmall
            color: swatch.shown
            border.width: swatch.visualFocus || swatch.chosen ? 2 : swatch.hovered ? 1 : 0
            border.color: swatch.visualFocus ? Theme.accentInk : Theme.ink
            scale: swatch.pressed ? 0.92 : 1.0

            Behavior on scale {
                NumberAnimation {
                    duration: Theme.quick
                }
            }
        }
        contentItem: Icon {
            visible: swatch.chosen
            path: Icons.check
            lineWidth: 2.4
            color: Theme.tintText
        }

        ToolTip.visible: hovered && !swatch.pressed
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: name.length > 0 ? qsTr("%1 · %2", "a colour's name and its code").arg(name).arg(stored)
                                      : stored
    }

    contentItem: ColumnLayout {
        spacing: 10

        Label {
            Layout.fillWidth: true
            text: root.trackName.length > 0 ? qsTr("Colour of %1").arg(root.trackName)
                                            : qsTr("Track colour")
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.ink
            elide: Text.ElideRight
        }

        Flow {
            Layout.fillWidth: true
            spacing: 4

            Repeater {
                model: root.palettes

                Chip {
                    required property int index
                    required property var modelData

                    objectName: "trackPalette" + index
                    text: modelData.name
                    on: root.paletteIndex === index
                    implicitHeight: 24
                    onClicked: root.paletteIndex = index
                }
            }
        }

        GridLayout {
            objectName: "trackPaletteColours"
            columns: 6
            columnSpacing: 6
            rowSpacing: 6

            Repeater {
                model: (root.palette.colours ?? []).length

                Swatch {
                    required property int index

                    stored: root.palette.colours[index]
                    shown: root.palette.shown[index]
                    name: root.palette.name
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: root.songColours.length > 0
            spacing: 6

            Label {
                text: qsTr("In this song")
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
            Flow {
                Layout.fillWidth: true
                spacing: 6

                Repeater {
                    model: root.songColours

                    Swatch {
                        required property var modelData

                        stored: modelData.stored
                        shown: modelData.shown
                        name: modelData.name
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Rectangle {
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
                radius: Theme.radiusSmall
                color: custom.acceptableInput ? Themes.shownTrackColour(custom.text) : "transparent"
                border.width: 1
                border.color: Theme.line
            }
            Field {
                id: custom

                objectName: "trackColourCode"
                Layout.fillWidth: true
                placeholderText: "#rrggbb"
                font.family: Theme.figures(Theme.fontBody).family
                validator: RegularExpressionValidator {
                    regularExpression: /#?[0-9a-fA-F]{6}/
                }
                Accessible.name: qsTr("Colour code")
                onAccepted: root.choose(text.startsWith("#") ? text : "#" + text)
            }
            TextButton {
                text: qsTr("Use")
                enabled: custom.acceptableInput
                onClicked: custom.accepted()
            }
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("Colours are adjusted to the theme so they stay easy to read.")
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
        }
    }
}
