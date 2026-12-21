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
    onAboutToShow: draft = document.layoutSettings
    onAccepted: document.setLayoutSettings(draft)

    component SettingLabel: Label {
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

        Layout.fillWidth: true
        from: Math.round(least * unit)
        to: Math.round(most * unit)
        stepSize: Math.max(1, Math.round(step * unit))
        value: Math.round((root.draft[setting] ?? 0) * factor * unit)
        textFromValue: (value, locale) => Number(value / unit).toLocaleString(locale, "f", decimals)
        valueFromText: (text, locale) => {
            try {
                return Math.round(Number.fromLocaleString(locale, text) * unit);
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

    GridLayout {
        columns: 2
        columnSpacing: 16
        rowSpacing: 8

        SettingLabel {
            text: qsTr("Paper")
        }
        Picker {
            objectName: "layoutPaperPicker"
            Layout.preferredWidth: 200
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
        Picker {
            objectName: "layoutOrientationPicker"
            Layout.preferredWidth: 200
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
            text: qsTr("Spacing (%)")
        }
        SettingStepper {
            setting: "density"
            least: 70
            most: 150
            step: 5
            Accessible.name: qsTr("Spacing")
            ToolTip.text: qsTr("Looser above 100 and tighter below: fewer or more measures in a system")
        }

        SettingLabel {
            Layout.columnSpan: 2
            Layout.topMargin: 6
            text: qsTr("At least, in staff spaces")
            font.weight: Font.DemiBold
        }

        SettingLabel {
            text: qsTr("Between staves")
        }
        SettingStepper {
            setting: "staffDistance"
            decimals: 1
            step: 0.5
            Accessible.name: qsTr("Between staves")
            ToolTip.text: qsTr("From the lowest line of a staff to the top line of the next")
        }

        SettingLabel {
            text: qsTr("Between the marks of staves")
        }
        SettingStepper {
            setting: "staffInkGap"
            decimals: 1
            step: 0.5
            Accessible.name: qsTr("Between the marks of staves")
            ToolTip.text: qsTr("From the lowest mark of a staff to the highest of the next")
        }

        SettingLabel {
            text: qsTr("Between systems")
        }
        SettingStepper {
            setting: "systemDistance"
            decimals: 1
            step: 0.5
            Accessible.name: qsTr("Between systems")
            ToolTip.text: qsTr("From the lowest line of a system to the top line of the next")
        }

        SettingLabel {
            text: qsTr("Between the marks of systems")
        }
        SettingStepper {
            setting: "systemInkGap"
            decimals: 1
            step: 0.5
            Accessible.name: qsTr("Between the marks of systems")
            ToolTip.text: qsTr("From the lowest mark of a system to the highest of the next")
        }

        SettingLabel {
            Layout.topMargin: 6
            text: qsTr("Fill the last system from (%)")
        }
        SettingStepper {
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
