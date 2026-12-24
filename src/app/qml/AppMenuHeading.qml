// SPDX-License-Identifier: AGPL-3.0-or-later
// The name of a group of choices in an AppMenu.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

MenuSeparator {
    id: root

    required property string title
    property bool shown: true

    visible: shown
    height: shown ? implicitHeight : 0
    topPadding: 6
    bottomPadding: 3
    leftPadding: 10
    rightPadding: 10

    contentItem: PlainLabel {
        text: root.title
        font.pixelSize: Theme.fontCaption
        font.weight: Font.DemiBold
        color: Theme.inkSoft
        Accessible.role: Accessible.Heading
    }
}
