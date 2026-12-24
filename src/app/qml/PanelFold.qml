// SPDX-License-Identifier: AGPL-3.0-or-later
// The button that folds the lower panel to its tabs and unfolds it (ADR-0488),
// in the look chosen in Settings: the window drawn with its panel at the foot
// ("panel"), an arrow in a circle ("round"), or a tab on the panel's edge that
// is dragged too ("grip").
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AbstractButton {
    id: root

    property string look: "panel"
    property bool folded: false
    property bool dragged: false
    readonly property bool grip: look === "grip"
    readonly property bool round: look === "round"
    readonly property bool lit: hovered || dragged

    implicitWidth: grip ? Theme.scaled(64) : round ? Theme.scaled(26) : Theme.scaled(32)
    implicitHeight: grip ? Theme.scaled(15) : round ? Theme.scaled(26) : Theme.toolSmall
    padding: 0
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    Accessible.name: folded ? qsTr("Unfold the panel") : qsTr("Fold the panel")
    ToolTip.visible: hovered && !dragged
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: Accessible.name

    HoverHandler {
        cursorShape: root.grip ? Qt.SizeVerCursor : Qt.PointingHandCursor
    }

    background: Rectangle {
        topLeftRadius: root.grip ? 9 : root.round ? height / 2 : Theme.radiusSmall
        topRightRadius: topLeftRadius
        bottomLeftRadius: root.grip ? 0 : topLeftRadius
        bottomRightRadius: bottomLeftRadius
        color: root.grip || root.round
               ? (root.lit ? Theme.accent : root.grip ? Theme.surface : Theme.accentWash)
               : root.pressed ? Theme.pressed : root.hovered ? Theme.hover : "transparent"
        border.width: root.visualFocus ? 2 : root.grip ? 1 : 0
        border.color: root.visualFocus ? Theme.accentInk : Theme.line
    }

    contentItem: Item {
        // An arrow alone, turned over while the panel is folded.
        Icon {
            visible: root.look !== "panel"
            anchors.centerIn: parent
            width: root.grip ? Theme.scaled(18) : Theme.scaled(16)
            height: width
            lineWidth: root.grip ? 2 : 2.4
            path: Icons.chevronDown
            color: root.lit ? Theme.accentText : root.grip ? Theme.inkSoft : Theme.accentInk
            rotation: root.folded ? 180 : 0

            Behavior on rotation {
                NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic }
            }
        }
        // The window and its panel, which shrinks as the panel folds.
        Item {
            visible: root.look === "panel"
            anchors.centerIn: parent
            width: 24
            height: 24
            scale: Theme.scaled(21) / 24

            Icon {
                anchors.fill: parent
                lineWidth: 1.7
                path: Icons.window
                color: Theme.ink
            }
            Icon {
                anchors.fill: parent
                lineWidth: 1.7
                filled: true
                path: Icons.windowFoot(5.7)
                color: Theme.accentInk
                transform: Scale {
                    origin.y: 21.4
                    yScale: root.folded ? 0.42 : 1

                    Behavior on yScale {
                        NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic }
                    }
                }
            }
            Icon {
                width: 24
                height: 24
                y: root.folded ? 2.6 : 0
                lineWidth: 2
                path: "M8.4 7.3L12 10.7L15.6 7.3"
                color: Theme.ink
                transform: Rotation {
                    origin.x: 12
                    origin.y: 9
                    angle: root.folded ? 180 : 0

                    Behavior on angle {
                        NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic }
                    }
                }

                Behavior on y {
                    NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic }
                }
            }
        }
    }
}
