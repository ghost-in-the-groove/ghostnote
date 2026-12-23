// SPDX-License-Identifier: AGPL-3.0-or-later
// A dialog on the interface's own surface: its title, what it says, and its
// buttons at the right, the one that goes on filled with the accent and the
// one that discards in the danger colour.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Dialog {
    id: root

    // 20 on every side: the title, the content and the buttons are that far
    // from the dialog's edges. A Dialog places its footer under the bottom
    // padding (a footer with 14 of its own was left 2 from the edge), so the
    // margin below the buttons is the footer's, and the padding only stays for
    // a dialog without buttons.
    padding: 20
    topPadding: 4
    bottomPadding: standardButtons === Dialog.NoButton ? 20 : 0
    modal: true

    /// Whether it is fading out, closed but still shown.
    property bool leaving: false

    // While it is modal the keyboard is its own. A popup still fading out as
    // the dialog opened hands the keyboard, once gone, to what had it before,
    // the score under the dialog: it is taken back.
    function keepKeyboard() {
        const now = parent?.Window.activeFocusItem ?? null;
        if (!modal || !visible || leaving || activeFocus || !now)
            return;
        // Another popup over the dialog has it.
        for (let item = now; item; item = item.parent) {
            if (item === root.Overlay.overlay)
                return;
        }
        forceActiveFocus(Qt.PopupFocusReason);
    }

    onAboutToShow: leaving = false
    onAboutToHide: leaving = true
    onActiveFocusChanged: {
        if (!activeFocus)
            Qt.callLater(keepKeyboard);
    }

    // How far the lowest button's bottom is from the dialog's bottom edge, in
    // logical pixels; -1 when it has no buttons. The smoke test holds it to the
    // margin the other sides have.
    function buttonsBottomGap() {
        if (!footer || footer.count <= 0)
            return -1;
        let lowest = 0;
        for (let i = 0; i < footer.count; ++i) {
            const button = footer.itemAt(i);
            lowest = Math.max(lowest, button.mapToItem(background, 0, button.height).y);
        }
        return background.height - lowest;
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
            duration: 80
        }
    }

    Overlay.modal: Rectangle {
        color: Theme.scrim
    }

    background: Rectangle {
        radius: Theme.radiusSheet
        color: Theme.surface
        border.color: Theme.line

        Elevation {
            radius: parent.radius
        }
    }

    header: PlainLabel {
        visible: root.title.length > 0
        text: root.title
        font.pixelSize: Theme.fontTitle
        font.weight: Font.DemiBold
        color: Theme.ink
        wrapMode: Text.Wrap
        padding: 20
        topPadding: 20
        bottomPadding: 8
    }

    footer: DialogButtonBox {
        visible: count > 0
        alignment: Qt.AlignRight
        spacing: 8
        // Each side on its own: the style sets some of them itself, and a
        // padding set here would not beat that (the bottom one stayed 2).
        leftPadding: 20
        rightPadding: 20
        topPadding: 20
        bottomPadding: 20

        background: Item {}

        delegate: TextButton {
            kind: DialogButtonBox.buttonRole === DialogButtonBox.AcceptRole
                  || DialogButtonBox.buttonRole === DialogButtonBox.YesRole
                  ? "main" : DialogButtonBox.buttonRole === DialogButtonBox.DestructiveRole
                    ? "danger" : "plain"
        }
    }
}
