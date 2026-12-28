// SPDX-License-Identifier: AGPL-3.0-or-later
// One control of the open effect in a row of them (ADR-0484): its name over it
// and its value under it, whether it is a knob, a switch or a choice, so that a
// row reads as one line.
import QtQuick
import QtQml
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The parameter as EffectEditor.pageRows() gives it.
    required property var parameter
    property color tint: Theme.accent
    /// Smaller, for a panel of little height.
    property bool small: false
    /// The drawing's handle of this parameter is under the pointer.
    property bool lit: false
    readonly property int place: parameter.place ?? -1
    readonly property real value: editor.openValues[place] ?? 0
    readonly property var choices: parameter.choices ?? []
    readonly property bool isSwitch: parameter.unit === "switch"
    /// An equaliser band's shape, whose names the parameter carries.
    readonly property bool isShape: parameter.shapes !== undefined
    readonly property bool isChoice: choices.length > 0 && !isShape
    /// How much of a row it takes against a knob's one.
    readonly property real share: !isChoice ? 1 : choices.length > 4 ? 1.5 : 2
    /// The pointer or the keyboard is on it.
    readonly property bool pointed: over.hovered || (control.item?.activeFocus ?? false)
    /// What it is drawn in: faint while the effect is off.
    readonly property color hue: editor.openBypassed ? Theme.faint : tint
    readonly property int nameHeight: Theme.scaled(small ? 13 : 15)
    /// What every choice ends in ("12 dB/oct", "24 dB/oct"): told once, by the name.
    readonly property string unit: {
        const of = (choices[0] ?? "").match(/^\d+ (.+)$/)?.[1] ?? "";
        return of && choices.every(each => each.endsWith(" " + of)) ? of : "";
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusSmall
        color: root.lit || over.hovered ? Theme.hover : "transparent"
    }
    HoverHandler { id: over }

    PlainLabel {
        id: name
        visible: !(control.item instanceof Knob)
        width: parent.width
        height: root.nameHeight
        padding: 0
        text: (root.parameter.name ?? "") + (root.unit ? " (" + root.unit + ")" : "")
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        font.pixelSize: Theme.fontCaption
        color: root.lit || over.hovered ? Theme.ink : Theme.inkSoft
        Accessible.ignored: true
    }
    Loader {
        id: control
        anchors.fill: parent
        sourceComponent: root.isSwitch ? switchControl : root.isShape ? shapeControl
                         : !root.isChoice ? knobControl : root.choices.length > 4 ? listControl : buttonsControl
    }

    Component {
        id: knobControl
        Knob {
            objectName: "effectKnob"
            tight: true
            dialSize: Theme.scaled(root.small ? 30 : 44)
            editor: root.editor
            parameter: root.parameter
            value: root.value
            tint: root.hue
            lit: root.lit || root.editor.lit.indexOf(root.place) >= 0
        }
    }
    Component {
        id: switchControl
        Item {
            id: toggle
            readonly property bool on: root.value >= 0.5
            function flip() {
                root.editor.commit(root.place, on ? 0 : 1);
            }
            objectName: "effectSwitch"
            activeFocusOnTab: true
            Accessible.role: Accessible.CheckBox
            Accessible.name: root.parameter.name ?? ""
            Accessible.checkable: true
            Accessible.checked: on
            Accessible.onPressAction: flip()
            Accessible.onToggleAction: flip()
            Keys.onSpacePressed: flip()
            Keys.onReturnPressed: flip()
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: root.nameHeight + (parent.height - 2 * root.nameHeight - height) / 2
                width: Theme.scaled(root.small ? 29 : 34)
                height: Theme.scaled(root.small ? 17 : 20)
                radius: height / 2
                color: toggle.on ? root.hue : Theme.pressed
                border.width: toggle.activeFocus ? 2 : 0
                border.color: Theme.accentInk
                Rectangle {
                    y: 4
                    x: toggle.on ? parent.width - width - 4 : 4
                    width: parent.height - 8
                    height: width
                    radius: width / 2
                    color: toggle.on ? Theme.bar : Theme.inkSoft
                    Behavior on x { NumberAnimation { duration: Theme.quick } }
                }
            }
            Text {
                width: parent.width
                height: root.nameHeight
                y: parent.height - height
                text: toggle.on ? qsTr("on") : qsTr("off")
                textFormat: Text.PlainText
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: root.small ? Theme.fontCaption : Theme.fontSmall
                color: toggle.on ? Theme.ink : Theme.inkSoft
                Accessible.ignored: true
            }
            TapHandler { onTapped: toggle.flip() }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
        }
    }
    // Up to four: all of them in sight, four in two rows.
    Component {
        id: buttonsControl
        Item {
            id: options
            readonly property int columns: root.choices.length === 4 ? 2 : root.choices.length
            readonly property bool square: root.choices.length === 4
            objectName: "effectChoice"
            Accessible.role: Accessible.Grouping
            Accessible.name: root.parameter.name ?? ""
            Rectangle {
                id: well
                x: 2
                width: parent.width - 4
                y: root.nameHeight + (options.square ? (root.small ? 2 : 5) : root.small ? 5 : 8)
                height: options.square ? parent.height - y - (root.small ? 2 : 4) : Theme.scaled(root.small ? 26 : 30)
                radius: Theme.radiusSmall + 1
                color: Theme.desk
                Grid {
                    x: 2
                    y: 2
                    columns: options.columns
                    spacing: 2
                    Repeater {
                        model: root.choices
                        ConsoleButton {
                            required property int index
                            required property string modelData
                            width: (well.width - 4 - 2 * (options.columns - 1)) / options.columns
                            height: options.square ? (well.height - 6) / 2 : well.height - 4
                            leftPadding: 2
                            rightPadding: 2
                            rounding: 5
                            text: root.unit ? modelData.slice(0, -root.unit.length - 1) : modelData
                            // Cut, it says itself in a tip; else the name is all there is.
                            hint: ""
                            Accessible.name: modelData
                            textSize: root.small ? Theme.fontCaption : Theme.fontSmall
                            ink: Theme.inkSoft
                            tint: root.hue
                            inkOn: Theme.ink
                            wash: Qt.alpha(root.hue, 0.3)
                            checked: Math.round(root.value) === index
                            onClicked: root.editor.commit(root.place, index)
                        }
                    }
                }
            }
        }
    }
    Component {
        id: listControl
        Item {
            Picker {
                objectName: "effectChoiceList"
                x: 2
                y: root.nameHeight + (root.small ? 5 : 8)
                width: parent.width - 4
                implicitHeight: Theme.scaled(root.small ? 26 : 30)
                leftPadding: 7
                rightPadding: 20
                takesFocus: false
                font.pixelSize: root.small ? Theme.fontCaption : Theme.fontSmall
                model: root.choices
                currentIndex: Math.round(root.value)
                onActivated: index => root.editor.commit(root.place, index)
                Accessible.name: root.parameter.name ?? ""
            }
        }
    }
    // A band's shape, drawn as it bends the sound.
    Component {
        id: shapeControl
        Item {
            id: shape
            readonly property int at: Math.max(0, Math.min(root.choices.length - 1, Math.round(root.value)))
            function turn(steps: int) {
                // The first is no shape at all: the band out.
                const next = Math.max(1, Math.min(root.choices.length - 1, at + steps));
                if (next !== at)
                    root.editor.commit(root.place, next);
            }
            objectName: "effectBandShape"
            activeFocusOnTab: true
            Accessible.role: Accessible.ComboBox
            Accessible.name: (root.parameter.name ?? "") + " " + (root.choices[at] ?? "")
            Accessible.onPressAction: list.popup(0, height)
            Keys.onSpacePressed: list.popup(0, height)
            Keys.onReturnPressed: list.popup(0, height)
            Keys.onUpPressed: turn(1)
            Keys.onDownPressed: turn(-1)
            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                y: root.nameHeight
                width: Theme.scaled(root.small ? 28 : 42)
                height: width
                path: Icons.bandShape(root.parameter.shapes?.[shape.at] ?? "")
                color: root.hue
            }
            Text {
                width: parent.width
                height: root.nameHeight
                y: parent.height - height
                text: root.choices[shape.at] ?? ""
                textFormat: Text.PlainText
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: root.small ? Theme.fontCaption : Theme.fontSmall
                color: Theme.ink
                Accessible.ignored: true
            }
            Rectangle {
                anchors.fill: parent
                visible: shape.activeFocus
                color: "transparent"
                radius: Theme.radiusSmall
                border.width: 2
                border.color: Theme.accentInk
            }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: list.popup() }
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: event => shape.turn((event.angleDelta.y || event.angleDelta.x) > 0 ? 1 : -1)
            }
            AppMenu {
                id: list
                Instantiator {
                    model: list.visible ? root.choices.slice(1) : []
                    delegate: AppMenuItem {
                        required property int index
                        required property string modelData
                        text: modelData
                        iconPath: Icons.bandShape(root.parameter.shapes?.[index + 1] ?? "")
                        chosen: shape.at === index + 1
                        onTriggered: root.editor.commit(root.place, index + 1)
                    }
                    onObjectAdded: (index, object) => list.insertItem(index, object)
                    onObjectRemoved: (index, object) => list.removeItem(object)
                }
            }
        }
    }
}
