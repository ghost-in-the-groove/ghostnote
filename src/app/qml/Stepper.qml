// SPDX-License-Identifier: AGPL-3.0-or-later
// A number to step or type, as high as the other controls: less at the left,
// more at the right, the value between them.
import QtQuick
import QtQuick.Templates as T
import Ghostnote.App

T.SpinBox {
    id: root

    /// What it is filled with: another colour on a card of the surface's.
    property color fill: Theme.surface

    // Reserve room for both limits so typing a third digit never shifts the ends.
    implicitWidth: 2 * Theme.control + Math.max(Theme.scaled(40),
                   Math.ceil(Math.max(bounds.advanceWidth(textFromValue(from, locale)),
                                      bounds.advanceWidth(textFromValue(to, locale)))) + 12)
    FontMetrics {
        id: bounds
        font: root.font
    }
    implicitHeight: Theme.control
    leftPadding: Theme.control
    rightPadding: Theme.control
    topPadding: 0
    bottomPadding: 0
    editable: true
    hoverEnabled: true
    // Tab reaches it and hands the keyboard to its number (ADR-0235); a click
    // on its ends leaves the keyboard where it was, with the score when it
    // typed there.
    focusPolicy: Qt.TabFocus
    font.pixelSize: Theme.fontBody
    opacity: enabled ? 1.0 : 0.38

    // A number written with words ("4 times", "None") needs them accepted as it
    // is typed, which a validator of numbers refuses.
    readonly property bool worded: /[^\d\s.,'\u2212-]/.test(textFromValue(to, locale))
    readonly property IntValidator numbers: IntValidator {
        locale: root.locale.name
        bottom: Math.min(root.from, root.to)
        top: Math.max(root.from, root.to)
    }
    readonly property RegularExpressionValidator words: RegularExpressionValidator {
        regularExpression: /[^0-9]*[0-9\W]*[^0-9]*/
    }
    validator: worded ? words : numbers
    valueFromText: (text, locale) => root.numberIn(text, locale)

    /// The number written in `text`, on its own or among words ("4 times",
    /// "-6 dB"); the value as it is when there is none.
    function numberIn(text: string, local: var): int {
        try {
            const alone = Number.fromLocaleString(local, text.trim());
            if (isFinite(alone))
                return Math.round(alone);
        } catch (error) {
            // Words are around it.
        }
        const group = local.groupSeparator;
        const joined = text.replace(/(\d)(\D)(?=\d{3}(\D|$))/g,
                                    (all, digit, mark) => mark === group ? digit : all);
        const found = joined.match(/\d+/);
        if (!found)
            return root.value;
        const below = Math.min(root.from, root.to) < 0 && /[-\u2212]\s*$/.test(joined.slice(0, found.index));
        return (below ? -1 : 1) * Number(found[0]);
    }

    // One of the two ends: a sign that answers the pointer.
    component End: Item {
        id: end

        required property string path
        required property bool held
        required property bool hot
        required property bool usable

        implicitWidth: Theme.control
        implicitHeight: Theme.control

        Rectangle {
            anchors.fill: parent
            anchors.margins: 3
            radius: Theme.radiusSmall - 2
            color: end.held ? Theme.pressed : end.hot ? Theme.hover : "transparent"
        }
        Icon {
            anchors.centerIn: parent
            width: 14
            height: 14
            path: end.path
            lineWidth: 2.2
            color: Theme.ink
            opacity: end.usable ? 1.0 : 0.38
        }
    }

    contentItem: TextInput {
        // What is typed here is only taken when the field is left: a
        // TextButton takes the keyboard from it before it acts.
        readonly property bool holdsNumber: true
        // Any other press, and a command, have it taken first (WindowKeyboard).
        readonly property bool writesOnLeaving: true

        text: root.displayText
        font: root.font
        color: Theme.ink
        selectionColor: Qt.alpha(Theme.accent, 0.4)
        selectedTextColor: Theme.ink
        horizontalAlignment: Qt.AlignHCenter
        verticalAlignment: Qt.AlignVCenter
        readOnly: !root.editable
        validator: root.validator
        inputMethodHints: root.inputMethodHints
        selectByMouse: true
        clip: width < implicitWidth
        // Left with what does not change the number (nothing, or words with
        // none in them), it shows the number again.
        onActiveFocusChanged: {
            if (!activeFocus)
                Qt.callLater(restore);
        }
        function restore() {
            text = Qt.binding(() => root.displayText);
        }
        // What was typed is given up; the key goes on, to close what it is in.
        // The number first: displayText follows what is typed.
        Keys.onEscapePressed: event => {
            text = root.textFromValue(root.value, root.locale);
            restore();
            event.accepted = false;
        }
    }

    down.indicator: End {
        x: root.mirrored ? root.width - width : 0
        height: root.height
        path: Icons.minus
        held: root.down.pressed
        hot: root.down.hovered
        usable: root.value > Math.min(root.from, root.to)
    }

    up.indicator: End {
        x: root.mirrored ? 0 : root.width - width
        height: root.height
        path: Icons.plus
        held: root.up.pressed
        hot: root.up.hovered
        usable: root.value < Math.max(root.from, root.to)
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.fill
        border.width: root.activeFocus ? 2 : 1
        border.color: root.activeFocus ? Theme.accentInk : root.hovered ? Theme.faint : Theme.line
    }
}
