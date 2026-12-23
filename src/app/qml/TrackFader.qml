// SPDX-License-Identifier: AGPL-3.0-or-later
// Drag to audition a volume, click or press Return for an exact percentage.
// The field lives above the list, even on a clipped first or last row.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Fader {
    id: root

    required property real stored
    property string popupObjectName: "trackVolumePopup"
    property string percentObjectName: "trackVolumePercent"
    property string percentAccessibleName: qsTr("Track volume (%)")
    value: drag.pressed && !drag.cancelled ? drag.shown : stored

    stepSize: 0.01
    ToolTip.visible: !entry.visible && (drag.pressed || hovered || visualFocus)
    ToolTip.delay: drag.pressed ? 0 : Theme.tipDelay
    signal preview(real volume)
    signal commit(real volume)
    onMoved: preview(value)
    onReleased: commit(value)
    Keys.onReturnPressed: entry.open()
    Keys.onEnterPressed: entry.open()
    Keys.onPressed: event => {
        if (event.key === Qt.Key_F2) {
            event.accepted = true;
            entry.open();
        }
    }

    handle: Rectangle {
        width: 10
        height: Math.min(16, Math.max(10, root.height - 2))
        x: root.leftPadding + root.visualPosition * (root.availableWidth - width)
        y: (root.height - height) / 2
        radius: 3
        color: Theme.ink
        border.color: root.visualFocus ? Theme.accentInk : Theme.bar
        border.width: root.visualFocus ? 2 : 1

        Rectangle {
            width: parent.width - 4
            height: 1
            anchors.centerIn: parent
            color: Theme.bar
        }
    }

    MouseArea {
        id: drag

        anchors.fill: parent
        property real shown: root.stored
        cursorShape: Qt.SizeHorCursor
        property real origin
        property real start
        property bool dragged
        property bool cancelled: false
        onPressed: mouse => {
            cancelled = false;
            origin = root.stored;
            shown = origin;
            start = mouse.x;
            dragged = false;
        }
        onPositionChanged: mouse => {
            if (!pressed || cancelled || (!dragged && Math.abs(mouse.x - start) < 2))
                return;
            dragged = true;
            const x = (mouse.x - root.handle.width / 2) / Math.max(1, width - root.handle.width);
            shown = root.valueAt(Math.max(0, Math.min(1, x)));
            root.preview(shown);
        }
        onReleased: {
            if (cancelled)
                return;
            if (dragged)
                root.commit(shown);
            else
                entry.open();
        }
        onCanceled: {
            if (!cancelled)
                root.preview(origin);
        }
    }

    HeldDrag {
        held: drag.pressed && !drag.cancelled
        onEscaped: {
            drag.cancelled = true;
            root.preview(drag.origin);
        }
    }

    Popup {
        id: entry

        objectName: root.popupObjectName
        x: parent.width >= width ? (parent.width - width) * root.position : 0
        y: -height
        margins: 4
        padding: 2
        focus: true
        onOpened: {
            amount.text = Math.round(root.value * 100).toString();
            amount.forceActiveFocus();
            amount.selectAll();
        }
        background: Rectangle {
            color: Theme.surface
            radius: Theme.radiusSmall
            border.color: root.tint
        }
        contentItem: Field {
            id: amount

            objectName: root.percentObjectName
            implicitWidth: Theme.scaled(72)
            implicitHeight: Theme.control + 8
            bottomPadding: 8
            Loader {
                active: entry.visible
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 5
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 18
                sourceComponent: LevelPreview {
                    objectName: "volumeLevelPreview"
                    field: amount
                    previous: root.stored
                    tint: root.tint
                }
            }
            maximumLength: 3
            validator: IntValidator { bottom: 0; top: 100 }
            Accessible.name: root.percentAccessibleName
            onAccepted: {
                root.commit(Number.fromLocaleString(Qt.locale(), text) / 100);
                entry.close();
            }
            Keys.onEscapePressed: entry.close()
            PlainLabel {
                anchors.right: parent.right
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: -4
                text: "%"
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
            }
        }
    }
}
