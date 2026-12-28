// SPDX-License-Identifier: AGPL-3.0-or-later
// What the row pointed at in a menu of the bar does (ADR-0502): drawn, in the
// colours of the window, then told in a title and a line, with why it cannot
// run now or the keys that do the same. Beside the list, or a strip under it.
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    /// The row it tells of, null for the menu itself.
    property var row: null
    /// {title, detail} and one drawing: `svg` or, for MeasurePeek, `measures`.
    property var scene: ({})
    property bool strip: false
    readonly property int air: strip ? 8 : 12
    /// On a row of tiles, the one pointed at.
    readonly property var told: row?.rows?.[row.at] ?? row
    readonly property string why: !row ? "" : !row.enabled ? row.disabledReason
                                  : told?.enabled === false ? told.disabledReason ?? "" : ""
    readonly property string keys: told?.keys ?? row?.keys ?? ""

    color: Qt.tint(Theme.surface, Qt.alpha(Theme.bar, 0.45))
    radius: Theme.radiusCard - 1
    Accessible.role: Accessible.StaticText
    Accessible.name: [scene.title, scene.detail, why].filter(text => !!text).join(". ")

    // Beside the list it starts square at the line between both.
    Rectangle {
        color: Theme.line
        width: root.strip ? parent.width : 1
        height: root.strip ? 1 : parent.height
    }
    Rectangle {
        id: frame

        x: root.air
        y: root.air
        width: parent.width - 2 * root.air
        height: Theme.scaled(root.strip ? 118 : 150)
        radius: Theme.radiusSmall
        color: Theme.bar
        border.color: Theme.line
        opacity: root.why.length > 0 ? 0.55 : 1

        MenuPicture {
            objectName: "menuPicture"
            anchors.fill: parent
            anchors.margins: 1
            visible: svg.length > 0
            svg: root.scene.svg ?? ""
        }
        MeasurePeek {
            objectName: "measurePeek"
            anchors.fill: parent
            anchors.margins: 1
            visible: measures > 0
            document: root.scene.measures ? root.scene.document : null
            scene: root.scene.measures ?? ({})
            paper: Theme.page
            ink: Theme.pageInk
            staff: Theme.pageStaff
            accent: Theme.pageAccentInk
            warning: Theme.pageWarning
        }
    }
    Column {
        x: root.air + 2
        y: frame.y + frame.height + (root.strip ? 6 : 10)
        width: parent.width - 2 * x
        spacing: 3

        PlainLabel {
            objectName: "menuPaneTitle"
            width: parent.width
            text: root.scene.title ?? ""
            wrapMode: Text.Wrap
            maximumLineCount: root.strip ? 1 : 2
            elide: Text.ElideRight
            font.pixelSize: Theme.fontBody + 1
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        PlainLabel {
            objectName: "menuPaneDetail"
            width: parent.width
            visible: text.length > 0 && !(root.strip && root.why.length > 0)
            text: root.scene.detail ?? ""
            wrapMode: Text.Wrap
            maximumLineCount: root.strip ? 2 : 4
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        PlainLabel {
            objectName: "menuPaneReason"
            width: parent.width
            visible: text.length > 0
            text: root.why
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSmall
            color: Theme.warning
        }
        PlainLabel {
            visible: !root.strip && root.keys.length > 0
            leftPadding: 6
            rightPadding: 6
            topPadding: 2
            bottomPadding: 2
            text: root.keys
            font.pixelSize: Theme.fontSmall
            color: Theme.ink
            background: Rectangle {
                radius: 4
                color: Theme.hover
            }
        }
    }
}
