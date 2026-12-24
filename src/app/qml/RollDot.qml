// SPDX-License-Identifier: AGPL-3.0-or-later
// A string's number on its colour, as the piano roll marks it (ADR-0487).
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    property int string: 1

    implicitWidth: Theme.scaled(16)
    implicitHeight: implicitWidth
    radius: width / 2
    color: Theme.stringHue(string)

    PlainLabel {
        anchors.centerIn: parent
        tells: false
        text: root.string
        font.pixelSize: Theme.fontCaption
        font.weight: Font.Bold
        color: Theme.dark ? "#14131c" : "#ffffff"
    }
}
