// SPDX-License-Identifier: AGPL-3.0-or-later
// What chooses the page of controls (ADR-0484): the names of the pages, or an
// equaliser's bands by number, with one to add and to take out.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The equaliser's bands (EqEditor), null for another effect.
    property var bands: null
    property color tint: Theme.accent
    property bool small: false
    /// The page chosen, by the kind it was chosen for: another kind starts at
    /// its first.
    property string kind
    property int chosen: 0
    readonly property bool equaliser: editor.openKind === "eq"
    readonly property int page: equaliser ? (bands?.selected ?? -1)
                                          : kind === editor.openKind ? Math.min(chosen, editor.openPages.length - 1) : 0
    readonly property bool needed: equaliser || editor.openPages.length > 1

    function show(index: int) {
        kind = editor.openKind;
        chosen = index;
    }

    implicitHeight: needed ? Theme.scaled(small ? 23 : 26) : 0
    visible: needed

    Loader {
        anchors.fill: parent
        active: root.needed
        sourceComponent: root.equaliser ? bandPills : pages
    }
    Component {
        id: pages
        Item {
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.line
            }
            Row {
                id: tabs
                spacing: root.small ? 13 : 16
                height: parent.height
                Accessible.role: Accessible.PageTabList
                Repeater {
                    model: root.editor.openPages
                    Item {
                        id: tab
                        required property int index
                        required property var modelData
                        readonly property bool current: root.page === index
                        /// Something on it is not as it starts.
                        readonly property bool changed: index > 0 && root.editor.openValues.length >= 0
                                                        && !root.editor.pageAtDefaults(index)
                        width: word.implicitWidth
                        height: tabs.height
                        activeFocusOnTab: true
                        Accessible.role: Accessible.PageTab
                        Accessible.name: changed ? qsTr("%1, changed").arg(word.text) : word.text
                        Accessible.selected: current
                        Accessible.onPressAction: root.show(index)
                        Keys.onLeftPressed: step(-1)
                        Keys.onRightPressed: step(1)
                        function step(by: int) {
                            const next = parent.children[index + by];
                            if (index + by < 0 || index + by >= root.editor.openPages.length)
                                return;
                            root.show(index + by);
                            next.forceActiveFocus(Qt.TabFocusReason);
                        }
                        Text {
                            id: word
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            text: tab.modelData.title || qsTr("Basic")
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontSmall
                            color: tab.current || over.hovered ? Theme.ink : Theme.inkSoft
                        }
                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: 2
                            color: tab.current ? root.tint : "transparent"
                        }
                        Rectangle {
                            visible: tab.changed
                            x: parent.width + 3
                            y: 7
                            width: 4
                            height: 4
                            radius: 2
                            color: root.tint
                        }
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: -3
                            visible: tab.activeFocus
                            radius: 4
                            color: "transparent"
                            border.width: 2
                            border.color: Theme.accentInk
                        }
                        HoverHandler {
                            id: over
                            cursorShape: Qt.PointingHandCursor
                        }
                        TapHandler { onTapped: root.show(tab.index) }
                    }
                }
            }
        }
    }
    Component {
        id: bandPills
        Item {
            id: pills
            // One is always chosen, for its knobs to show.
            function choose() {
                if (root.bands !== null && root.bands.selected < 0 && list.count > 0)
                    root.bands.selected = list.itemAt(0).band;
            }
            Timer {
                id: choosing
                interval: 0
                onTriggered: pills.choose()
            }
            Row {
                spacing: 2
                Repeater {
                    id: list
                    model: root.bands
                    onItemAdded: choosing.restart()
                    onItemRemoved: choosing.restart()
                    ConsoleButton {
                        required property int band
                        required property bool bypassed
                        height: pills.height
                        implicitHeight: height
                        // Less when there are many, never past the buttons after them.
                        width: Math.min(Theme.scaled(26), (pills.width - 3 * height - 8) / Math.max(1, list.count) - 2)
                        // The number its point has in the curve.
                        text: String(band + 1)
                        hint: qsTr("Band %1").arg(band + 1)
                        struck: bypassed
                        ink: Theme.inkSoft
                        tint: root.tint
                        inkOn: Theme.ink
                        wash: Qt.alpha(root.tint, 0.3)
                        checked: root.bands?.selected === band
                        onClicked: root.bands.selected = band
                    }
                }
                ConsoleButton {
                    objectName: "effectBandAdd"
                    height: pills.height
                    implicitHeight: height
                    width: Theme.scaled(26)
                    path: Icons.plus
                    iconSize: 14
                    hint: qsTr("Add a band")
                    enabled: root.bands?.room ?? false
                    onClicked: {
                        const band = root.bands.press(root.bands.xOf(1000), root.bands.yOf(0));
                        if (band < 0)
                            return;
                        root.bands.release(band);
                        root.bands.selected = band;
                    }
                }
            }
            PlainLabel {
                visible: list.count === 0
                x: Theme.scaled(34)
                width: parent.width - x
                height: parent.height
                padding: 0
                verticalAlignment: Text.AlignVCenter
                text: qsTr("Click the curve to add a band")
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
            Row {
                anchors.right: parent.right
                visible: list.count > 0
                ConsoleButton {
                    readonly property int place: 6 + (root.bands?.selected ?? 0) * 6
                    objectName: "effectBandPower"
                    height: pills.height
                    implicitHeight: height
                    width: Theme.scaled(26)
                    path: Icons.power
                    iconSize: 14
                    tint: root.tint
                    wash: "transparent"
                    enabled: list.count > 0
                    checked: (root.editor.openValues[place] ?? 0) < 0.5
                    hint: checked ? qsTr("Turn this band off") : qsTr("Turn this band on")
                    onClicked: root.editor.commit(place, checked ? 1 : 0)
                }
                ConsoleButton {
                    objectName: "effectBandRemove"
                    height: pills.height
                    implicitHeight: height
                    width: Theme.scaled(26)
                    path: Icons.trash
                    iconSize: 14
                    hint: qsTr("Take this band out")
                    enabled: list.count > 0
                    onClicked: {
                        const gone = root.bands.selected;
                        root.bands.selected = -1;
                        root.bands.remove(gone);
                    }
                }
            }
        }
    }
}
