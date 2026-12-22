// SPDX-License-Identifier: AGPL-3.0-or-later
// Hover and keyboard focus audition a presentation on the original timeline.
// Activation is the only route from a candidate to a saved preference.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property int mode
    required property bool compact
    required property bool highlight
    required property int labelStyle

    property int candidateMode: -1
    property int candidateLabels: -1
    property bool tryCompact: false
    property bool tryHighlight: false
    property bool tryDefaults: false

    signal chooseMode(int next)
    signal chooseLabels(int next)
    signal toggleCompact()
    signal toggleHighlight()
    signal restore()

    objectName: "timelineOptions"
    parent: Overlay.overlay
    margins: 6
    focus: true
    implicitWidth: Math.max(Theme.scaled(360), controls.implicitWidth + leftPadding + rightPadding)
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    function clearPreview() {
        candidateMode = candidateLabels = -1;
        tryCompact = tryHighlight = tryDefaults = false;
    }

    function tryOption(which: string, active: bool) {
        if (active)
            clearPreview();
        if (which === "defaults")
            tryDefaults = active;
        else if (which === "compact")
            tryCompact = active;
        else
            tryHighlight = active;
    }

    onAboutToHide: clearPreview()

    ColumnLayout {
        id: controls

        spacing: Theme.scaled(9)

        RowLayout {
            Layout.fillWidth: true

            PlainLabel {
                Layout.fillWidth: true
                text: qsTr("Timeline")
                color: Theme.ink
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            IconButton {
                iconPath: Icons.undo
                tip: qsTr("Restore defaults")
                onHoveredChanged: root.tryOption("defaults", hovered)
                onVisualFocusChanged: root.tryOption("defaults", visualFocus)
                onClicked: {
                    root.clearPreview();
                    root.restore();
                }
            }
            IconButton {
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }

        RowLayout {
            spacing: Theme.scaled(5)

            Repeater {
                id: modes

                model: [qsTr("Waveform"), qsTr("Dynamics"), qsTr("Sections"), qsTr("Measures")]

                delegate: AbstractButton {
                    id: choice

                    required property int index
                    required property string modelData
                    readonly property bool selected: root.mode === index
                    readonly property bool hot: root.candidateMode === index

                    objectName: "timelineMode" + index
                    Layout.fillWidth: true
                    Layout.preferredWidth: Math.max(Theme.scaled(72), caption.implicitWidth + 10)
                    implicitHeight: Theme.scaled(68)
                    text: modelData
                    hoverEnabled: true
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: selected
                    onHoveredChanged: {
                        if (hovered)
                            root.clearPreview();
                        if (hovered || root.candidateMode === index)
                            root.candidateMode = hovered ? index : -1;
                    }
                    onVisualFocusChanged: {
                        if (visualFocus)
                            root.clearPreview();
                        if (visualFocus || root.candidateMode === index)
                            root.candidateMode = visualFocus ? index : -1;
                    }
                    onClicked: {
                        root.clearPreview();
                        root.chooseMode(index);
                    }
                    Keys.onLeftPressed: modes.itemAt((index + modes.count - 1) % modes.count).forceActiveFocus(Qt.TabFocusReason)
                    Keys.onRightPressed: modes.itemAt((index + 1) % modes.count).forceActiveFocus(Qt.TabFocusReason)
                    Keys.onReturnPressed: click()
                    Keys.onEnterPressed: click()

                    background: Rectangle {
                        radius: Theme.radiusCard
                        color: choice.selected || choice.hot ? Theme.accentWash : Theme.hover
                        border.color: choice.selected || choice.visualFocus ? Theme.accentInk : Theme.line
                        border.width: choice.visualFocus ? 2 : 1
                    }
                    contentItem: Column {
                        spacing: Theme.scaled(6)
                        topPadding: Theme.scaled(12)

                        Item {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: Theme.scaled(50)
                            height: Theme.scaled(23)

                            SongProfile {
                                anchors.fill: parent
                                visible: choice.index < 2
                                mode: choice.index
                                levels: [0.2, 0.46, 0.86, 0.65, 0.5, 0.28, 0.38, 0.64, 0.5, 0.34,
                                         0.23, 0.18, 0.32, 0.5, 0.74, 0.82, 0.6, 0.35, 0.2]
                                ink: caption.color
                            }
                            Rectangle {
                                visible: choice.index === 3
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width
                                height: 1
                                color: caption.color
                            }
                            Repeater {
                                model: choice.index === 2 ? 4 : choice.index === 3 ? 17 : 0
                                delegate: Rectangle {
                                    required property int index
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: choice.index === 2 ? index * parent.width / 4 : index * parent.width / 16
                                    width: choice.index === 2 ? parent.width / 4 - 2 : 1
                                    height: Theme.scaled(choice.index === 2 ? 13 : index % 4 === 0 ? 17 : 8)
                                    radius: 2
                                    color: caption.color
                                    opacity: choice.index === 2 && index % 2 ? 0.54 : 1
                                }
                            }
                        }
                        PlainLabel {
                            id: caption

                            anchors.horizontalCenter: parent.horizontalCenter
                            text: choice.text
                            font.pixelSize: Theme.fontSmall
                            color: choice.hot || choice.selected ? Theme.accentInk : Theme.inkSoft
                        }
                    }
                }
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }

        Option {
            text: qsTr("Compact")
            checked: root.compact
            onTryingChanged: root.tryOption("compact", trying)
            onClicked: {
                root.clearPreview();
                root.toggleCompact();
            }
        }
        Option {
            text: qsTr("Highlight played part")
            checked: root.highlight
            onTryingChanged: root.tryOption("highlight", trying)
            onClicked: {
                root.clearPreview();
                root.toggleHighlight();
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }

        RowLayout {
            spacing: Theme.scaled(12)

            PlainLabel {
                Layout.fillWidth: true
                text: qsTr("Labels")
                font.pixelSize: Theme.fontBody
                color: Theme.ink
            }
            SegmentedControl {
                labels: [qsTr("Hidden"), qsTr("Name"), qsTr("No. and name")]
                sidePadding: Theme.scaled(8)
                currentIndex: root.labelStyle
                onPreviewed: index => {
                    if (index >= 0)
                        root.clearPreview();
                    root.candidateLabels = index;
                }
                onActivated: index => {
                    root.clearPreview();
                    root.chooseLabels(index);
                }
            }
        }
    }

    component Option: AbstractButton {
        id: toggle

        readonly property bool trying: hovered || visualFocus
        Layout.fillWidth: true
        hoverEnabled: true
        implicitHeight: Theme.control
        Accessible.role: Accessible.CheckBox
        Accessible.checked: checked
        Keys.onReturnPressed: click()

        background: Rectangle {
            radius: Theme.radiusSmall
            color: toggle.trying ? Theme.hover : "transparent"
            border.color: toggle.visualFocus ? Theme.accentInk : "transparent"
        }

        contentItem: RowLayout {
            PlainLabel {
                Layout.fillWidth: true
                text: toggle.text
                font.pixelSize: Theme.fontBody
                color: Theme.ink
            }
            Rectangle {
                implicitWidth: Theme.scaled(35)
                implicitHeight: Theme.scaled(20)
                radius: height / 2
                color: toggle.checked ? Theme.accent : Theme.inkSoft

                Rectangle {
                    x: toggle.checked ? parent.width - width - 3 : 3
                    y: 3
                    width: height
                    height: parent.height - 6
                    radius: height / 2
                    color: Theme.accentText
                }
            }
        }
    }
}
