// SPDX-License-Identifier: AGPL-3.0-or-later
// The zoom of a tab in the lower panel's header (ADR-0488): out, the whole
// song, in. The first to go where room is least, the wheel doing it too.
import QtQuick
import Ghostnote.App

Row {
    id: root

    /// What the names of its buttons begin with.
    required property string prefix
    property int tight: 0
    property bool shown: true
    property bool canZoomOut: true
    property bool canZoomIn: true
    readonly property bool spare: true
    readonly property real bare: 3 * Theme.scaled(26)
    readonly property real wordRoom: 0

    signal zoomOut()
    signal zoomIn()
    signal showAll()

    visible: shown && tight < 3

    component Step: IconButton {
        required property string command

        implicitWidth: Theme.scaled(26)
        implicitHeight: Theme.toolSmall
        padding: Theme.scaled(4)
        keys: KeyMap.labels[command] ?? ""
    }

    Step {
        objectName: root.prefix + "ZoomOut"
        command: "panel.zoomOut"
        iconPath: Icons.zoomOut
        tip: qsTr("Zoom out")
        enabled: root.canZoomOut
        onClicked: root.zoomOut()
    }
    Step {
        objectName: root.prefix + "WholeSong"
        command: "panel.wholeSong"
        iconPath: Icons.wholeSong
        tip: qsTr("The whole song")
        onClicked: root.showAll()
    }
    Step {
        objectName: root.prefix + "ZoomIn"
        command: "panel.zoomIn"
        iconPath: Icons.zoomIn
        tip: qsTr("Zoom in")
        enabled: root.canZoomIn
        onClicked: root.zoomIn()
    }
}
