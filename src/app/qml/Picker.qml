// SPDX-License-Identifier: AGPL-3.0-or-later
// A choice from a list, as high as the other controls: the chosen one, and a
// list that opens under it with a check mark on it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

ComboBox {
    id: root
    HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

    /// Whether a click takes the keyboard: off where it must stay with the
    /// score. Tab reaches the picker either way (ADR-0235), and while its list
    /// is open the keyboard is the list's, however it was opened.
    property bool takesFocus: true
    /// Whether a new list keeps the index chosen: off for one that is of other
    /// things each time, which starts again at its first.
    property bool keepsChoice: true
    /// What had the keyboard when the list opened, to have it back as it closes.
    property Item keyboardFrom: null

    PickerChoice {
        picker: root
        kept: root.keepsChoice
    }

    function takeKeyboard() {
        if (activeFocus)
            return;
        keyboardFrom = root.Window.activeFocusItem;
        forceActiveFocus(Qt.PopupFocusReason);
    }

    function returnKeyboard() {
        const item = keyboardFrom;
        keyboardFrom = null;
        if (!item || !activeFocus)
            return;
        // Let go first: the item may be the popup this picker is in, which
        // would hand the keyboard on to the picker.
        focus = false;
        item.forceActiveFocus(Qt.PopupFocusReason);
    }

    // Before what the choice does, which may open a dialog of its own.
    onActivated: returnKeyboard()
    // No key runs a command of the window while the list is open.
    Keys.onShortcutOverride: event => event.accepted = popup.visible
    /// Paint a surface fill at rest so toolbar pickers read clearly as inputs.
    property bool filled: false
    /// A colour for each choice, drawn as a dot before it; none by default,
    /// and none for a choice whose colour is transparent.
    property var swatches: []
    /// Optional icon path for each choice, replacing the dot when non-empty.
    property var icons: []
    /// Render icons as solid filled paths with no stroke.
    property bool iconSolid: false
    property bool editableIcons: false
    signal editIcon(int index)
    Keys.onMenuPressed: event => {
        event.accepted = editableIcons;
        if (editableIcons)
            editIcon(popup.visible ? highlightedIndex : currentIndex);
    }
    TapHandler {
        enabled: root.editableIcons
        acceptedButtons: Qt.RightButton
        onTapped: root.editIcon(root.currentIndex)
    }

    function swatch(index: int): color {
        return index >= 0 && index < swatches.length ? swatches[index] : "transparent";
    }
    function iconPath(index: int): string {
        return index >= 0 && index < icons.length ? icons[index] : "";
    }

    /// The chosen one's name does not fit and says itself in a tip: a picker's
    /// own tip gives way to it.
    property bool nameCut: false
    /// Too narrow for a name: the icon and the arrow, closer together. Only
    /// where its width is not its own to choose.
    property bool compact: width < 64

    implicitWidth: 160
    implicitHeight: Theme.control
    leftPadding: compact ? 6 : 10
    rightPadding: compact ? 18 : 28
    topPadding: 0
    bottomPadding: 0
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0
    hoverEnabled: true
    focusPolicy: takesFocus ? Qt.StrongFocus : Qt.TabFocus
    font.pixelSize: Theme.fontBody

    background: Rectangle {
        radius: Theme.radiusSmall
        // The washes are translucent: a filled picker lays them over its own
        // fill, which its ink needs to be read on a bar of another colour.
        color: {
            const wash = root.down || root.popup.visible ? Theme.pressed
                                                         : root.hovered ? Theme.hover
                                                                        : "transparent";
            return root.filled ? Qt.tint(Theme.surface, wash) : wash;
        }
        border.width: root.visualFocus ? 2 : 1
        border.color: root.visualFocus ? Theme.accentInk : Theme.line
    }

    contentItem: Item {
        readonly property string shownIcon: root.iconPath(root.currentIndex)
        readonly property bool shownDot: shownIcon.length === 0
                                         && root.swatch(root.currentIndex).a > 0

        implicitWidth: (shownIcon.length > 0 ? 22 : shownDot ? 14 : 0) + chosenText.implicitWidth
        opacity: root.enabled ? 1.0 : 0.38

        Loader {
            anchors.verticalCenter: parent.verticalCenter
            active: parent.shownIcon.length > 0
            width: active ? 16 : 0
            height: 16

            sourceComponent: Icon {
                width: 16
                height: 16
                lineWidth: 1.7
                solid: root.iconSolid
                path: root.iconPath(root.currentIndex)
                color: root.swatch(root.currentIndex).a > 0 ? root.swatch(root.currentIndex)
                                                            : Theme.inkSoft
            }
        }
        Rectangle {
            id: chosenDot

            anchors.verticalCenter: parent.verticalCenter
            visible: parent.shownDot
            width: parent.shownDot ? 8 : 0
            height: 8
            radius: 4
            color: root.swatch(root.currentIndex)
        }
        PlainLabel {
            id: chosenText

            objectName: "pickerChosen"
            x: parent.shownIcon.length > 0 ? 22 : parent.shownDot ? 14 : 0
            // A width under none would leave the name whole, over its neighbours.
            width: Math.max(0, parent.width - x)
            visible: width > 0
            height: parent.height
            text: root.displayText
            font: root.font
            color: Theme.ink
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
            // The open list says the names: a tip would lie over it.
            tells: !choices.visible
            onTruncatedChanged: root.nameCut = truncated
        }
    }

    indicator: Icon {
        x: root.width - width - (root.compact ? 4 : 8)
        y: (root.height - height) / 2
        width: 14
        height: 14
        path: Icons.chevronDown
        color: Theme.inkSoft
        opacity: root.enabled ? 1.0 : 0.38
    }

    delegate: ItemDelegate {
        id: option
        TapHandler {
            enabled: root.editableIcons
            acceptedButtons: Qt.RightButton
            onTapped: root.editIcon(option.index)
        }
        HoverHandler {
            cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onPointChanged: {
                if (hovered)
                    choices.pointerAt(point.scenePosition);
            }
        }

        required property int index

        width: ListView.view ? ListView.view.width : implicitWidth
        implicitHeight: Theme.control
        leftPadding: 30
        rightPadding: 12
        topPadding: 0
        bottomPadding: 0
        highlighted: root.highlightedIndex === index
        hoverEnabled: choices.pointed

        contentItem: Item {
            readonly property string itemIcon: root.iconPath(option.index)
            readonly property bool hasDot: itemIcon.length === 0 && root.swatch(option.index).a > 0

            implicitWidth: optionText.implicitWidth
                           + (itemIcon.length > 0 ? 22 : root.swatches.length > 0 ? 14 : 0)

            Loader {
                anchors.verticalCenter: parent.verticalCenter
                active: parent.itemIcon.length > 0
                width: active ? 16 : 0
                height: 16

                sourceComponent: Icon {
                    width: 16
                    height: 16
                    lineWidth: 1.7
                    solid: root.iconSolid
                    path: root.iconPath(option.index)
                    color: root.swatch(option.index).a > 0 ? root.swatch(option.index)
                                                           : Theme.inkSoft
                }
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                visible: parent.hasDot
                width: 8
                height: 8
                radius: 4
                color: root.swatch(option.index)
            }
            PlainLabel {
                id: optionText

                x: parent.itemIcon.length > 0 ? 22 : root.swatches.length > 0 ? 14 : 0
                width: parent.width - x
                height: parent.height
                text: root.textAt(option.index)
                font.pixelSize: Theme.fontBody
                color: Theme.ink
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
        }

        background: Rectangle {
            radius: Theme.radiusSmall - 1
            color: option.highlighted ? Theme.hover : "transparent"

            Icon {
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                width: 16
                height: 16
                visible: option.index === root.currentIndex
                path: Icons.check
                lineWidth: 2.2
                color: Theme.accentInk
            }
        }
    }

    popup: Popup {
        id: choices

        /// The pointer has moved over the open list. A long list opens under
        /// it, and the choice that comes to be there is not one pointed at.
        property bool pointed: false
        property var stillAt: null

        function pointerAt(place: point) {
            if (stillAt === null)
                stillAt = place;
            else if (place.x !== stillAt.x || place.y !== stillAt.y)
                pointed = true;
        }

        y: root.height + 4
        property real menuWidth: root.width
        width: Math.max(root.width, menuWidth)
        // Measure once when opening. Sizing a compact choice must not truncate
        // another entry or add work to every closed picker in a large song.
        onAboutToShow: {
            pointed = false;
            stillAt = null;
            root.takeKeyboard();
            let longest = 0;
            for (let i = 0; i < root.count; ++i)
                longest = Math.max(longest, metrics.advanceWidth(root.textAt(i)));
            const gutter = root.icons.length > 0 ? 22 : root.swatches.length > 0 ? 14 : 0;
            menuWidth = Math.min(root.Window.width - 16, Math.ceil(longest) + gutter + Theme.scaled(64));
        }
        onAboutToHide: root.returnKeyboard()
        FontMetrics {
            id: metrics
            font: root.font
        }
        height: Math.min(contentItem.implicitHeight + topPadding + bottomPadding,
                         root.Window.height - topMargin - bottomMargin)
        topMargin: 8
        bottomMargin: 8
        // A list wider than its picker is kept inside the window at its sides
        // too.
        leftMargin: 8
        rightMargin: 8
        padding: 5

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

        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            // Its choices are made as it opens: a closed one costs a song shown nothing.
            model: choices.visible ? root.delegateModel : null
            currentIndex: root.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: Scroll { follows: false }
        }

        background: Rectangle {
            radius: Theme.radiusCard
            color: Theme.surface
            border.color: Theme.line

            Elevation {
                radius: parent.radius
            }
        }
    }
}
