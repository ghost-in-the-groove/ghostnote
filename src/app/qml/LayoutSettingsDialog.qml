// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's layout settings (ADR-0153): its paper, the size of its staves,
// its margins, how loosely its music is spaced and how far apart its staves
// and systems are at least. Nothing is laid out while they are edited: OK
// gives them to the song as one undo step, Cancel leaves it as it was.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property ScoreDocument document

    /// The settings as edited, keyed as the document's layoutSettings.
    property var draft: ({})

    /// The paper sizes offered, in millimetres.
    readonly property var papers: [
        { name: qsTr("A4, 210 × 297 mm"), width: 210, height: 297 },
        { name: qsTr("A3, 297 × 420 mm"), width: 297, height: 420 },
        { name: qsTr("A5, 148 × 210 mm"), width: 148, height: 210 },
        { name: qsTr("Letter, 8.5 × 11 in"), width: 215.9, height: 279.4 },
        { name: qsTr("Legal, 8.5 × 14 in"), width: 215.9, height: 355.6 }
    ]
    /// Which of them the settings are on, or -1 for paper of another size.
    readonly property bool landscape: draft.paperWidth > draft.paperHeight
    readonly property int paper: papers.findIndex(
        size => Math.abs(size.width - Math.min(draft.paperWidth ?? 0, draft.paperHeight ?? 0)) < 0.05
                && Math.abs(size.height - Math.max(draft.paperWidth ?? 0, draft.paperHeight ?? 0)) < 0.05)
    /// The widest margin the paper takes, a third of its shorter side.
    readonly property real widestMargin: Math.floor(Math.min(draft.paperWidth ?? 210,
                                                             draft.paperHeight ?? 297) / 3 * 10) / 10

    /// How wide the measures are: the song's own, or what Settings says.
    readonly property int measureWidth: draft.density || document.measureWidth

    /// Gives setting `name` the value `value` in the draft.
    function set(name: string, value: real) {
        const next = Object.assign({}, draft);
        next[name] = value;
        draft = next;
    }

    /// Puts the settings on paper size `index` of `papers`, the margin no
    /// wider than it takes.
    function choosePaper(index: int) {
        if (index < 0 || index >= papers.length)
            return;
        const next = Object.assign({}, draft);
        next.paperWidth = landscape ? papers[index].height : papers[index].width;
        next.paperHeight = landscape ? papers[index].width : papers[index].height;
        next.margin = Math.min(next.margin ?? 15,
                               Math.floor(Math.min(next.paperWidth, next.paperHeight) / 3 * 10) / 10);
        draft = next;
    }

    objectName: "layoutSettingsDialog"
    title: qsTr("Layout settings")
    standardButtons: Dialog.Ok | Dialog.Cancel
    onAboutToShow: {
        draft = document.layoutSettings;
        spacingToggle.on = false;
        viewport.contentY = 0;
    }
    onAccepted: document.setLayoutSettings(draft)

    component SettingLabel: PlainLabel {
        Layout.fillWidth: true
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        elide: Text.ElideRight
    }

    // A setting as a number to step or type, shown `factor` times its value
    // with `decimals` decimals, from `least` to `most` in steps of `step`.
    component SettingStepper: Stepper {
        id: stepper

        required property string setting
        property int decimals: 0
        property real factor: 1
        property real least: 0
        property real most: 20
        property real step: 1
        /// Steps of the value per unit shown.
        readonly property real unit: Math.pow(10, decimals)

        Layout.alignment: Qt.AlignRight
        from: Math.round(least * unit)
        to: Math.round(most * unit)
        stepSize: Math.max(1, Math.round(step * unit))
        value: Math.round((root.draft[setting] ?? 0) * factor * unit)
        textFromValue: (value, locale) => Number(value / unit).toLocaleString(locale, "f", decimals)
        valueFromText: (text, locale) => {
            try {
                // Nothing typed leaves it as it is.
                const number = Number.fromLocaleString(locale, text);
                return isNaN(number) ? value : Math.round(number * unit);
            } catch (error) {
                return value;
            }
        }
        validator: DoubleValidator {
            locale: stepper.locale.name
            bottom: stepper.least
            top: stepper.most
            decimals: stepper.decimals
            notation: DoubleValidator.StandardNotation
        }
        onValueModified: root.set(setting, value / unit / factor)
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
    }

    implicitWidth: Math.min(Theme.scaled(350) + 40, (parent?.width ?? 720) - 24)

    contentItem: Flickable {
        id: viewport

        implicitHeight: Math.min(form.implicitHeight, Math.max(130, (root.parent?.height ?? 720) - 154))
        contentWidth: width
        contentHeight: form.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroll {}

        GridLayout {
            id: form

            width: Math.max(0, viewport.width - (viewport.contentHeight > viewport.height ? 12 : 0))
            columns: 2
            columnSpacing: 16
            rowSpacing: 8

            // A scale drawing of the usable paper and a magnified spacing sample.
            // No score layout is requested until the dialog is accepted.
            Rectangle {
                id: layoutPreview

                objectName: "layoutPreview"
                Layout.columnSpan: 2
                Layout.fillWidth: true
                Layout.preferredWidth: Theme.scaled(350)
                Layout.bottomMargin: 4
                implicitHeight: Theme.scaled(106)
                radius: Theme.radiusCard
                color: Theme.accentWash
                readonly property bool landscape: orientation.popup.visible && orientation.highlightedIndex >= 0
                    ? orientation.highlightedIndex === 1 : root.landscape
                readonly property var size: paperChoice.popup.visible && paperChoice.highlightedIndex >= 0
                    ? root.papers[paperChoice.highlightedIndex] : null
                readonly property real shortSide: size ? size.width
                    : Math.min(root.draft.paperWidth ?? 210, root.draft.paperHeight ?? 297)
                readonly property real longSide: size ? size.height
                    : Math.max(root.draft.paperWidth ?? 210, root.draft.paperHeight ?? 297)
                readonly property real paperWidth: landscape ? longSide : shortSide
                readonly property real paperHeight: landscape ? shortSide : longSide
                readonly property real pageRatio: paperWidth / Math.max(1, paperHeight)
                readonly property real margin: Math.min(root.draft.margin ?? 15, Math.floor(shortSide / 3 * 10) / 10)
                readonly property real space: root.draft.staffSpace ?? 1.75

                Item {
                    id: pageArea

                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: Theme.scaled(126)

                    Rectangle {
                        id: paper

                        anchors.centerIn: parent
                        width: Math.min(parent.width - 18, (parent.height - 16) * layoutPreview.pageRatio)
                        height: width / Math.max(0.01, layoutPreview.pageRatio)
                        color: Theme.page
                        border.color: Theme.gauge
                        Rectangle {
                            id: printArea

                            anchors.fill: parent
                            anchors.margins: paper.width * layoutPreview.margin / Math.max(1, layoutPreview.paperWidth)
                            color: Qt.alpha(Theme.pageAccent, 0.1)
                            border.color: Theme.pageAccentInk
                            clip: true
                            // Pairs of staves illustrate the two minimum separations.
                            readonly property real unit: layoutPreview.space * paper.width / Math.max(1, layoutPreview.paperWidth)
                            readonly property real staffGap: unit * Math.max(root.draft.staffDistance ?? 6,
                                                                           2 + (root.draft.staffInkGap ?? 1))
                            readonly property real systemGap: unit * Math.max(root.draft.systemDistance ?? 10,
                                                                            2 + (root.draft.systemInkGap ?? 1))
                            readonly property real step: Math.max(5, 8 * unit + staffGap + systemGap)
                            Repeater {
                                model: root.visible ? Math.max(0, Math.min(20, Math.ceil(printArea.height / printArea.step))) : 0
                                delegate: Item {
                                    required property int index

                                    x: 2
                                    y: 2 + index * printArea.step
                                    width: Math.max(0, printArea.width - 4)
                                    height: 8 * printArea.unit + printArea.staffGap
                                    Rectangle {
                                        width: parent.width
                                        height: Math.max(1, 4 * printArea.unit)
                                        color: Qt.alpha(Theme.pageStaff, 0.58)
                                    }
                                    Rectangle {
                                        anchors.bottom: parent.bottom
                                        width: parent.width
                                        height: Math.max(1, 4 * printArea.unit)
                                        color: Qt.alpha(Theme.pageStaff, 0.58)
                                    }
                                }
                            }
                        }
                    }
                }

                ColumnLayout {
                    anchors.left: pageArea.right
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.scaled(14)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3
                    Label {
                        text: qsTr("Printable area")
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                    }
                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("%1 × %2 mm").arg((layoutPreview.paperWidth - 2 * layoutPreview.margin)
                                                        .toLocaleString(locale, "f", 1))
                            .arg((layoutPreview.paperHeight - 2 * layoutPreview.margin).toLocaleString(locale, "f", 1))
                        font.pixelSize: Theme.fontTitle
                        font.weight: Font.DemiBold
                        color: Theme.accentInk
                        elide: Text.ElideRight
                    }
                    Item {
                        id: sample

                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        readonly property real lineGap: Math.min(8, Math.max(2, 2.4 * layoutPreview.space))
                        readonly property real pitch: lineGap * 5 * root.measureWidth / 100
                        implicitHeight: 4 * lineGap + 8
                        clip: true
                        Repeater {
                            model: 5
                            delegate: Rectangle {
                                required property int index

                                width: sample.width
                                height: 1
                                y: 4 + index * sample.lineGap
                                color: Theme.gauge
                            }
                        }
                        Rectangle {
                            visible: spacingToggle.on
                            anchors.bottom: parent.bottom
                            width: parent.width * (root.draft.lastSystemFill ?? 0.6)
                            height: 2
                            color: Theme.accent
                        }
                        Repeater {
                            model: root.visible ? Math.max(0, Math.min(32, Math.floor(sample.width / sample.pitch))) : 0
                            delegate: Rectangle {
                                required property int index

                                x: (index + 0.5) * sample.pitch - width / 2
                                y: 4 + (3 - index % 4 * 0.5) * sample.lineGap - height / 2
                                width: sample.lineGap * 1.6
                                height: sample.lineGap * 1.1
                                radius: height / 2
                                rotation: -18
                                color: Theme.accentInk
                            }
                        }
                    }
                }
            }

            SettingLabel {
                text: qsTr("Paper")
            }
            PopupComboBox {
                id: paperChoice
                objectName: "layoutPaperPicker"
                Layout.alignment: Qt.AlignRight
                popupWidthLimit: Theme.scaled(196)
                takesFocus: false
                model: {
                    const names = root.papers.map(size => size.name);
                    if (root.paper < 0)
                        names.push(qsTr("%1 × %2 mm").arg(Number(root.draft.paperWidth ?? 0).toLocaleString(locale, "f", 1))
                                   .arg(Number(root.draft.paperHeight ?? 0).toLocaleString(locale, "f", 1)));
                    return names;
                }
                currentIndex: root.paper < 0 ? root.papers.length : root.paper
                onActivated: index => root.choosePaper(index)
                Accessible.name: qsTr("Paper")
            }

            SettingLabel {
                text: qsTr("Paper orientation")
            }
            PopupComboBox {
                id: orientation
                objectName: "layoutOrientationPicker"
                Layout.alignment: Qt.AlignRight
                popupWidthLimit: Theme.scaled(196)
                model: [qsTranslate("ScoreOrientationMenu", "Portrait"),
                        qsTranslate("ScoreOrientationMenu", "Landscape")]
                Accessible.name: qsTr("Paper orientation")
                currentIndex: root.landscape ? 1 : 0
                onActivated: index => {
                    if ((index === 1) !== root.landscape)
                        root.draft = Object.assign({}, root.draft, {
                            paperWidth: root.draft.paperHeight,
                            paperHeight: root.draft.paperWidth
                        });
                }
            }

            SettingLabel {
                text: qsTr("Staff space (mm)")
            }
            SettingStepper {
                setting: "staffSpace"
                decimals: 2
                least: 0.5
                most: 5
                step: 0.05
                Accessible.name: qsTr("Staff space")
                ToolTip.text: qsTr("Between two lines of a staff; smaller when many staves are shown at once")
            }

            SettingLabel {
                text: qsTr("Margins (mm)")
            }
            SettingStepper {
                setting: "margin"
                decimals: 1
                most: root.widestMargin
                Accessible.name: qsTr("Margins")
                ToolTip.text: qsTr("White on every side of the page")
            }

            SettingLabel {
                text: qsTr("Width of the measures (%)")
            }
            SettingStepper {
                objectName: "layoutMeasureWidth"
                setting: "density"
                least: 70
                most: 150
                step: 5
                value: root.measureWidth
                Accessible.name: qsTr("Width of the measures")
                ToolTip.text: qsTr("In this song: wider above 100 and narrower below")
            }

            Chip {
                objectName: "layoutMeasureWidthShared"
                Layout.columnSpan: 2
                Layout.alignment: Qt.AlignRight
                text: qsTr("As in Settings (%1 %)").arg(root.document.measureWidth)
                tip: qsTr("This song follows the width chosen in Settings for every song")
                on: !root.draft.density
                onClicked: root.set("density", on ? root.document.measureWidth : 0)
            }

            Chip {
                id: spacingToggle
                objectName: "layoutSpacingToggle"
                Layout.columnSpan: 2
                Layout.topMargin: 4
                text: qsTr("Staff and system spacing")
                tip: qsTr("At least, in staff spaces")
                onClicked: on = !on
            }

            SettingLabel {
                Layout.columnSpan: 2
                visible: spacingToggle.on
                text: qsTr("At least, in staff spaces")
                font.weight: Font.DemiBold
            }
            SettingLabel {
                visible: spacingToggle.on
                text: qsTr("Between staves")
            }
            SettingStepper {
                visible: spacingToggle.on
                setting: "staffDistance"
                decimals: 1
                step: 0.5
                Accessible.name: qsTr("Between staves")
                ToolTip.text: qsTr("From the lowest line of a staff to the top line of the next")
            }

            SettingLabel {
                visible: spacingToggle.on
                text: qsTr("Between the marks of staves")
            }
            SettingStepper {
                visible: spacingToggle.on
                setting: "staffInkGap"
                decimals: 1
                step: 0.5
                Accessible.name: qsTr("Between the marks of staves")
                ToolTip.text: qsTr("From the lowest mark of a staff to the highest of the next")
            }

            SettingLabel {
                visible: spacingToggle.on
                text: qsTr("Between systems")
            }
            SettingStepper {
                visible: spacingToggle.on
                setting: "systemDistance"
                decimals: 1
                step: 0.5
                Accessible.name: qsTr("Between systems")
                ToolTip.text: qsTr("From the lowest line of a system to the top line of the next")
            }

            SettingLabel {
                visible: spacingToggle.on
                text: qsTr("Between the marks of systems")
            }
            SettingStepper {
                visible: spacingToggle.on
                setting: "systemInkGap"
                decimals: 1
                step: 0.5
                Accessible.name: qsTr("Between the marks of systems")
                ToolTip.text: qsTr("From the lowest mark of a system to the highest of the next")
            }

            SettingLabel {
                visible: spacingToggle.on
                Layout.topMargin: 6
                text: qsTr("Fill the last system from (%)")
            }
            SettingStepper {
                visible: spacingToggle.on
                Layout.topMargin: 6
                setting: "lastSystemFill"
                factor: 100
                most: 100
                step: 5
                Accessible.name: qsTr("Fill the last system from")
                ToolTip.text: qsTr("The last system is stretched to the full width only when it is at least this full")
            }
        }
    }
}
