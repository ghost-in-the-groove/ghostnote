// SPDX-License-Identifier: AGPL-3.0-or-later
// A row of mutually exclusive choices with a highlight that slides to the
// chosen one. The labels keep one weight, so that choosing never moves them.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    /// The labels of the choices.
    property list<string> labels
    property list<string> symbols
    property list<string> hints
    property bool onNight: false
    /// Which choices can be picked (all when shorter than labels).
    property list<bool> enabledChoices
    property int currentIndex: 0
    /// Room either side of each label.
    property real sidePadding: 12
    property int fontSize: Theme.fontBody
    /// Off, the choices with a symbol show it alone.
    property bool worded: true
    readonly property Item currentChoice: (currentIndex >= 0 && currentIndex < repeater.count)
                                         ? repeater.itemAt(currentIndex) : null

    signal activated(int index)
    signal previewed(int index)

    implicitWidth: row.implicitWidth + 4
    implicitHeight: Theme.control
    radius: Theme.radiusSmall
    color: root.onNight ? Theme.nightWell : Theme.hover
    opacity: enabled ? 1.0 : 0.38

    Rectangle {
        id: highlight

        readonly property Item target: repeater.count > root.currentIndex && root.currentIndex >= 0
                                       ? repeater.itemAt(root.currentIndex) : null

        visible: target !== null
        x: row.x + (target ? target.x : 0)
        y: 2
        width: target ? target.width : 0
        height: root.height - 4
        radius: Theme.radiusSmall - 2
        color: root.onNight ? Theme.lilac : Theme.accentWash
        border.color: Qt.alpha(Theme.accentInk, 0.4)

        Behavior on x {
            NumberAnimation {
                duration: Theme.calm
                easing.type: Easing.OutCubic
            }
        }
        Behavior on width {
            NumberAnimation {
                duration: Theme.calm
                easing.type: Easing.OutCubic
            }
        }
    }

    Row {
        id: row

        anchors.centerIn: parent

        Repeater {
            id: repeater

            model: root.labels

            delegate: Item {
                id: choice

                required property int index
                required property string modelData
                readonly property bool choosable: root.enabledChoices.length <= index
                                                  || root.enabledChoices[index]
                readonly property bool current: index === root.currentIndex

                function choose() {
                    if (!choice.current)
                        root.activated(choice.index);
                }

                readonly property bool hasSymbol: index < root.symbols.length
                readonly property bool spoken: root.worded || !hasSymbol
                readonly property real pad: spoken ? root.sidePadding : Math.min(5, root.sidePadding)
                width: (hasSymbol ? (spoken ? 19 : 16) : 0) + (spoken ? label.implicitWidth : 0) + 2 * pad
                height: root.height
                // Tab reaches each choice that can be picked, and Space or
                // Enter picks it (ADR-0235); a click leaves the keyboard where
                // it was.
                enabled: choosable
                activeFocusOnTab: true
                onActiveFocusChanged: root.previewed(activeFocus ? index : -1)
                Keys.onSpacePressed: choose()
                Keys.onReturnPressed: choose()
                Keys.onEnterPressed: choose()
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData
                Accessible.checked: current
                Accessible.description: root.hints[index] ?? ""
                ToolTip.visible: area.containsMouse && ToolTip.text.length > 0
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: root.hints[index] || (spoken ? "" : modelData)

                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 2
                    radius: Theme.radiusSmall - 2
                    color: root.onNight ? Theme.nightHover : Theme.hover
                    visible: area.containsMouse && !choice.current && choice.choosable
                }

                // Only Tab gives a choice the keyboard: the ring shows for it.
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radiusSmall
                    color: "transparent"
                    border.width: 2
                    border.color: root.onNight ? Theme.pearl : Theme.accentInk
                    visible: choice.activeFocus
                }

                Icon {
                    visible: choice.hasSymbol
                    path: choice.hasSymbol ? root.symbols[choice.index] : ""
                    width: 16
                    height: 16
                    anchors.verticalCenter: parent.verticalCenter
                    x: choice.pad
                    color: label.color
                }

                Label {
                    id: label

                    anchors.centerIn: parent
                    anchors.horizontalCenterOffset: choice.hasSymbol ? 9.5 : 0
                    visible: choice.spoken
                    text: choice.modelData
                    font.pixelSize: root.fontSize
                    color: root.onNight ? (choice.current ? Theme.night : Theme.pearl)
                                        : (choice.current ? Theme.accentInk : Theme.ink)
                    opacity: choice.choosable ? 1.0 : 0.38

                    Behavior on color {
                        ColorAnimation {
                            duration: Theme.calm
                        }
                    }
                }

                MouseArea {
                    id: area

                    anchors.fill: parent
                    enabled: choice.choosable && root.enabled
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onContainsMouseChanged: root.previewed(containsMouse ? choice.index : -1)
                    onClicked: choice.choose()
                }
            }
        }
    }
}
