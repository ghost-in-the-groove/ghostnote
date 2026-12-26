// SPDX-License-Identifier: AGPL-3.0-or-later
// What the note marked on the notation is, or would be, on the tablature under
// it (ADR-0503): its number, the ones it moves or takes away, and in a few
// words what to look at. Over the page and never in it.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property StaffCaret staff
    /// Pixels in a staff space.
    required property real scale
    required property color paper
    /// The caret's colour, for what is not written yet.
    required property color ink
    /// The wash of the caret's beat, which the numbers stand on.
    required property color wash
    /// The band of the caret's beat, in staff spaces.
    required property rect column

    // Pointer hints and pictures: the status bar says the same in words.
    Accessible.ignored: true

    /// The note the caret is on, in the other view of its staff.
    Rectangle {
        readonly property rect box: root.staff.twin

        objectName: "staffTwin"
        visible: box.width > 0
        x: box.x * root.scale
        y: box.y * root.scale
        width: box.width * root.scale
        height: box.height * root.scale
        radius: height * 0.3
        color: Qt.alpha(root.ink, 0.12)
        border.color: Qt.alpha(root.ink, 0.6)
        border.width: Math.max(1, 0.1 * root.scale)
    }

    Repeater {
        model: root.staff.numbers

        delegate: Item {
            id: number

            required property var modelData
            readonly property string kind: modelData.kind
            readonly property real space: modelData.space * root.scale
            readonly property color colour: modelData.far ? Theme.pageWarning
                : kind === "new" || kind === "moved" ? root.ink : Theme.pageStaff

            objectName: "plannedFret"
            x: modelData.x * root.scale - width / 2
            y: modelData.y * root.scale - height / 2
            width: Math.max(digits.implicitWidth + 0.5 * space, 1.5 * space)
            height: space

            Rectangle {
                anchors.fill: parent
                radius: height * 0.3
                color: Qt.tint(root.paper, root.wash)
                border.color: number.colour
                border.width: number.kind === "new" || number.kind === "moved"
                              ? Math.max(1, 0.1 * root.scale) : 0
            }
            Text {
                id: digits

                anchors.centerIn: parent
                text: number.modelData.fret
                color: number.colour
                font.pixelSize: Math.max(6, 1.15 * number.space)
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
            }
            Rectangle {
                visible: number.kind === "gone"
                anchors.centerIn: parent
                width: parent.width
                height: Math.max(1.5, 0.14 * number.space)
                rotation: -24
                color: Theme.pageWarning
            }
        }
    }

    Rectangle {
        id: tag

        readonly property string level: root.staff.notice.level ?? ""

        objectName: "staffNotice"
        visible: words.text.length > 0
        // Under the beat, whole inside the page.
        x: Math.max(4, Math.min(root.width - width - 4,
                                (root.column.x + root.column.width / 2) * root.scale - width / 2))
        y: (root.column.y + root.column.height) * root.scale + 5
        width: words.implicitWidth + 16
        height: words.implicitHeight + 8
        radius: Theme.radiusSmall
        color: level === "refused" ? Theme.dangerSurface : Theme.surface
        border.color: level === "refused" ? Theme.danger
                      : level === "warning" ? Theme.warning : Theme.accentInk

        PlainLabel {
            id: words

            anchors.centerIn: parent
            text: root.staff.notice.text ?? ""
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            color: tag.level === "refused" ? Theme.dangerInk
                   : tag.level === "warning" ? Theme.warning : Theme.ink
        }
    }
}
