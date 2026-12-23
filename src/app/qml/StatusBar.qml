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
    /// The transport, whose device times the song's rigs.
    property AudioController audio: null

    /// A click on the changes made on import asks to read them.
    signal importWarningsRequested
    /// A click on the count of layout issues asks to list them (ADR-0150).
    signal layoutIssuesRequested
    /// A click on the count of measures that do not add up asks to list them.
    signal measureIssuesRequested
    /// The chevron at the centre of the seam above the status bar opens or
    /// closes the lower panel.
    signal lowerPanelToggled
    /// Choosing a reading direction in the score orientation menu ("vertical" or "horizontal").
    signal readingDirectionChosen(string direction)
    /// Asking to open paper and layout settings from the score orientation menu.
    signal layoutSettingsRequested

    /// The lower panel is open: the chevron points down to close it.
    property bool lowerPanelOpen: false
    /// Whether at least one tab is docked at the bottom edge.
    property bool lowerPanelAvailable: true
    /// Whether every bottom-edge tab has moved into a window of its own.
    property bool lowerPanelDetached: false
    /// The shortcut for the tab that opening the lower panel shows, if any.
    property string lowerPanelKeys: ""
    /// Active reading / scrolling direction ("vertical" or "horizontal").
    readonly property string readingDirection: view.horizontal ? "horizontal" : "vertical"
    /// Whether the song's paper is wider than it is tall.
    property bool paperLandscape: root.document
                                  ? ((root.document.layoutSettings.paperWidth ?? 0)
                                     > (root.document.layoutSettings.paperHeight ?? 0))
                                  : false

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

    component SmallTool: IconButton {
        implicitWidth: 26
        implicitHeight: 24
        padding: 3
        leftPadding: 5
        rightPadding: 5
    }

    Binding {
        target: scoreOrientationMenu
        property: "readingDirection"
        value: root.readingDirection
    }
    Binding {
        target: scoreOrientationMenu
        property: "continuous"
        value: root.document ? root.document.continuous : false
    }
    Binding {
        target: scoreOrientationMenu
        property: "paperLandscape"
        value: root.paperLandscape
    }

    z: 2
    implicitHeight: 30
    color: Theme.bar

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }

    // Hanging from the seam above the status bar, inside the bar so that it
    // covers nothing of what stands above: the lower panel, opened and closed
    // (up when closed, down when open). At the centre, or as near to it as the
    // room kept for it in the bar's row leaves it: it covers nothing there
    // either.
    AbstractButton {
        id: lowerPanelChevron

        readonly property string tip: !root.lowerPanelAvailable
                                      ? (root.lowerPanelDetached
                                         ? qsTr("All lower panel tabs are in windows of their own")
                                         : qsTr("No tab is docked at the bottom"))
                                      : root.lowerPanelOpen
                                        ? qsTr("Hide the lower panel")
                                        : qsTr("Show the lower panel")

        objectName: "lowerPanelChevron"
        x: {
            const first = statusRow.x + chevronRoom.x;
            const last = first + chevronRoom.width - width;
            return Math.round(Math.max(first, Math.min((root.width - width) / 2, last)));
        }
        y: 0
        implicitWidth: Theme.scaled(40)
        implicitHeight: Theme.scaled(16)
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        enabled: root.lowerPanelAvailable
        Accessible.role: Accessible.Button
        Accessible.name: tip
        ToolTip.visible: hovered && tip.length > 0
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: root.lowerPanelAvailable && root.lowerPanelKeys.length > 0
                      ? KeyMap.tip(tip, root.lowerPanelKeys)
                      : tip
        onClicked: root.lowerPanelToggled()

        HoverHandler {
            cursorShape: lowerPanelChevron.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        background: Rectangle {
            radius: height / 2
            color: !lowerPanelChevron.enabled
                   ? Theme.bar
                   : lowerPanelChevron.down
                     ? Theme.pressed
                     : lowerPanelChevron.hovered ? Theme.surface : Theme.bar
            border.width: lowerPanelChevron.visualFocus ? 2 : 1
            border.color: lowerPanelChevron.visualFocus
                          ? Theme.accentInk
                          : lowerPanelChevron.hovered && lowerPanelChevron.enabled
                            ? Theme.inkSoft
                            : Theme.line
            opacity: lowerPanelChevron.enabled ? 1.0 : 0.55
        }

        contentItem: Item {
            Icon {
                objectName: "lowerPanelChevronIcon"
                anchors.centerIn: parent
                width: Theme.scaled(14)
                height: Theme.scaled(14)
                path: root.lowerPanelOpen ? Icons.chevronDown : Icons.chevronUp
                color: lowerPanelChevron.hovered || lowerPanelChevron.visualFocus
                       ? Theme.ink : Theme.inkSoft
                opacity: lowerPanelChevron.enabled ? 1.0 : 0.60
            }
        }
    }

    // Only where typing goes gives way when the bar is narrow.
    RowLayout {
        id: statusRow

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
            // A layout narrows only what fills it; this one never past its text.
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.maximumWidth: Math.min(Math.ceil(implicitWidth),
                                          Math.max(Theme.scaled(120),
                                                   Math.min(root.width * 0.5,
                                                            root.width / 2 - lowerPanelChevron.width / 2 - 20)))
            ToolTip.visible: caretHover.hovered && truncated
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: text

            HoverHandler {
                id: caretHover
            }
        }
        // Typing inserts beats instead of changing them.
        Label {
            objectName: "insertModeLabel"
            visible: root.document.insertMode
            text: qsTr("Insert")
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            color: Theme.accentInk
            Layout.minimumWidth: implicitWidth
        }
        Item {
            id: chevronRoom

            Layout.fillWidth: true
            Layout.minimumWidth: lowerPanelChevron.width
        }

        // Keep the detail menu out of the window until the score has a notice.
        Loader {
            id: noticeLoader

            readonly property int imports: root.document.importWarnings.length

            active: imports > 0 || root.document.measureIssueCount > 0 || root.document.layoutIssueCount > 0
            visible: active
            Layout.minimumWidth: implicitWidth

            sourceComponent: StatusNotices {
                document: root.document
                imports: noticeLoader.imports
                measures: root.document.measureIssueCount
                layouts: root.document.layoutIssueCount
                onImportWarningsRequested: root.importWarningsRequested()
                onMeasureIssuesRequested: root.measureIssuesRequested()
                onLayoutIssuesRequested: root.layoutIssuesRequested()
            }
        }

        // What the song's rigs cost (ADR-0441, section 8): only while it has one.
        RigLoad {
            id: rigLoad

            document: root.document
            audio: root.audio
        }
        Note {
            objectName: "rigLoadNote"
            visible: rigLoad.present && !root.document.audioExporting
            text: rigLoad.text
            color: rigLoad.warning ? Theme.dangerInk : Theme.inkSoft
            Accessible.role: Accessible.StaticText
            Accessible.name: rigLoad.text
            Layout.minimumWidth: implicitWidth
            ToolTip.visible: loadHover.hovered && visible
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: rigLoad.tip

            HoverHandler {
                id: loadHover
            }
        }
        Dot {
            visible: rigLoad.present && !root.document.audioExporting
        }

        // Give the export the space normally used by page and song totals.
        Note {
            id: pageNumber

            visible: !root.document.showsStrips && !root.document.audioExporting
            text: qsTr("Page %1 of %2").arg(root.view.currentPage).arg(root.document.pageCount)
            Layout.minimumWidth: implicitWidth
        }
        Dot {
            visible: pageNumber.visible && measureTotal.visible
        }
        Note {
            id: measureTotal

            visible: !root.document.audioExporting && (root.width >= 940 || !pageNumber.visible)
            text: qsTr("%n measure(s)", "", root.document.measureCount)
            Layout.minimumWidth: implicitWidth
        }

        // An audio export rendering on the worker (ADR-0250): how far it got,
        // and a button that stops it. Made only while there is one.
        Loader {
            active: root.document.audioExporting
            visible: active
            Layout.minimumWidth: implicitWidth

            sourceComponent: Row {
                spacing: 6

                Note {
                    objectName: "audioExportLabel"
                    width: Math.min(implicitWidth, root.width * 0.22)
                    elide: Text.ElideMiddle
                    ToolTip.visible: exportHover.hovered && truncated
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: text

                    HoverHandler {
                        id: exportHover
                    }
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Exporting %1 · %2 %").arg(root.document.audioExportName)
                                                       .arg(Math.floor(root.document.audioExportProgress * 100))
                }
                ProgressBar {
                    objectName: "audioExportProgress"
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.width >= 940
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

        // Score orientation: reading direction, page vs continuous view, paper summary.
        ScoreOrientationMenu {
            id: scoreOrientationMenu

            Layout.minimumWidth: implicitWidth

            onReadingDirectionChosen: direction => {
                root.view.readHorizontally(direction === "horizontal");
                root.readingDirectionChosen(direction);
            }
            onContinuousChosen: isContinuous => {
                if (root.document)
                    root.document.continuous = isContinuous;
            }
            onLayoutSettingsRequested: root.layoutSettingsRequested()
        }

        // Zoom: out, the level (a click fits the width), in.
        Group {
            objectName: "statusZoom"
            Layout.minimumWidth: implicitWidth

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
    }
}
