// SPDX-License-Identifier: AGPL-3.0-or-later
// A proposed value and its scope. The caller owns the pending edit.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: root

    property string title
    property string detail
    property string icon
    property color tint: Theme.accentInk
    property var swatches: null

    implicitHeight: Math.max(Theme.control, lines.implicitHeight) + Theme.scaled(16)
    implicitWidth: Theme.scaled(220)
    radius: Theme.radiusCard
    color: Qt.alpha(tint, Theme.dark ? 0.13 : 0.06)
    Accessible.role: Accessible.StaticText
    Accessible.name: detail ? title + ", " + detail : title

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.scaled(10)
        anchors.rightMargin: anchors.leftMargin
        spacing: Theme.scaled(9)

        Icon {
            visible: root.icon.length > 0
            Layout.preferredWidth: Theme.icon
            Layout.preferredHeight: Theme.icon
            path: root.icon
            color: root.tint
        }

        ColumnLayout {
            id: lines

            spacing: 2
            Layout.fillWidth: true

            PlainLabel {
                id: titleLine
                Layout.fillWidth: true
                text: root.title
                elide: Text.ElideRight
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            PlainLabel {
                id: detailLine
                Layout.fillWidth: true
                visible: text.length > 0
                text: root.detail
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
        }

        Loader {
            active: !!root.swatches?.length
            visible: active
            sourceComponent: Row {
                spacing: 2
                Repeater {
                    model: root.swatches
                    Rectangle {
                        required property color modelData
                        implicitWidth: Theme.scaled(13)
                        implicitHeight: Theme.icon
                        color: modelData
                        radius: 3
                        border.color: Theme.line
                    }
                }
            }
        }
    }

    ToolTip.visible: hover.hovered && (titleLine.truncated || detailLine.truncated)
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: Accessible.name
    HoverHandler { id: hover }
}
