// SPDX-License-Identifier: AGPL-3.0-or-later
// The plate that covers the name painted on an amplifier's case when what it
// holds is called something else.
import QtQuick

Rectangle {
    id: root

    required property string name

    visible: name.length > 0
    radius: height * 0.12
    color: "#171b1e"
    border.color: "#8b949a"
    PlainLabel {
        anchors.fill: parent
        anchors.margins: root.height * 0.14
        text: root.name
        color: "#f1e6cf"
        font.italic: true
        font.bold: true
        font.pixelSize: Math.max(6, root.height * 0.5)
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 6
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
