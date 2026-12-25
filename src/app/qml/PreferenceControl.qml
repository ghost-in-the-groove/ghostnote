// SPDX-License-Identifier: AGPL-3.0-or-later
// The control of an option of Settings, by the entry's `kind` (ADR-0490). It
// reads and writes through PreferenceValues; what the pointer or the keyboard
// is on without choosing it is told by tried(), for the preview.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App
import "PreferencesSearch.js" as Search

Item {
    id: root

    required property var entry
    required property PreferenceValues values
    /// The room there is for it: what is wider goes on in more lines.
    property real room: 4000
    /// What the search looks for, marked in the names of the choices.
    property var words: []

    readonly property real em: Theme.fontBody
    readonly property string prefId: entry.prefId
    readonly property var value: values.read(prefId)
    // Through text, so that a list worked out again to the same leaves its
    // buttons, and the keyboard on them, as they are.
    readonly property string listed: ["segments", "tiles", "pick"].includes(entry.kind) ? JSON.stringify(values.choices(entry)) : "[]"
    readonly property var choices: JSON.parse(listed)
    readonly property int chosen: choices.findIndex(choice => choice.value === value)

    // The choice under the pointer, or lit in an open list. One is entered
    // before the last one is left, so each only takes back its own.
    property int candidate: -1
    onCandidateChanged: tried(choices[candidate]?.value)

    /// A value is under the pointer or the keyboard without being chosen;
    /// undefined as it stops being.
    signal tried(var value)
    /// It has been changed or its button pressed.
    signal used
    signal acted
    /// Up or Down in a control with no use for them.
    signal stepped(int delta)
    /// A mark asks for a colour of the reader's own.
    signal colourRequested(color from)

    /// Gives the keyboard to the part of it that takes it.
    function takeFocus(): bool {
        const target = body.item?.focusItem ?? null;
        if (!target || !enabled)
            return false;
        target.forceActiveFocus(Qt.TabFocusReason);
        return true;
    }

    function choose(value: var) {
        values.write(prefId, value);
        root.used();
    }

    function shownName(name: string): string {
        return words.length > 0 ? Search.marked(name, words, values.markColour) : name;
    }

    objectName: "prefControl-" + prefId
    implicitWidth: body.item?.implicitWidth ?? 0
    implicitHeight: body.item?.implicitHeight ?? 0
    enabled: values.why(prefId).length === 0
    opacity: enabled ? 1 : 0.42

    Loader {
        id: body

        // Tiles fill the row; the rest is as wide as it needs.
        width: root.entry.kind === "tiles" ? root.width : undefined
        sourceComponent: ({
                "switch": toggle,
                segments: segments,
                pick: pick,
                tiles: tiles,
                stepper: stepper,
                slider: slider,
                info: info,
                mark: mark,
                action: action
            })[root.entry.kind]
    }

    // One of several, of which one is chosen: Tab goes to the chosen one, and
    // the arrows choose the one before or after.
    component Choice: AbstractButton {
        id: choice

        required property int index
        required property var modelData
        required property var siblings
        readonly property bool current: index === root.chosen

        function step(delta: int) {
            const next = siblings.itemAt((index + delta + siblings.count) % siblings.count);
            next.forceActiveFocus(Qt.TabFocusReason);
            next.clicked();
        }

        objectName: "prefChoice-" + root.prefId + "-" + index
        text: modelData.name
        hoverEnabled: true
        // Not taken from the one with the keyboard: Qt refuses.
        focusPolicy: current || activeFocus || (root.chosen < 0 && index === 0) ? Qt.TabFocus : Qt.NoFocus
        Accessible.role: Accessible.RadioButton
        Accessible.name: text
        Accessible.description: modelData.about ?? ""
        Accessible.checked: current
        onClicked: root.choose(modelData.value)
        onHoveredChanged: {
            if (hovered)
                root.candidate = index;
            else if (root.candidate === index)
                root.candidate = -1;
        }
        Keys.onLeftPressed: step(-1)
        Keys.onRightPressed: step(1)
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }

    component Ring: Rectangle {
        property bool shown: false

        anchors.fill: parent
        anchors.margins: -2
        visible: shown
        color: "transparent"
        border.width: 2
        border.color: Theme.accentInk
    }

    Component {
        id: toggle

        Item {
            readonly property Item focusItem: button

            implicitWidth: button.implicitWidth
            implicitHeight: button.implicitHeight

            AbstractButton {
                id: button

                implicitWidth: 2.75 * root.em
                implicitHeight: 1.6 * root.em
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                Accessible.role: Accessible.CheckBox
                Accessible.name: root.entry.title
                Accessible.description: root.values.about(root.entry, root.value)
                Accessible.checked: root.value === true
                onClicked: root.choose(!root.value)
                onHoveredChanged: root.tried(hovered ? !root.value : undefined)
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }

                background: Rectangle {
                    radius: height / 2
                    color: root.value ? Theme.accent : Theme.faint

                    Behavior on color { ColorAnimation { duration: Theme.calm } }

                    Ring {
                        radius: height / 2
                        shown: button.visualFocus
                    }
                }
                contentItem: Item {
                    Rectangle {
                        x: root.value ? parent.width - width - 0.2 * root.em : 0.2 * root.em
                        anchors.verticalCenter: parent.verticalCenter
                        width: 1.2 * root.em
                        height: width
                        radius: width / 2
                        color: root.value ? Theme.accentText : "#ffffff"

                        Behavior on x { NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic } }
                    }
                }
            }
        }
    }

    Component {
        id: segments

        Rectangle {
            // Through the children, the Repeater among them: made ahead, it
            // counts its choices before they are there.
            readonly property Item focusItem: flow.children.length > 1 ? segmentList.itemAt(Math.max(0, root.chosen)) : null
            readonly property real whole: {
                let sum = 0;
                for (const child of flow.children)
                    sum += child.implicitWidth;
                return Math.ceil(sum);
            }

            implicitWidth: Math.min(whole, root.room - 6) + 6
            implicitHeight: flow.implicitHeight + 6
            radius: Theme.radiusCard
            color: Theme.surface
            border.color: Theme.line
            Accessible.role: Accessible.Grouping
            Accessible.name: root.entry.title

            Flow {
                id: flow

                x: 3
                y: 3
                width: parent.width - 6

                Repeater {
                    id: segmentList

                    model: root.choices

                    Choice {
                        id: segment

                        siblings: segmentList
                        implicitWidth: modelData.icon ? 2.6 * root.em : Math.ceil(name.implicitWidth) + 1.5 * root.em
                        implicitHeight: Theme.control - 6
                        ToolTip.visible: hovered && modelData.icon !== undefined
                        ToolTip.delay: Theme.tipDelay
                        ToolTip.text: text
                        background: Rectangle {
                            radius: Theme.radiusSmall
                            color: segment.current ? Theme.accentWash : segment.hovered ? Theme.hover : "transparent"
                            border.width: segment.visualFocus ? 2 : 0
                            border.color: Theme.accentInk
                        }
                        contentItem: Item {
                            Icon {
                                anchors.centerIn: parent
                                visible: segment.modelData.icon !== undefined
                                width: 1.35 * root.em
                                height: width
                                path: segment.modelData.icon ? Icons[segment.modelData.icon] : ""
                                color: name.color
                            }
                            PlainLabel {
                                id: name

                                anchors.centerIn: parent
                                // Rich text is not cut short: only what matches is rich.
                                textFormat: text !== segment.text ? Text.RichText : Text.PlainText
                                width: Math.min(implicitWidth, parent.width)
                                visible: segment.modelData.icon === undefined
                                text: root.shownName(segment.text)
                                elide: Text.ElideRight
                                font.pixelSize: Theme.fontBody
                                font.weight: segment.current ? Font.DemiBold : Font.Normal
                                color: segment.current ? Theme.accentInk : segment.hovered ? Theme.ink : Theme.inkSoft
                            }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: pick

        Picker {
            id: picker

            readonly property Item focusItem: picker

            filled: true
            compact: false
            // The text measured apart: the list's own label is cut to its width.
            implicitWidth: Math.min(root.room, Math.max(11 * root.em, Math.ceil(measured.advanceWidth) + leftPadding + rightPadding + 2))
            model: root.choices.map(choice => choice.name)
            currentIndex: root.chosen
            displayText: root.values.label(root.entry, root.value)
            Accessible.name: root.entry.title
            onActivated: index => root.choose(root.choices[index].value)

            TextMetrics {
                id: measured

                font: picker.font
                text: picker.displayText
            }
            // The choice under the pointer or the arrows in the open list.
            readonly property int lit: popup.visible ? highlightedIndex : -1
            onLitChanged: root.candidate = lit
            // Closed, Up and Down go from row to row: they would change it unseen.
            Keys.onPressed: event => {
                if (!popup.visible && (event.key === Qt.Key_Up || event.key === Qt.Key_Down) && event.modifiers === Qt.NoModifier) {
                    event.accepted = true;
                    root.stepped(event.key === Qt.Key_Up ? -1 : 1);
                }
            }
        }
    }

    Component {
        id: tiles

        Grid {
            id: grid

            readonly property Item focusItem: children.length > 1 ? tileList.itemAt(Math.max(0, root.chosen)) : null
            readonly property bool drawn: root.entry.art === "drawing"
            readonly property real gap: 0.6 * root.em
            /// How wide a tile is at least, and how many go across.
            readonly property real least: (drawn ? 7.8 : root.entry.art === "paper" ? 6.2 : root.entry.art === "dial" ? 5.8 : 7.4) * root.em
            readonly property real across: drawn ? root.room : root.width
            readonly property real tileWidth: drawn ? least
                : Math.min(root.entry.art === "landscape" ? 15 * root.em : 4000, (across - (columns - 1) * gap) / columns)

            columns: {
                const fit = Math.max(1, Math.floor((across + gap) / (least + gap)));
                switch (root.entry.art) {
                case "landscape":
                    return 2;
                case "face":
                    return 3;
                case "symbols":
                    return Math.min(4, fit);
                case "drawing":
                case "lowerTabs":
                case "lowerFold":
                    return Math.max(1, Math.min(root.choices.length, fit));
                }
                return fit;
            }
            spacing: gap
            Accessible.role: Accessible.Grouping
            Accessible.name: root.entry.title

            Repeater {
                id: tileList

                model: root.choices

                Choice {
                    id: tile

                    siblings: tileList
                    implicitWidth: grid.tileWidth
                    implicitHeight: art.height + title.implicitHeight + 0.6 * root.em + 3
                    background: Rectangle {
                        radius: 9
                        color: Theme.surface
                        border.width: tile.current || tile.visualFocus ? 2 : 1
                        border.color: tile.current || tile.visualFocus ? Theme.accentInk : tile.hovered ? Theme.faint : Theme.line

                        Ring {
                            anchors.margins: -4
                            radius: 13
                            shown: tile.visualFocus
                        }
                    }
                    contentItem: Item {
                        PreferenceArt {
                            id: art

                            objectName: "preferenceArt"
                            x: 3
                            y: 3
                            width: parent.width - 6
                            entry: root.entry
                            choice: tile.modelData
                            values: root.values
                        }
                        PlainLabel {
                            id: title

                            textFormat: text !== tile.text ? Text.RichText : Text.PlainText
                            x: 4
                            y: art.y + art.height + 0.3 * root.em
                            width: parent.width - 8
                            horizontalAlignment: Text.AlignHCenter
                            text: root.shownName(tile.text)
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontSmall
                            font.weight: tile.current ? Font.DemiBold : Font.Normal
                            color: tile.current || tile.hovered ? Theme.ink : Theme.inkSoft
                        }
                    }
                }
            }
        }
    }

    Component {
        id: stepper

        Stepper {
            id: number

            readonly property Item focusItem: number

            from: root.entry.min
            to: root.entry.max
            stepSize: root.entry.step
            value: root.value ?? root.entry.min
            textFromValue: (value, locale) => value + root.entry.unit
            Accessible.name: root.entry.title
            onValueModified: {
                root.choose(value);
                // Typing in it broke the binding.
                value = Qt.binding(() => root.value ?? root.entry.min);
            }
        }
    }

    Component {
        id: slider

        Row {
            readonly property Item focusItem: handle

            Fader {
                id: handle

                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 11 * root.em
                from: root.entry.min
                to: root.entry.max
                stepSize: root.entry.step
                snapMode: Slider.SnapAlways
                value: root.value ?? root.entry.min
                Accessible.name: root.entry.title
                onMoved: root.choose(Math.round(value))
            }
            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                width: 4.3 * root.em
                horizontalAlignment: Text.AlignHCenter
                text: root.values.label(root.entry, root.value)
                font: Theme.figures(Theme.fontBody)
                color: Theme.ink
            }
        }
    }

    Component {
        id: mark

        MarkControl {
            entry: root.entry
            values: root.values
            room: root.room
            onTried: value => root.tried(value)
            onUsed: root.used()
            onColourRequested: from => root.colourRequested(from)
        }
    }

    Component {
        id: info

        Row {
            readonly property Item focusItem: more.visible ? more : null

            spacing: 0.9 * root.em

            PlainLabel {
                objectName: "prefValue-" + root.prefId
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, root.room - (more.visible ? more.width + parent.spacing : 0))
                text: root.values.said(root.entry)
                elide: Text.ElideRight
                font.pixelSize: Theme.fontBody
                color: Theme.inkSoft
            }
            ActButton {
                id: more
                visible: text.length > 0
            }
        }
    }

    Component {
        id: action

        Item {
            readonly property Item focusItem: only

            implicitWidth: only.implicitWidth
            implicitHeight: only.implicitHeight

            ActButton { id: only }
        }
    }

    component ActButton: TextButton {
        objectName: "prefAction-" + root.prefId
        text: root.values.actText(root.entry)
        enabled: root.values.canAct(root.prefId)
        Accessible.description: root.entry.description
        onClicked: root.acted()
    }
}
