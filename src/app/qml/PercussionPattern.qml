// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: pattern

    required property PercussionPane pane
    required property bool strip
    readonly property var steps: pane.editor.pattern
    readonly property int current: pane.editor.currentStep
    readonly property bool tall: !strip && height >= Theme.scaled(78)
    readonly property real gap: Theme.scaled(2)
    readonly property real unit: Math.max(0, Math.min(Theme.scaled(52),
        (width + gap - (steps[steps.length - 1]?.group ?? 0) * 5) / Math.max(1, steps.length)))
    /// Several measures at once, each a group; else the beats of one, by fours.
    readonly property bool measures: steps.length > 0 && steps[0].measure !== steps[steps.length - 1].measure
    function location(step: var): string {
        return step ? qsTr("Measure %1 · Beat %2").arg(step.measure + 1).arg(step.beat + 1) : "";
    }

    PlainLabel {
        visible: !pattern.strip
        text: qsTr("Pattern").toUpperCase()
        font.pixelSize: Theme.fontCaption
        font.letterSpacing: 1
        color: Theme.inkSoft
    }
    PlainLabel {
        anchors.right: parent.right
        visible: !pattern.strip
        text: pattern.location(pattern.steps[pattern.current])
        color: Theme.inkSoft
        font.pixelSize: Theme.fontCaption
    }
    Repeater {
        model: pattern.steps
        AbstractButton {
            id: step
            required property int index
            required property var modelData
            readonly property bool current: pattern.current === index
            readonly property int stroke: modelData.codes.find(code =>
                pattern.pane.groupOf(code) === pattern.pane.selected) ?? -1
            readonly property bool hit: stroke >= 0
            readonly property bool highlighted: current && hit
            objectName: "patternStep" + index
            width: Math.max(0, pattern.unit - pattern.gap)
            height: Math.max(0, Math.min(Theme.scaled(30), pattern.height - (pattern.strip ? 0 : Theme.scaled(20))))
            x: index * pattern.unit + modelData.group * 5
            y: pattern.strip ? (pattern.height - height) / 2 : pattern.height - height
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            enabled: !pattern.pane.playing
            Accessible.name: pattern.location(modelData) + (hit ? " · " + pattern.pane.editor.label(stroke) : "")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            ToolTip.delay: Theme.tipDelay
            onClicked: pattern.pane.selectStep(index)
            background: Rectangle {
                radius: 3
                color: step.highlighted ? Theme.accent : step.hit ? Qt.alpha(Theme.accentInk, 0.45)
                    : step.hovered ? Theme.pressed : Qt.tint(Theme.surface, Theme.hover)
                border.color: step.current || step.visualFocus ? Theme.accentInk
                    : step.hovered ? Theme.gauge : "transparent"
                border.width: step.visualFocus ? 2 : 1
            }
            padding: 0
            contentItem: Item {
                Icon {
                    anchors.centerIn: parent
                    visible: step.hit || step.modelData.append
                    width: Math.min(parent.width, Theme.scaled(14))
                    height: width
                    path: step.hit ? pattern.pane.symbol(step.stroke) : Icons.plus
                    filled: path === Icons.strokeHead
                    color: step.highlighted ? Theme.accentText : Theme.ink
                }
            }
            PlainLabel {
                visible: pattern.tall && (step.modelData.group !== pattern.steps[step.index - 1]?.group
                                          || (pattern.steps.length <= 6 && !pattern.measures))
                y: -height - 3
                text: String((pattern.measures ? step.modelData.measure : step.modelData.beat) + 1)
                font.pixelSize: Theme.fontCaption
                color: step.current ? Theme.accentInk : Theme.inkSoft
            }
        }
    }
}
