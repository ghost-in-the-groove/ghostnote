// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import Ghostnote.App

AppMenu {
    id: root

    required property bool dial
    onClosed: destroy()
    Instantiator {
        model: root.dial ? MixerStyle.dials : MixerStyle.meters
        delegate: AppMenuItem {
            required property string modelData
            required property int index
            text: modelData
            chosen: index === (root.dial ? MixerStyle.dial : MixerStyle.meter)
            onTriggered: {
                if (root.dial)
                    MixerStyle.dial = index;
                else
                    MixerStyle.meter = index;
            }
        }
        onObjectAdded: (index, item) => root.insertItem(index, item)
        onObjectRemoved: (index, item) => root.removeItem(item)
    }
    AppMenuSeparator { visible: !root.dial }
    AppMenuItem {
        visible: !root.dial
        text: MixerStyle.channels[0]
        chosen: !MixerStyle.stereo
        onTriggered: MixerStyle.stereo = false
    }
    AppMenuItem {
        visible: !root.dial
        text: MixerStyle.channels[1]
        chosen: MixerStyle.stereo
        onTriggered: MixerStyle.stereo = true
    }
}
