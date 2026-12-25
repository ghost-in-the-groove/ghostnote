// SPDX-License-Identifier: AGPL-3.0-or-later
// The word in a corner of a dynamics display that shows an example, not what plays.
import QtQuick
import Ghostnote.App

Text {
    required property CompressorHistory history

    visible: history.visible && history.exampleShown && history.enabled && history.height > 70
    x: history.x + 6
    y: history.y + history.height - height - 3
    text: qsTr("example")
    textFormat: Text.PlainText
    font.pixelSize: Theme.fontCaption
    color: Theme.gauge
    Accessible.ignored: true
}
