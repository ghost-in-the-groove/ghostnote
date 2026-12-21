// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: welcome

    required property bool drafting
    required property bool compact
    required property bool configured
    signal selected(string prompt)

    spacing: Theme.scaled(8)

    Row {
        visible: !welcome.compact
        Layout.alignment: Qt.AlignHCenter
        Layout.bottomMargin: Theme.scaled(6)
        spacing: Theme.scaled(14)
        component Staff: Column {
            id: staff
            property bool reverse: false
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.scaled(4)
            Repeater {
                model: 5
                Rectangle {
                    required property int index
                    x: staff.reverse ? Theme.scaled(48) - width : 0
                    width: Theme.scaled(48 - 7 * Math.abs(index - 2))
                    height: 1
                    color: Qt.alpha(Theme.accentInk, 0.28)
                }
            }
        }
        Staff { reverse: true }
        PublisherLogo {
            implicitHeight: Theme.scaled(52)
            color: Theme.accentInk
        }
        Staff {}
    }

    Label {
        Layout.fillWidth: true
        Layout.bottomMargin: Theme.scaled(6)
        horizontalAlignment: Text.AlignHCenter
        visible: !welcome.drafting && !welcome.compact
        text: qsTr("What would you like to try?")
        font.pixelSize: Theme.scaled(18)
        font.weight: Font.DemiBold
        wrapMode: Text.Wrap
        color: Theme.ink
    }
    Label {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        visible: welcome.drafting
        text: welcome.configured ? qsTr("Enter to send") : qsTr("Enter to choose a service")
        font.pixelSize: Theme.fontTitle
        font.weight: Font.DemiBold
        color: Theme.ink
        wrapMode: Text.Wrap
    }
    Label {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        visible: welcome.drafting
        text: qsTr("Shift+Enter for a new line")
        font.pixelSize: Theme.fontBody
        color: Theme.inkSoft
        wrapMode: Text.Wrap
    }

    component Starter: AbstractButton {
        id: starter
        required property string symbol
        Layout.fillWidth: true
        visible: !welcome.drafting
        hoverEnabled: true
        padding: Theme.scaled(welcome.compact ? 6 : 10)
        implicitHeight: Math.max(Theme.panelRow, implicitContentHeight + 2 * padding)
        onClicked: welcome.selected(text)
        background: Rectangle {
            radius: Theme.radiusSheet
            color: starter.down ? Theme.pressed : starter.hovered ? Theme.accentWash : Theme.bar
            border.color: starter.visualFocus ? Theme.accentInk : Theme.line
        }
        contentItem: RowLayout {
            spacing: Theme.scaled(9)
            Icon { path: starter.symbol; color: Theme.accentInk }
            PlainLabel {
                Layout.fillWidth: true
                text: starter.text
                color: Theme.ink
                font.pixelSize: Theme.fontBody
                wrapMode: Text.Wrap
            }
            Icon { visible: !welcome.compact; path: Icons.chevronRight; color: Theme.inkSoft }
        }
    }
    Starter {
        objectName: "chatStarter"
        symbol: Icons.chord
        text: qsTr("Which chords are playing here?")
    }
    Starter {
        symbol: Icons.pianoRoll
        text: qsTr("Add movement to the bass")
    }
    Starter {
        symbol: Icons.notesByClick
        text: qsTr("Simplify the chorus")
    }
}
