// SPDX-License-Identifier: AGPL-3.0-or-later
// One keyboard stop for the notices that apply to the current score.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root
    HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

    property ScoreDocument document: null
    required property int imports
    required property int measures
    required property int layouts
    readonly property int total: imports + measures + layouts

    signal importWarningsRequested
    signal measureIssuesRequested
    signal layoutIssuesRequested

    objectName: "statusNotices"
    visible: total > 0
    implicitWidth: implicitContentWidth + 16
    implicitHeight: 24
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    text: qsTranslate("StatusBar", "%n notice(s)", "", total)
    Accessible.name: text
    Accessible.expandable: true
    Accessible.expanded: menu.visible
    onClicked: menu.visible ? menu.close() : menu.open()
    onVisibleChanged: {
        if (!visible)
            menu.close();
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: Qt.alpha(Theme.warning, root.hovered || menu.visible ? 0.18 : 0.09)
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.accentInk
    }

    contentItem: Item {
        implicitWidth: caption.implicitWidth

        Row {
            id: caption

            anchors.centerIn: parent
            spacing: 5

            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: root.text
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: Theme.warning
            }
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                width: 14
                height: 14
                path: menu.visible ? Icons.chevronDown : Icons.chevronUp
                color: Theme.warning
            }
        }
    }

    AppMenu {
        id: menu

        objectName: "statusMenu"
        previewTitle: root.text
        previewIcon: Icons.measure
        detailLines: 2 // a measure, its track and what it lacks
        y: -height - 6
        x: root.width - width
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        AppMenuItem {
            objectName: "importWarningsLabel"
            shown: root.imports > 0
            text: qsTranslate("StatusBar", "%n change(s) on import", "", root.imports)
            previewIcon: Icons.open
            previewTitle: text
            previewDetail: menu.visible ? root.document?.importWarnings[0] ?? "" : ""
            onTriggered: root.importWarningsRequested()
        }
        AppMenuItem {
            objectName: "measureIssuesLabel"
            shown: root.measures > 0
            text: qsTranslate("StatusBar", "%n measure(s) do not add up", "", root.measures)
            // Only request a formatted issue for a single result. With many
            // issues the complete list belongs to the navigation dialog.
            previewTitle: text
            previewDetail: menu.visible && root.measures === 1 ? root.document?.measureIssueList()[0] ?? "" : ""
            onTriggered: root.measureIssuesRequested()
        }
        AppMenuItem {
            objectName: shown ? "layoutIssuesLabel" : ""
            shown: root.layouts > 0
            text: qsTranslate("StatusBar", "%n layout issue(s)", "", root.layouts)
            previewIcon: Icons.pageView
            previewTitle: text
            previewDetail: menu.visible && root.layouts === 1 ? root.document?.layoutIssueList()[0] ?? "" : ""
            onTriggered: root.layoutIssuesRequested()
        }
    }
}
