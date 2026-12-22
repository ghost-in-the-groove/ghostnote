// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property CaretEditor editor
    required property int voice
    property int pointed: -1
    property int focused: -1
    readonly property int proposed: pointed >= 0 ? pointed
                                    : focused >= 0 ? focused : editor.voiceDynamic
    width: Math.min(456, (parent?.Window.width ?? 480) - 16)
    focus: true
    onOpened: levels.itemAt(editor.voiceDynamic)?.forceActiveFocus(Qt.TabFocusReason)

    contentItem: ColumnLayout {
        spacing: 8
        RowLayout {
            Label {
                Layout.fillWidth: true
                text: qsTr("Dynamics")
                color: Theme.ink
                font.weight: Font.DemiBold
            }
            Label {
                text: qsTr("Voice %1 · %2").arg(root.voice).arg(root.editor.dynamicName(root.editor.voiceDynamic))
                      + (root.proposed === root.editor.voiceDynamic ? "" : " → " + root.editor.dynamicName(root.proposed))
                color: Theme.inkSoft
            }
        }
        RowLayout {
            spacing: 2
            Layout.fillWidth: true
            Repeater {
                id: levels
                model: 8
                delegate: AbstractButton {
                    id: choice

                    required property int index
                    objectName: "dynamicLevel" + index
                    Layout.fillWidth: true
                    Layout.preferredWidth: 48
                    implicitHeight: 40
                    checked: index === root.editor.voiceDynamic
                    hoverEnabled: true
                    onHoveredChanged: {
                        if (hovered)
                            root.pointed = index;
                        else if (root.pointed === index)
                            root.pointed = -1;
                    }
                    onActiveFocusChanged: {
                        if (activeFocus)
                            root.focused = index;
                        else if (root.focused === index)
                            root.focused = -1;
                    }
                    text: root.editor.dynamicName(index)
                    Accessible.name: text
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: checked
                    onClicked: {
                        root.editor.setVoiceDynamic(index);
                        root.close();
                    }
                    Keys.onPressed: event => {
                        let next = index;
                        if (event.key === Qt.Key_Left || event.key === Qt.Key_Up)
                            --next;
                        else if (event.key === Qt.Key_Right || event.key === Qt.Key_Down)
                            ++next;
                        else if (event.key === Qt.Key_Home)
                            next = 0;
                        else if (event.key === Qt.Key_End)
                            next = 7;
                        else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                            click();
                        else
                            return;
                        event.accepted = true;
                        levels.itemAt(Math.max(0, Math.min(7, next))).forceActiveFocus(Qt.TabFocusReason);
                    }
                    contentItem: Label {
                        text: choice.text
                        color: choice.checked ? Theme.accentInk : Theme.ink
                        font.italic: true
                        font.weight: Font.Bold
                        font.pixelSize: Theme.fontTitle + 4
                        verticalAlignment: Text.AlignVCenter
                        horizontalAlignment: Text.AlignHCenter
                    }
                    background: Rectangle {
                        color: choice.checked ? Theme.accentWash : choice.hovered ? Theme.hover : "transparent"
                        radius: Theme.radiusSmall
                        border.color: choice.visualFocus || choice.checked ? Theme.accent : Theme.line
                        Rectangle {
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 3
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: (parent.width - 8) * (choice.index + 1) / 8
                            height: 3
                            radius: 1.5
                            color: choice.index <= root.proposed ? Theme.accent : Theme.line
                        }
                    }
                }
            }
        }
        Label {
            text: qsTr("Applies until the next dynamic change in this voice.")
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        Chip {
            visible: root.editor.hasVoiceDynamic
            text: qsTr("Remove this dynamic mark")
            onClicked: {
                root.editor.clearVoiceDynamic();
                root.close();
            }
        }
    }
}
