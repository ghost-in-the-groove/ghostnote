// SPDX-License-Identifier: AGPL-3.0-or-later
// One control of the open effect as a bar (ADR-0484): its name at the left and
// its value at the right, the bar itself how far along it is. A switch turns at
// a click, a choice opens its list; the number takes a value typed as its unit
// is written.
import QtQuick
import QtQml
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The parameter as EffectEditor.pageRows() gives it.
    required property var parameter
    property color tint: Theme.accent
    /// Its name goes elsewhere: the value alone, in the middle.
    property bool wordless: false
    /// The drawing's handle of this parameter is under the pointer.
    property bool lit: false
    readonly property int place: parameter.place ?? -1
    readonly property real saved: editor.openValues[place] ?? parameter.initial ?? 0
    readonly property var choices: parameter.choices ?? []
    readonly property bool pointed: control.item?.hovered ?? false
    readonly property color hue: editor.openBypassed ? Theme.faint : tint

    implicitHeight: Theme.scaled(28)

    Loader {
        id: control
        anchors.fill: parent
        sourceComponent: root.parameter.unit === "switch" ? toggle : root.choices.length > 0 ? choice : bar
    }
    Rectangle {
        anchors.fill: parent
        visible: root.lit
        color: "transparent"
        radius: Theme.radiusSmall
        border.color: root.tint
    }

    component Name: PlainLabel {
        padding: 0
        leftPadding: 8
        visible: !root.wordless
        height: parent?.height ?? 0
        text: root.parameter.name ?? ""
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
    }

    Component {
        id: bar
        ConsoleSlider {
            id: slider
            /// The parameter the wheel turned, until its pause keeps it.
            property int turned: -1
            function rest() {
                if (!settle.running)
                    return;
                settle.stop();
                const at = pending;
                pending = NaN;
                if (!isNaN(at))
                    root.editor.commit(turned, root.editor.valueAt(turned, at));
            }
            readonly property real shown: pressed || !isNaN(pending) ? root.editor.valueAt(root.place, value) : root.saved
            // "Q 0.71" beside its name is the number alone.
            readonly property string named: (root.parameter.name ?? "") + " "
            readonly property string written: root.editor.formatValue(root.place, shown)
            readonly property string display: !root.wordless && written.startsWith(named) ? written.slice(named.length) : written
            objectName: "effectBar" + root.place
            filled: true
            tint: root.hue
            label: root.wordless ? "" : root.parameter.name ?? ""
            ink: Theme.inkSoft
            textSize: Theme.fontSmall
            inset: 8
            readoutWidth: amount.width
            origin: root.parameter.min < 0 && root.parameter.max > 0 ? root.editor.share(root.place, 0) : 0
            stepSize: 0.01
            stored: root.editor.share(root.place, root.saved)
            document: root.editor
            resettable: true
            Accessible.name: (root.parameter.name ?? "") + " " + display
            onHeard: at => root.editor.preview(root.place, root.editor.valueAt(root.place, at))
            onKept: at => root.editor.commit(root.place, root.editor.valueAt(root.place, at))
            onDropped: root.editor.endPreview(root.place)
            onReset: root.editor.commit(root.place, root.parameter.initial)
            onMenuRequested: number.edit()
            Keys.onReturnPressed: number.edit()
            Keys.onEnterPressed: number.edit()
            ToolTip.visible: hovered && !pressed && root.wordless
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: Accessible.name
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: event => {
                    slider.turned = root.place;
                    const by = (event.modifiers & Qt.ShiftModifier ? 0.001 : 0.01) * event.angleDelta.y / 120;
                    slider.value = Math.max(0, Math.min(1, slider.value + by));
                    slider.pending = slider.value;
                    root.editor.preview(root.place, root.editor.valueAt(root.place, slider.value));
                    settle.restart();
                }
            }
            Timer {
                id: settle
                interval: 400
                onTriggered: slider.keep()
            }
            // Another parameter, another effect or an undo: kept before it.
            Connections {
                target: root
                function onPlaceChanged() { slider.rest(); }
            }
            Connections {
                target: root.editor
                function onHistoryStepping() {
                    slider.rest();
                    // Its text is of the value before the step.
                    number.leave(number.activeFocus);
                }
            }
            PlainLabel {
                id: amount
                anchors.right: root.wordless ? undefined : parent.right
                anchors.horizontalCenter: root.wordless ? parent.horizontalCenter : undefined
                anchors.rightMargin: 8
                width: Math.min(implicitWidth, slider.width * (root.wordless ? 1 : 0.6))
                height: slider.height
                padding: 0
                tells: false
                // As a page writes it; the field takes it as it is typed.
                text: slider.display.replace("-", "\u2212").replace(/(\d)%/, "$1 %")
                verticalAlignment: Text.AlignVCenter
                horizontalAlignment: root.wordless ? Text.AlignHCenter : Text.AlignRight
                font.pixelSize: Theme.fontSmall
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 9
                color: Theme.ink
                HoverHandler {
                    enabled: !root.wordless
                    cursorShape: Qt.IBeamCursor
                }
                TapHandler {
                    enabled: !root.wordless
                    gesturePolicy: TapHandler.ReleaseWithinBounds
                    onTapped: number.edit()
                }
            }
            Field {
                id: number
                property bool wrong: false
                function edit() {
                    slider.drop();
                    wrong = false;
                    text = slider.display;
                    visible = true;
                    forceActiveFocus();
                    selectAll();
                }
                function leave(back: bool) {
                    if (!visible)
                        return;
                    visible = false;
                    if (back)
                        slider.forceActiveFocus();
                }
                objectName: "effectBarField"
                visible: false
                anchors.right: parent.right
                width: root.wordless ? parent.width : Math.max(Theme.scaled(64), parent.width * 0.45)
                height: parent.height
                leftPadding: 4
                rightPadding: 6
                horizontalAlignment: root.wordless ? TextInput.AlignHCenter : TextInput.AlignRight
                font.pixelSize: Theme.fontSmall
                color: wrong ? Theme.dangerInk : Theme.ink
                Accessible.name: qsTr("%1, type a value").arg(root.parameter.name)
                onTextEdited: wrong = false
                onAccepted: {
                    // Unchanged, it is the value rounded: nothing to write.
                    if (text === slider.display) {
                        leave(true);
                        return;
                    }
                    const v = root.editor.parseValue(root.place, text);
                    if (isNaN(v)) {
                        wrong = true;
                        return;
                    }
                    leave(true);
                    root.editor.commit(root.place, v);
                }
                onActiveFocusChanged: {
                    if (!activeFocus)
                        leave(false);
                }
                Keys.onEscapePressed: leave(true)
                // Enter, once taken, stays here: the bar around it would open the field again.
                Keys.priority: Keys.AfterItem
                Keys.onReturnPressed: event => event.accepted = true
                Keys.onEnterPressed: event => event.accepted = true
            }
        }
    }
    Component {
        id: toggle
        AbstractButton {
            id: flip
            readonly property bool on: root.saved >= 0.5
            objectName: "effectSwitch"
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            checkable: false
            Accessible.role: Accessible.CheckBox
            Accessible.name: root.parameter.name ?? ""
            Accessible.checkable: true
            Accessible.checked: on
            onClicked: root.editor.commit(root.place, on ? 0 : 1)
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            background: Rectangle {
                radius: Theme.radiusSmall
                color: flip.hovered ? Qt.tint(Theme.desk, Theme.hover) : Theme.desk
                border.width: flip.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            contentItem: Item {
                Name { width: parent.width - pill.width - 14 }
                Rectangle {
                    id: pill
                    visible: !root.wordless
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.scaled(24)
                    height: Theme.scaled(14)
                    radius: height / 2
                    color: flip.on ? root.hue : Theme.pressed
                    Rectangle {
                        y: 2
                        x: flip.on ? parent.width - width - 2 : 2
                        width: parent.height - 4
                        height: width
                        radius: width / 2
                        color: flip.on ? Theme.bar : Theme.inkSoft
                        Behavior on x { NumberAnimation { duration: Theme.quick } }
                    }
                }
                Text {
                    visible: root.wordless
                    anchors.centerIn: parent
                    text: flip.on ? qsTr("on") : qsTr("off")
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontSmall
                    color: flip.on ? Theme.ink : Theme.inkSoft
                }
            }
        }
    }
    Component {
        id: choice
        AbstractButton {
            id: pick
            readonly property int at: Math.max(0, Math.min(root.choices.length - 1, Math.round(root.saved)))
            function turn(steps: int) {
                const next = Math.max(0, Math.min(root.choices.length - 1, at + steps));
                if (next !== at)
                    root.editor.commit(root.place, next);
            }
            objectName: "effectChoice"
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            Accessible.role: Accessible.ComboBox
            Accessible.name: (root.parameter.name ?? "") + " " + root.choices[at]
            Keys.onUpPressed: turn(-1)
            Keys.onDownPressed: turn(1)
            onClicked: list.popup(pick, 0, height + 2)
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: event => pick.turn((event.angleDelta.y || event.angleDelta.x) > 0 ? -1 : 1)
            }
            background: Rectangle {
                radius: Theme.radiusSmall
                color: pick.hovered || list.visible ? Qt.tint(Theme.desk, Theme.hover) : Theme.desk
                border.width: pick.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            contentItem: Item {
                Name { width: Math.max(0, parent.width - value.implicitWidth - 34) }
                PlainLabel {
                    id: value
                    anchors.right: parent.right
                    anchors.rightMargin: 21
                    width: Math.min(implicitWidth, parent.width - 25)
                    height: parent.height
                    padding: 0
                    text: root.choices[pick.at] ?? ""
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: Theme.fontSmall
                    color: Theme.ink
                }
                Icon {
                    anchors.right: parent.right
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    width: 12
                    height: 12
                    path: Icons.chevronDown
                    color: Theme.inkSoft
                }
            }
            AppMenu {
                id: list
                Instantiator {
                    model: list.visible ? root.choices : []
                    delegate: AppMenuItem {
                        required property int index
                        required property string modelData
                        text: modelData
                        iconPath: root.parameter.shapes ? Icons.bandShape(root.parameter.shapes[index] ?? "") : ""
                        chosen: pick.at === index
                        onTriggered: root.editor.commit(root.place, index)
                    }
                    onObjectAdded: (index, object) => list.insertItem(index, object)
                    onObjectRemoved: (index, object) => list.removeItem(object)
                }
            }
        }
    }
}
