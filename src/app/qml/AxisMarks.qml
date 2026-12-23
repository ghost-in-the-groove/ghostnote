// SPDX-License-Identifier: AGPL-3.0-or-later
// The marks written along an axis, as wide as the axis is. One that would touch
// the one before it is left out, so that a narrow view says fewer of them and
// each reads.
import QtQuick
import Ghostnote.App

Item {
    id: root

    /// From the left: `share`, where its middle is along the axis from 0 to 1,
    /// and `text`.
    required property var marks
    /// The least room between two.
    property real gap: 4

    readonly property var fitting: {
        const kept = [];
        let end = -Infinity;
        for (const mark of marks) {
            const wide = metrics.advanceWidth(mark.text);
            const left = mark.share * width - wide / 2;
            if (left < end + gap)
                continue;
            kept.push({left: left, text: mark.text});
            end = left + wide;
        }
        return kept;
    }

    implicitHeight: metrics.height

    FontMetrics {
        id: metrics

        font.pixelSize: Theme.fontCaption
    }

    Repeater {
        model: root.fitting

        delegate: Text {
            required property var modelData

            x: modelData.left
            text: modelData.text
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.ignored: true
        }
    }
}
