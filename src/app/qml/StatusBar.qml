// SPDX-License-Identifier: AGPL-3.0-or-later
// The status bar along the bottom of the window: where the caret is and what
// the score holds at the left; an audio export being rendered, the layout and
// the zoom at the right.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: root

    required property ScoreDocument document
    // What is at the document's caret, read and edited.
    required property CaretEditor editor
    /// The view of the score: its page and its zoom.
    required property ScoreView view

    /// A click on the changes made on import asks to read them.
    signal importWarningsRequested
    /// A click on the count of layout issues asks to list them (ADR-0150).
    signal layoutIssuesRequested
    /// A click on the count of measures that do not add up asks to list them.
    signal measureIssuesRequested
    /// The chevron at the right edge opens or closes the lower panel.
    signal lowerPanelToggled

    /// The lower panel is open: the chevron points down to close it.
    property bool lowerPanelOpen: false

    component Dot: Rectangle {
        implicitWidth: 3
        implicitHeight: 3
        radius: 1.5
        color: Theme.faint
    }

    component Note: PlainLabel {
        font.pixelSize: Theme.fontSmall
        font.features: {
            "tnum": 1
        }
        color: Theme.inkSoft
    }

    // A group of small tools on one ground.
    component Group: Rectangle {
        default property alias tools: groupRow.data

        implicitWidth: groupRow.implicitWidth
        implicitHeight: 24
        radius: Theme.radiusSmall
        color: Theme.hover

        Row {
            id: groupRow

            anchors.centerIn: parent
        }
    }

    // A count of what needs a look, in the warning colour: a click, or Space
    // once Tab has reached it (ADR-0235), lists what it counts.
    component Notice: AbstractButton {
        id: notice

        implicitWidth: implicitContentWidth + leftPadding + rightPadding
        implicitHeight: implicitContentHeight + topPadding + bottomPadding
        padding: 0
        hoverEnabled: true
        focusPolicy: Qt.TabFocus

        contentItem: Label {
            text: notice.text
            font.pixelSize: Theme.fontSmall
            font.underline: notice.hovered
            color: Theme.warning
        }

        background: Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            radius: 3
            color: "transparent"
            border.width: notice.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }

    component SmallTool: IconButton {
        implicitWidth: 26
        implicitHeight: 24
        padding: 3
        leftPadding: 5
        rightPadding: 5
    }

    implicitHeight: 30
    color: Theme.bar

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 8
        spacing: 9

        // Where typing goes.
        PlainLabel {
            objectName: "caretStatus"
            visible: text.length > 0
            text: root.document.caretPage >= 0 ? root.editor.caretStatus : ""
            font.pixelSize: Theme.fontSmall
            font.features: {
                "tnum": 1
            }
            color: Theme.ink
            elide: Text.ElideRight
            Layout.maximumWidth: root.width * 0.4
        }
        // Typing inserts beats instead of changing them.
        Label {
            objectName: "insertModeLabel"
            visible: root.document.insertMode
            text: qsTr("Insert")
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            color: Theme.accentInk
        }
        Dot {
            visible: root.document.caretPage >= 0
        }
        // Strips have no page numbers.
        Note {
            visible: !root.document.showsStrips
            text: qsTr("Page %1 of %2").arg(root.view.currentPage).arg(root.document.pageCount)
        }
        Dot {
            visible: !root.document.showsStrips
        }
        Note {
            text: qsTr("%n measure(s)", "", root.document.measureCount)
        }
        // What opening the file changed or left out, to read again.
        Dot {
            visible: root.document.importWarnings.length > 0
        }
        Notice {
            objectName: "importWarningsLabel"
            visible: root.document.importWarnings.length > 0
            text: qsTr("%n change(s) on import", "", root.document.importWarnings.length)
            onClicked: root.importWarningsRequested()
        }
        // The voices that do not fill their measure (ADR-0021): made only
        // while there are some.
        Loader {
            active: root.document.measureIssueCount > 0
            visible: active

            sourceComponent: Row {
                spacing: 9

                Dot {
                    anchors.verticalCenter: parent.verticalCenter
                }
                Notice {
                    objectName: "measureIssuesLabel"
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("%n measure(s) do not add up", "",
                               root.document.measureIssueCount)
                    onClicked: root.measureIssuesRequested()
                }
            }
        }
        // What the layout could not keep (ADR-0150): made only while there is
        // something to tell.
        Loader {
            active: root.document.layoutIssueCount > 0
            visible: active

            sourceComponent: Row {
                spacing: 9

                Dot {
                    anchors.verticalCenter: parent.verticalCenter
                }
                Notice {
                    objectName: "layoutIssuesLabel"
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("%n layout issue(s)", "", root.document.layoutIssueCount)
                    onClicked: root.layoutIssuesRequested()
                }
            }
        }
        Item {
            Layout.fillWidth: true
        }

        // An audio export rendering on the worker (ADR-0250): how far it got,
        // and a button that stops it. Made only while there is one.
        Loader {
            active: root.document.audioExporting
            visible: active

            sourceComponent: Row {
                spacing: 6

                Note {
                    objectName: "audioExportLabel"
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Exporting %1 · %2 %").arg(root.document.audioExportName)
                                                       .arg(Math.floor(root.document.audioExportProgress * 100))
                }
                ProgressBar {
                    objectName: "audioExportProgress"
                    anchors.verticalCenter: parent.verticalCenter
                    width: 72
                    value: root.document.audioExportProgress
                    Accessible.name: qsTr("Audio export")
                }
                SmallTool {
                    objectName: "stopAudioExportButton"
                    enabled: root.document.audioExportCanStop
                    anchors.verticalCenter: parent.verticalCenter
                    iconPath: Icons.close
                    tip: qsTr("Stop exporting")
                    onClicked: root.document.stopAudioExport()
                }
            }
        }

        // Pages or one continuous scroll (ADR-0057).
        Group {
            SmallTool {
                objectName: "pageViewButton"
                iconPath: Icons.pageView
                tip: qsTr("Page view")
                checked: !root.document.continuous
                onClicked: root.document.continuous = false
            }
            SmallTool {
                objectName: "continuousViewButton"
                iconPath: Icons.continuousView
                tip: qsTr("Continuous view")
                checked: root.document.continuous
                onClicked: root.document.continuous = true
            }
        }

        // Zoom: out, the level (a click fits the width), in.
        Group {
            SmallTool {
                enabled: root.view.zoom > root.view.minZoom
                iconPath: Icons.zoomOut
                tip: qsTr("Zoom out")
                keys: KeyMap.labels["view.zoomOut"] ?? ""
                onClicked: root.view.zoomOut()
            }

            AbstractButton {
                id: zoomLevel

                implicitWidth: 48
                implicitHeight: 24
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                text: Math.round(root.view.zoom * 100) + "%"
                Accessible.name: qsTr("Zoom: %1").arg(text)
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: KeyMap.tip(qsTr("Fit the page width"), KeyMap.labels["view.fitWidth"] ?? "")
                onClicked: root.view.fitWidth()

                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: zoomLevel.down ? Theme.pressed : zoomLevel.hovered ? Theme.hover : "transparent"
                    border.width: zoomLevel.visualFocus ? 2 : 0
                    border.color: Theme.accentInk
                }

                contentItem: Label {
                    text: zoomLevel.text
                    font.pixelSize: Theme.fontSmall
                    font.features: {
                        "tnum": 1
                    }
                    color: Theme.ink
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }

            SmallTool {
                enabled: root.view.zoom < root.view.maxZoom
                iconPath: Icons.zoomIn
                tip: qsTr("Zoom in")
                keys: KeyMap.labels["view.zoomIn"] ?? ""
                onClicked: root.view.zoomIn()
            }
        }

        // Always at the corner: the lower panel, opened and closed.
        SmallTool {
            objectName: "lowerPanelChevron"
            iconPath: root.lowerPanelOpen ? Icons.chevronDown : Icons.chevronUp
            tip: root.lowerPanelOpen ? qsTr("Hide the lower panel") : qsTr("Show the lower panel")
            keys: KeyMap.labels["view.pianoRoll"] ?? ""
            onClicked: root.lowerPanelToggled()
        }
    }
}
