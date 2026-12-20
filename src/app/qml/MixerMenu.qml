// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Sheet {
    id: root

    required property bool dial
    property var initial: ({})
    property bool applied: false
    objectName: dial ? "panSettings" : "volumeSettings"
    width: Theme.scaled(374)
    height: Math.min(content.implicitHeight + topPadding + bottomPadding, Math.max(100, parent.Window.height - 16))
    margins: 8
    focus: true

    function popup() {
        const keys = dial ? ["dial", "sensitivity", "showPanValue", "ticks", "snap"]
                          : ["meter", "stereo", "handleStyle", "filled", "strength"];
        for (const key of keys)
            initial[key] = MixerStyle[key];
        x = parent.width + 4;
        y = (parent.height - height) / 2;
        open();
    }

    onAboutToHide: {
        if (!applied) {
            for (const key of Object.keys(initial))
                MixerStyle[key] = initial[key];
        }
    }
    onClosed: destroy()

    contentItem: Flickable {
        contentWidth: width
        contentHeight: content.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroll {}
        Column {
            id: content

            width: parent.width
            spacing: 12
            PlainLabel {
                text: root.dial ? qsTr("Pan") : qsTr("Volume")
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            MixerOptions {
                width: parent.width
                dial: root.dial
                tint: root.parent.tint ?? Theme.accentInk
            }
            Row {
                spacing: 6
                TextButton {
                    text: qsTr("Reset")
                    onClicked: root.dial ? MixerStyle.resetPan() : MixerStyle.resetVolume()
                }
                TextButton {
                    text: qsTr("Cancel")
                    onClicked: root.close()
                }
                TextButton {
                    kind: "main"
                    text: qsTr("Apply")
                    onClicked: {
                        root.applied = true;
                        root.close();
                    }
                }
            }
        }
    }
}
