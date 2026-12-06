// SPDX-License-Identifier: AGPL-3.0-or-later
// A label that renders its text as plain characters, never as styled or rich
// text: used wherever text comes from a file, the network or the player.
import QtQuick
import QtQuick.Controls

Label {
    textFormat: Text.PlainText
}
