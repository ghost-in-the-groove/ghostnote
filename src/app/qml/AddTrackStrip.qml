// SPDX-License-Identifier: AGPL-3.0-or-later
// The tracks of the song at the foot of the Add track window, with the one to
// come after them (ADR-0485). Those added from the window go with a click.
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    required property TrackDraft draft
    /// How many of the last tracks were added from here.
    property int added: 0
    /// Whether how many there are is said in words too.
    property bool counted: true

    signal removed(int track)

    readonly property int size: Theme.scaled(26)
    readonly property int first: Math.max(0, tracks.length - 9)
    property var tracks: []

    // Out of sight it keeps what it showed: the tiles would be made again for
    // each song (ADR-0494).
    Binding on tracks {
        when: root.visible
        value: root.document.tracks
        restoreMode: Binding.RestoreNone
    }

    implicitHeight: size
    implicitWidth: row.implicitWidth
    clip: true

    Row {
        id: row

        spacing: Theme.scaled(4)

        PlainLabel {
            height: root.size
            verticalAlignment: Text.AlignVCenter
            rightPadding: Theme.scaled(4)
            visible: root.counted
            text: qsTr("%n track(s)", "", root.tracks.length)
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }

        Repeater {
            model: root.tracks.length - root.first

            delegate: AbstractButton {
                id: tile

                required property int modelData
                readonly property int track: root.first + modelData
                readonly property bool own: track >= root.tracks.length - root.added
                readonly property string name: root.tracks[track]?.name ?? ""
                readonly property color hue: Theme.trackHue(track)
                readonly property bool leaves: own && (hovered || visualFocus)

                objectName: "addTrackAdded-" + track
                implicitWidth: root.size
                implicitHeight: root.size
                enabled: own
                hoverEnabled: true
                focusPolicy: own ? Qt.TabFocus : Qt.NoFocus
                Accessible.name: qsTr("Remove %1").arg(name)
                Accessible.ignored: !own
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("%1: just added, a click removes it").arg(name)
                onClicked: root.removed(track)
                Keys.onReturnPressed: click()
                Keys.onEnterPressed: click()

                HoverHandler {
                    cursorShape: tile.own ? Qt.PointingHandCursor : Qt.ArrowCursor
                }
                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: Qt.alpha(tile.hue, Theme.dark ? 0.22 : 0.14)
                    border.width: tile.visualFocus ? 2 : 0
                    border.color: Theme.accentInk
                }
                contentItem: Item {
                    Icon {
                        anchors.centerIn: parent
                        width: Theme.scaled(17)
                        height: width
                        solid: !tile.leaves
                        path: tile.leaves ? Icons.close
                                          : Icons.instrument(root.tracks[tile.track]?.icon ?? "")
                        color: tile.hue
                    }
                }
            }
        }

        // The one to come.
        Item {
            id: next

            width: root.size
            height: root.size
            visible: root.draft.ready

            readonly property color hue: Themes.shownTrackColour(root.draft.colour)

            Shape {
                anchors.fill: parent

                ShapePath {
                    strokeColor: next.hue
                    strokeWidth: 1.5
                    strokeStyle: ShapePath.DashLine
                    dashPattern: [2.4, 1.8]
                    fillColor: "transparent"

                    PathRectangle {
                        x: 0.75
                        y: 0.75
                        width: next.width - 1.5
                        height: next.height - 1.5
                        radius: Theme.radiusSmall
                    }
                }
            }
            Icon {
                anchors.centerIn: parent
                width: Theme.scaled(17)
                height: width
                solid: true
                path: Icons.instrument(root.draft.icon)
                color: next.hue
            }
        }
    }
}
