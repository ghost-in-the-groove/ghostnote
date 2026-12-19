// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: gallery

    signal explain(string title, string description)
    readonly property string activeTheme: Themes.current
    readonly property var choices: Themes.palettesFor(activeTheme)
    readonly property int countAcross: width < Theme.scaled(530) ? 2 : 4
    spacing: 10

    component Choice: AbstractButton {
        id: option

        required property var modelData
        required property bool isPalette
        readonly property bool chosen: modelData.id === (isPalette ? Themes.palette : Themes.current)
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        Layout.minimumWidth: 0
        implicitHeight: Theme.scaled(isPalette ? 61 : 107)
        text: modelData.name
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        Accessible.role: Accessible.RadioButton
        Accessible.checked: chosen
        Accessible.description: isPalette ? qsTr("Apply these colours to the current theme.")
                                        : qsTr("Use this theme and its saved palette.")
        function describe() {
            gallery.explain(text, Accessible.description);
        }
        onHoveredChanged: if (hovered) describe()
        onActiveFocusChanged: if (activeFocus) describe()
        onClicked: {
            if (isPalette)
                Themes.palette = modelData.id;
            else
                Themes.choose(modelData.id);
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: option.hovered ? Theme.hover : "transparent"
            border.width: option.chosen || option.visualFocus ? 2 : 0
            border.color: option.visualFocus ? Theme.ink : Theme.accent
        }
        contentItem: ColumnLayout {
            spacing: 3
            Loader {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: 5
                sourceComponent: option.isPalette ? strips : landscape
                Component {
                    id: strips
                    Item {
                        Repeater {
                            model: option.modelData.samples
                            Rectangle {
                                required property var modelData
                                required property int index
                                x: index * width
                                width: parent.width / 5
                                height: parent.height
                                color: modelData
                            }
                        }
                    }
                }
                Component {
                    id: landscape
                    Canvas {
                        onPaint: {
                            const ctx = getContext("2d");
                            ctx.reset();
                            ctx.scale(width / 200, height / 90);
                            const id = option.modelData.id;
                            const night = id === "ghostnote-dark";
                            const high = id === "high-contrast";
                            const colours = high ? ["#000000", "#000000", "#ffd60a", "#ffffff", "#ffd60a", "#000000"]
                                : night ? ["#191531", "#9275ff", "#fffbea", "#8167cc", "#493880", "#191531"]
                                : id === "sepia" ? ["#edb77e", "#fff2c8", "#fff9e4", "#c67b4a", "#995030", "#392326"]
                                : ["#b3a4ff", "#fff3ed", "#fff9e4", "#a38cea", "#7153d4", "#35296c"];
                            const sky = ctx.createLinearGradient(0, 0, 0, 85);
                            sky.addColorStop(0, colours[0]);
                            sky.addColorStop(1, colours[1]);
                            ctx.fillStyle = sky;
                            ctx.fillRect(0, 0, 200, 90);
                            if (night || high) {
                                ctx.fillStyle = "#ffffff";
                                for (let i = 1; i < 44; ++i)
                                    ctx.fillRect((i * 73) % 200, (i * i * 19) % 43, 1, 1);
                            }
                            ctx.fillStyle = colours[2];
                            ctx.beginPath();
                            ctx.arc(night ? 140 : 62, 33, 17, 0, 2 * Math.PI);
                            ctx.fill();
                            if (night) {
                                ctx.fillStyle = sky;
                                ctx.beginPath();
                                ctx.arc(148, 26, 16, 0, 2 * Math.PI);
                                ctx.fill();
                            }
                            for (let layer = 0; layer < 3; ++layer) {
                                ctx.fillStyle = colours[3 + layer];
                                ctx.beginPath();
                                ctx.moveTo(0, 90);
                                for (let x = 0; x <= 200; ++x) {
                                    const y = 44 + 14 * layer + 10 * Math.sin(x / 28 + layer * 3)
                                        + 4 * Math.cos(x / 7 + layer) + 2 * Math.sin(x * 13);
                                    ctx.lineTo(x, y);
                                }
                                ctx.lineTo(200, 90);
                                ctx.fill();
                            }
                        }
                    }
                }
            }
            PlainLabel {
                Layout.fillWidth: true
                Layout.bottomMargin: 4
                horizontalAlignment: Text.AlignHCenter
                text: option.text
                font.pixelSize: Theme.fontSmall
                color: option.chosen ? Theme.accentInk : Theme.ink
                font.weight: option.chosen ? Font.DemiBold : Font.Normal
                elide: Text.ElideRight
            }
        }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: gallery.countAcross
        columnSpacing: 10
        Repeater {
            model: [...Themes.lightThemes, ...Themes.darkThemes]
            Choice {
                isPalette: false
                objectName: "themeChoice-" + modelData.id
            }
        }
    }
    PlainLabel {
        visible: gallery.choices.length > 0
        text: qsTr("Colour palette")
        color: Theme.ink
        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
    }
    GridLayout {
        objectName: "prefRow-themePalette"
        visible: gallery.choices.length > 0
        Layout.fillWidth: true
        columns: gallery.countAcross
        columnSpacing: 10
        Repeater {
            model: gallery.choices
            Choice {
                isPalette: true
                objectName: chosen ? "prefControl-themePalette" : "paletteChoice-" + modelData.id
            }
        }
    }
}
