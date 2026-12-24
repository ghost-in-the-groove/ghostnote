// SPDX-License-Identifier: AGPL-3.0-or-later
// A choice between a few in the lower panel's header (ADR-0488): with its
// words, or its symbols alone when the header is tight (HeadTools).
import QtQuick
import Ghostnote.App

SegmentedControl {
    id: root

    property bool shown: true
    property int tight: (parent as HeadTools)?.tight ?? 0
    // Measured again when its ruler has another size.
    readonly property real words: ruler.font.pixelSize > 0
                                  ? labels.reduce((sum, label) => sum + Math.ceil(ruler.advanceWidth(label)), 0) : 0
    readonly property real bare: 4 + (symbols.length > 0 ? labels.length * 26 : words + labels.length * 2 * sidePadding)
    readonly property real wordRoom: symbols.length > 0 ? words + labels.length * (2 * sidePadding - 7) : 0

    visible: shown
    worded: tight < 2
    implicitHeight: Theme.toolSmall
    sidePadding: 8
    fontSize: Theme.fontSmall

    FontMetrics {
        id: ruler

        font.pixelSize: root.fontSize
    }
}
