// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Sheet {
    id: root

    required property bool dial
    objectName: dial ? "panSettings" : "volumeSettings"
    // Its content and the room of the scroll bar.
    width: Theme.scaled(350) + 12
    height: Math.min(content.implicitHeight + topPadding + bottomPadding, Math.max(100, parent.Window.height - 16))
    margins: 8
    focus: true

    function popup() {
        options.begin();
        x = parent.width + 4;
        y = (parent.height - height) / 2;
        open();
    }

    onClosed: destroy()

    contentItem: Flickable {
        id: page

        contentWidth: width
        contentHeight: content.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroll {}
        FocusFollower {
            view: page
        }
        Column {
            id: content

            width: parent.width - 12
            spacing: 12
            PlainLabel {
                text: root.dial ? qsTr("Pan") : qsTr("Volume")
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            MixerOptions {
                id: options
                level: root.dial ? 0.8 : root.parent?.stored ?? 0.8
                pan: root.dial ? root.parent?.stored ?? 0 : 0
                width: parent.width
                dial: root.dial
                tint: root.parent?.tint ?? Theme.accentInk
            }
            Row {
                spacing: 6
                TextButton {
                    text: qsTr("Reset")
                    onClicked: options.reset(false)
                }
                TextButton {
                    text: qsTr("Cancel")
                    onClicked: root.close()
                }
                TextButton {
                    kind: "main"
                    text: qsTr("Apply")
                    onClicked: {
                        options.apply(false);
                        root.close();
                    }
                }
            }
        }
    }
}
