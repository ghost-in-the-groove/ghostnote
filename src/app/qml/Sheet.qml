// SPDX-License-Identifier: AGPL-3.0-or-later
// What floats over the score for the caret: a card with the interface's
// surface, hairline and shadow, that fades in and out.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Popup {
    id: root

    padding: 14
    topPadding: 10

    /// The width of a card that asks for `wanted`: less where the item it is on
    /// has no room for that with a margin at each side.
    function widthInside(wanted: real): real {
        return parent ? Math.min(wanted, Math.max(0, parent.width - 16)) : wanted;
    }

    // Behind a modal one the window darkens, as behind a dialog, in every
    // theme: the style would lighten it in a dark one.
    Overlay.modal: Rectangle {
        color: Theme.scrim
    }

    enter: Transition {
        NumberAnimation {
            property: "opacity"
            from: 0
            to: 1
            duration: Theme.quick
        }
    }
    exit: Transition {
        NumberAnimation {
            property: "opacity"
            to: 0
            duration: Theme.motion(80)
        }
    }

    background: Rectangle {
        radius: Theme.radiusSheet
        color: Theme.surface
        border.color: Theme.line

        Elevation {
            radius: parent.radius
        }
    }
}
