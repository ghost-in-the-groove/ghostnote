// SPDX-License-Identifier: AGPL-3.0-or-later
// A bounded window on one-based measure numbers. Only the marked measures
// change. A system or page break starts the second line.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property int first
    required property int count
    property int mark: first
    property int marked: 1
    property int widthPercent: 100
    property int splitAfter: 0
    property bool pageBreak: false
    property int perSystem: 0
    property string caption
    readonly property int shown: Math.min(Math.max(0, count), perSystem > 0 ? perSystem * 2 : 6)
    readonly property int cut: perSystem || (splitAfter > 0 ? splitAfter - first + 1 : 0)
    readonly property bool wrapped: cut > 0 && cut < shown
    readonly property real gap: Theme.scaled(pageBreak ? 6 : 3)
    readonly property int columns: wrapped ? Math.max(cut, shown - cut) : shown
    readonly property real unit: Math.max(0, width - gap * (columns - 1))
                                 / Math.max(2, columns + (widthPercent - 100) / 100, wrapped ? columns : 0)

    implicitWidth: Theme.scaled(260)
    implicitHeight: Theme.scaled(54)
    clip: true
    Accessible.role: Accessible.StaticText
    Accessible.name: caption || qsTr("Measures %1–%2").arg(mark).arg(mark + Math.max(0, marked - 1))

    PlainLabel {
        id: summary

        width: parent.width
        visible: root.caption.length > 0
        text: root.caption
        elide: Text.ElideRight
        color: Theme.ink
        font.pixelSize: Theme.fontSmall
        font.weight: Font.DemiBold
    }

    Item {
        id: strip

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.top: parent.top
        anchors.topMargin: summary.visible ? summary.implicitHeight + 4 : 0

        Rectangle {
            visible: root.pageBreak && root.wrapped
            width: parent.width
            height: 1
            anchors.verticalCenter: parent.verticalCenter
            color: Theme.accent
        }

        Repeater {
            model: root.shown
            Rectangle {
                required property int index
                readonly property int number: root.first + index
                readonly property bool selected: number >= root.mark && number < root.mark + root.marked
                readonly property bool second: root.wrapped && index >= root.cut
                readonly property int column: second ? index - root.cut : index
                readonly property real extra: root.unit * (root.widthPercent - 100) / 100

                x: column * (root.unit + root.gap)
                   + (number > root.mark && number - column <= root.mark ? extra : 0)
                y: second ? height + root.gap : root.wrapped ? 0 : (strip.height - height) / 2
                width: root.unit + (number === root.mark ? extra : 0)
                height: root.wrapped ? (strip.height - root.gap) / 2 : Math.min(strip.height, Theme.control)
                color: selected ? Qt.alpha(Theme.accent, 0.14) : Theme.hover
                border.color: selected ? Theme.accent : Theme.line
                radius: Theme.radiusSmall

                Label {
                    anchors.fill: parent
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: Theme.fontSmall
                    fontSizeMode: Text.Fit
                    minimumPixelSize: 8
                    color: parent.selected ? Theme.accentInk : Theme.inkSoft
                    text: parent.number
                }
            }
        }
    }
}
