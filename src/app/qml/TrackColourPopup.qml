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
    property Item sampleSwatch: null
    readonly property string customCode: custom.text.startsWith("#") ? custom.text : "#" + custom.text
    readonly property color typedColour: /^#[0-9a-fA-F]{6}$/.test(customCode)
                                         ? Themes.shownTrackColour(customCode) : Theme.trackHue(track)
    readonly property color sampleColour: sampleSwatch ? sampleSwatch.shown : typedColour

    readonly property var palettes: Themes.trackPalettes
    readonly property var palette: palettes[Math.min(paletteIndex, palettes.length - 1)] ?? ({})
    readonly property color current: document.trackColours[track] ?? "transparent"
    readonly property string trackName: document.trackNames[track] ?? ""
    // The colours the song's other tracks have, each once; none while it is
    // closed, which every edit of a track would make again.
    readonly property var songColours: {
        const seen = new Set();
        const list = [];
        if (!visible)
            return list;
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
        sampleSwatch = null;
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
    width: Math.max(256, Theme.scaled(256))
    margins: 8
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    TrackIconPicker {
        id: icons
        document: root.document
    }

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
        onHoveredChanged: updateSample()
        onVisualFocusChanged: updateSample()
        function updateSample() {
            if (hovered || visualFocus)
                root.sampleSwatch = swatch;
            else if (root.sampleSwatch === swatch)
                root.sampleSwatch = null;
        }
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

        PlainLabel {
            Layout.fillWidth: true
            text: qsTr("Track colour")
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.ink
            elide: Text.ElideRight
        }

        TextButton {
            objectName: "chooseTrackIcon"
            Layout.fillWidth: true
            text: qsTr("Change icon")
            onClicked: {
                const from = root.parent;
                root.close();
                icons.openFor(root.track, from);
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: 4

            PlainLabel {
                height: Theme.control
                verticalAlignment: Text.AlignVCenter
                text: qsTr("Palette")
                font.pixelSize: Theme.fontBody
                color: Theme.inkSoft
            }
            PopupComboBox {
                objectName: "trackPalettePicker"
                model: root.palettes
                textRole: "name"
                popupWidthLimit: Theme.scaled(150)
                currentIndex: root.paletteIndex
                onActivated: index => root.paletteIndex = index
                Accessible.name: qsTr("Palette")
            }
        }

        Rectangle {
            objectName: "trackColourPreview"
            Layout.fillWidth: true
            implicitHeight: Theme.scaled(46)
            color: Qt.alpha(root.sampleColour, 0.1)
            border.color: Qt.alpha(root.sampleColour, 0.3)
            radius: Theme.radiusSmall

            RowLayout {
                anchors.fill: parent
                anchors.margins: 9
                spacing: 8

                Rectangle {
                    Layout.fillHeight: true
                    implicitWidth: 5
                    radius: 2
                    color: root.sampleColour
                }
                PlainLabel {
                    Layout.fillWidth: true
                    text: root.trackName
                    elide: Text.ElideRight
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }
                Row {
                    spacing: 3
                    Repeater {
                        model: 4
                        Rectangle {
                            width: 12
                            height: 18
                            radius: 3
                            color: root.sampleColour
                        }
                    }
                }
            }
        }

        GridLayout {
            objectName: "trackPaletteColours"
            Layout.alignment: Qt.AlignHCenter
            columns: 6
            columnSpacing: 8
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
            Flickable {
                id: songView

                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(96, songSwatches.implicitHeight)
                contentHeight: songSwatches.implicitHeight
                contentWidth: width
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: Scroll {}
                Flow {
                    id: songSwatches

                    width: parent.width - 10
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
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Rectangle {
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
                radius: Theme.radiusSmall
                color: custom.acceptableInput ? root.typedColour : "transparent"
                border.width: 1
                border.color: Theme.line
                HoverHandler { id: colourHover }
                ToolTip.visible: colourHover.hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("Colours are adjusted to the theme so they stay easy to read.")
            }
            Field {
                id: custom

                objectName: "trackColourCode"
                Layout.preferredWidth: Theme.scaled(97)
                placeholderText: "#rrggbb"
                font.family: Theme.figures(Theme.fontBody).family
                validator: RegularExpressionValidator {
                    regularExpression: /#?[0-9a-fA-F]{6}/
                }
                Accessible.name: qsTr("Colour code")
                onAccepted: root.choose(root.customCode)
            }
            Item { Layout.fillWidth: true }
            TextButton {
                text: qsTr("Use")
                kind: "main"
                enabled: custom.acceptableInput
                onClicked: custom.accepted()
            }
        }
    }
}
