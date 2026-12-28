// SPDX-License-Identifier: AGPL-3.0-or-later
// A channel without effects (ADR-0484): the place of its first effect, and
// beside it whole chains made for its instrument, each with the pictures of its
// effects, or, where there is none, the effects most used on it, a click each.
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: root

    required property var desk
    readonly property EffectChainEditor editor: desk.editor
    /// In a low panel: all of it in one row.
    property bool low: false
    /// In a column: the place over the rest, as high as they need.
    property bool stacked: false
    /// The most chains offered, by its height for 0: the rest are in the list
    /// of them all.
    property int most: 0
    /// What there is to start from (EffectChainEditor::startingPoints()).
    property var start: ({})
    readonly property color hue: desk.hue(desk.channel)
    readonly property int gap: Theme.scaled(low || stacked ? 10 : 22)
    readonly property int room: stacked ? width : width - place.width - gap
    readonly property bool ready: (start.chains?.length ?? 0) > 0
    readonly property int fitting: most > 0 ? most : low ? Math.max(1, Math.floor(room / Theme.scaled(206)))
                                                         : Math.max(1, Math.floor((height - Theme.scaled(28)) / Theme.scaled(58)))
    readonly property var chains: (start.chains ?? []).slice(0, fitting)
    // In several rows, three in each: none is left alone.
    readonly property bool oneRow: low || (stacked ? most === 1 : height < Theme.scaled(300))
    readonly property int across: {
        const fit = Math.max(2, Math.floor((Math.min(room, Theme.scaled(660)) + 8) / Theme.scaled(low ? 128 : 112)));
        return Math.min(oneRow && !stacked ? 6 : 3, fit);
    }
    readonly property var kinds: ready ? [] : (start.kinds ?? []).slice(0, oneRow ? across : 6)
    readonly property var titles: ({
        "guitar": [qsTr("Chains made for guitar"), qsTr("Often used on guitar")],
        "bass": [qsTr("Chains made for bass"), qsTr("Often used on bass")],
        "drums": [qsTr("Chains made for drums"), qsTr("Often used on drums")],
        "voice": [qsTr("Chains made for voice"), qsTr("Often used on voice")],
        "master": [qsTr("Chains made for the master"), qsTr("Often used on the master")],
        "bus": [qsTr("Your chains"), qsTr("Often used on a bus")],
        "other": [qsTr("Your chains"), qsTr("Often used")]
    })

    function refresh() {
        start = editor.ready ? editor.startingPoints() : {};
    }
    implicitHeight: stacked ? place.height + gap + offers.implicitHeight : 0
    Component.onCompleted: refresh()
    // Another channel, song or sound on the track, when what suits it differs.
    Connections {
        target: root.editor
        function onFamilyChanged() { root.refresh(); }
    }

    component Card: AbstractButton {
        id: card
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        ToolTip.visible: hovered && ToolTip.text.length > 0
        ToolTip.delay: Theme.tipDelay
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        background: Rectangle {
            radius: 9
            color: card.down ? Qt.tint(Theme.surface, Theme.pressed) : card.hovered ? Qt.tint(Theme.surface, Theme.hover) : Theme.surface
            border.width: card.visualFocus ? 2 : card.hovered ? 1 : 0
            border.color: card.visualFocus ? Theme.accentInk : Qt.alpha(root.hue, 0.6)
        }
    }
    // What an effect does with the values it is offered with, as its tile will
    // draw it; its icon for one without a drawing.
    component Well: Rectangle {
        id: well
        required property var sample
        radius: 5
        color: Theme.desk
        EffectShape {
            id: drawing
            anchors.fill: parent
            anchors.margins: 1
            sample: well.sample
            grid: "transparent"
            faint: Qt.alpha(Theme.inkSoft, 0.4)
            wave: root.hue
            fill: Qt.alpha(root.hue, 0.18)
            thickness: 1.5
        }
        Icon {
            visible: !drawing.draws
            anchors.centerIn: parent
            width: Math.min(28, parent.height - 10)
            height: width
            path: Icons.effect(well.sample.kind)
            color: root.hue
        }
    }

    AbstractButton {
        id: place
        objectName: "effectsEmptyAdd"
        width: root.stacked ? root.width : Theme.scaled(root.low ? 124 : 148)
        height: root.stacked ? Theme.scaled(76) : root.height
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        enabled: root.editor.ready
        Accessible.name: qsTr("Add an effect")
        onClicked: root.desk.addAt(root.desk.channel, place)
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        background: Rectangle {
            radius: 9
            color: place.down ? Theme.pressed : place.hovered ? Theme.hover : "transparent"
            Shape {
                anchors.fill: parent
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeColor: place.visualFocus ? Theme.accentInk : place.hovered ? root.hue : Qt.alpha(Theme.inkSoft, 0.45)
                    strokeWidth: place.visualFocus ? 2 : 1
                    strokeStyle: place.visualFocus ? ShapePath.SolidLine : ShapePath.DashLine
                    dashPattern: [4, 3]
                    fillColor: "transparent"
                    PathRectangle {
                        x: 1
                        y: 1
                        width: place.width - 2
                        height: place.height - 2
                        radius: 9
                    }
                }
            }
        }
        contentItem: Item {
            Column {
                anchors.centerIn: parent
                spacing: root.low ? 0 : 4
                Icon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: Theme.scaled(root.low ? 18 : 24)
                    height: width
                    path: Icons.plus
                    color: root.hue
                }
                PlainLabel {
                    padding: 0
                    text: qsTr("Add an effect")
                    tells: false
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }
            }
        }
    }

    Column {
        id: offers
        x: root.stacked ? 0 : place.width + root.gap
        y: root.stacked ? place.height + root.gap : Math.max(0, (root.height - implicitHeight) / 2)
        width: root.low ? root.room : Math.min(root.room, Theme.scaled(660))
        spacing: 4
        Item {
            visible: !root.low
            width: parent.width
            height: Theme.scaled(24)
            PlainLabel {
                width: parent.width - all.width
                height: parent.height
                padding: 0
                verticalAlignment: Text.AlignVCenter
                text: root.titles[root.start.family ?? "other"][root.ready ? 0 : 1]
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
            ConsoleButton {
                id: all
                objectName: "effectsEmptyAll"
                anchors.right: parent.right
                height: parent.height
                implicitHeight: height
                small: true
                textSize: Theme.fontSmall
                text: qsTr("All the chains")
                hint: text
                ink: hovered ? Theme.ink : Theme.inkSoft
                onClicked: root.desk.showPresets(all)
            }
        }
        // Whole chains: a row each, or side by side in a low panel.
        Grid {
            visible: root.ready
            columns: root.low ? root.fitting : 1
            spacing: 4
            Repeater {
                model: root.chains
                Card {
                    id: offered
                    required property var modelData
                    required property int index
                    readonly property string title: modelData.title
                    readonly property string says: modelData.says
                    // So many of its effects: the rest are told by a number.
                    readonly property var shown: modelData.effects.slice(0, 4)
                    readonly property int wellWidth: Theme.scaled(root.low ? 34 : root.room < Theme.scaled(440) ? 38 : 58)
                    objectName: "effectsEmptyChain" + index
                    width: root.low ? Math.min(Theme.scaled(300), (root.room - 4 * (root.chains.length - 1)) / root.chains.length) : offers.width
                    height: root.low ? Math.min(place.height, Theme.scaled(62)) : root.stacked ? Theme.scaled(82) : Theme.scaled(54)
                    Accessible.name: title
                    Accessible.description: says
                    ToolTip.text: says
                    onClicked: {
                        // Its row in the list as it is now: a search may have been its last.
                        const now = root.editor.chainPresetList("")
                                        .find(each => each.title === modelData.title && each.mine === modelData.mine);
                        if (now)
                            root.editor.chooseChainPreset(now.row);
                        if (root.editor.count > 0)
                            root.desk.showAdded(0);
                    }
                    contentItem: Item {
                        readonly property bool over: root.low || root.stacked
                        Column {
                            id: words
                            x: root.low ? 10 : 14
                            y: parent.over ? Math.max(4, (parent.height - height - wells.height - 6) / 2) : (parent.height - height) / 2
                            width: (parent.over ? parent.width : wells.x) - x - 8
                            PlainLabel {
                                width: parent.width
                                padding: 0
                                text: offered.title
                                elide: Text.ElideRight
                                tells: false
                                font.pixelSize: Theme.fontSmall
                                font.weight: Font.DemiBold
                                color: Theme.ink
                            }
                            PlainLabel {
                                visible: !root.low
                                width: parent.width
                                padding: 0
                                text: offered.says
                                elide: Text.ElideRight
                                tells: false
                                font.pixelSize: Theme.fontCaption
                                color: Theme.inkSoft
                            }
                        }
                        // All of them start in one column, whatever they hold.
                        Row {
                            id: wells
                            x: parent.over ? words.x : parent.width - 4 * offered.wellWidth - 3 * 8 - Theme.scaled(28)
                            y: parent.over ? words.y + words.height + 6 : (parent.height - height) / 2
                            Repeater {
                                model: offered.shown
                                Row {
                                    id: linked
                                    required property var modelData
                                    required property int index
                                    Rectangle {
                                        visible: linked.index > 0
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 8
                                        height: 1.5
                                        color: Qt.alpha(root.hue, 0.7)
                                    }
                                    Well {
                                        sample: linked.modelData
                                        width: offered.wellWidth
                                        height: Theme.scaled(root.low ? 24 : root.stacked ? 32 : 40)
                                    }
                                }
                            }
                            PlainLabel {
                                visible: offered.modelData.effects.length > offered.shown.length
                                height: parent.height
                                padding: 0
                                leftPadding: 6
                                verticalAlignment: Text.AlignVCenter
                                tells: false
                                text: "+" + (offered.modelData.effects.length - offered.shown.length)
                                font.pixelSize: Theme.fontCaption
                                color: Theme.inkSoft
                            }
                        }
                    }
                }
            }
        }
        // The effects one by one.
        Grid {
            visible: !root.ready
            columns: root.across
            spacing: 8
            Repeater {
                model: root.kinds
                Card {
                    id: single
                    required property var modelData
                    required property int index
                    readonly property int wellWidth: Theme.scaled(root.low ? 34 : 92)
                    objectName: "effectsEmptyKind" + index
                    width: root.stacked ? (offers.width - 8 * (root.across - 1)) / root.across : Theme.scaled(root.low ? 120 : 104)
                    height: root.low ? Math.min(place.height, Theme.scaled(36)) : Theme.scaled(84)
                    Accessible.name: qsTr("Add %1").arg(modelData.name)
                    Accessible.description: modelData.about
                    ToolTip.text: modelData.about
                    onClicked: {
                        if (root.editor.add(modelData.kind))
                            root.desk.showAdded(root.editor.current);
                    }
                    contentItem: Item {
                        Well {
                            id: picture
                            sample: single.modelData.sample
                            x: root.low ? 6 : (parent.width - width) / 2
                            y: root.low ? (parent.height - height) / 2 : 6
                            width: Math.min(single.wellWidth, parent.width - 12)
                            height: Theme.scaled(root.low ? 24 : 52)
                        }
                        PlainLabel {
                            x: root.low ? picture.x + picture.width + 6 : 2
                            y: root.low ? (parent.height - height) / 2 : picture.y + picture.height + (parent.height - picture.y - picture.height - height) / 2
                            width: parent.width - x - 2
                            padding: 0
                            text: single.modelData.name
                            elide: Text.ElideRight
                            tells: false
                            horizontalAlignment: root.low ? Text.AlignLeft : Text.AlignHCenter
                            font.pixelSize: Theme.fontSmall
                            font.weight: Font.DemiBold
                            color: Theme.ink
                        }
                    }
                }
            }
        }
    }
}
