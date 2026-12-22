// SPDX-License-Identifier: AGPL-3.0-or-later
// A filled span to the entered value, with a tick at the committed value.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property Field field
    required property real previous
    required property color tint
    property bool centred: false
    readonly property real value: {
        const input = field?.text.trim() ?? "";
        if (!input || !field.acceptableInput)
            return previous;
        // A text change can arrive before validation (e.g. just a minus sign).
        try {
            const amount = Number.fromLocaleString(Qt.locale(), input);
            return isFinite(amount) ? amount / 100 : previous;
        } catch (error) {
            return previous;
        }
    }

    function position(amount: real): real {
        const unit = centred ? (amount + 1) / 2 : amount;
        return Math.max(0, Math.min(1, unit)) * width;
    }

    implicitHeight: 6
    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: 3
        radius: 1.5
        color: Theme.line
        Rectangle {
            x: Math.min(root.position(0), root.position(root.value))
            width: Math.abs(root.position(root.value) - root.position(0))
            height: parent.height
            radius: parent.radius
            color: root.tint
        }
    }
    Rectangle {
        x: root.position(root.previous) - 1
        width: 2
        height: parent.height
        color: Theme.inkSoft
        visible: root.previous !== root.value
    }
    Rectangle {
        x: root.position(root.value) - width / 2
        width: height
        height: parent.height
        radius: height / 2
        color: root.tint
    }
}
