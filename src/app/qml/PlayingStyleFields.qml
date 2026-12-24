// SPDX-License-Identifier: AGPL-3.0-or-later
// How the hand that plucks plays a track where no stroke is written (ADR-0495):
// a tile for each hand its instrument is played with, the ways that hand has of
// sharing the notes out, and what the chosen one does, in words.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: root

    required property ScoreDocument document
    required property int track
    /// The track as ScoreDocument.tracks gives it.
    required property var info

    readonly property var offered: info.playingStyles ?? []
    readonly property string style: info.playingStyle ?? ""
    readonly property int strings: (info.tuning ?? "").split(" ").length
    /// The hands it is played with, its usual one first, each with the styles
    /// of core::PlayingStyle it has here.
    readonly property var hands: [
        { name: qsTr("Pick"), icon: Icons.strokes, sign: "", styles: ["pick", "pick-alternate", "pick-down"] },
        { name: qsTr("Fingers"), icon: "", sign: "p i m a", styles: ["fingers", "fingers-alternate"] },
        { name: qsTr("Hybrid"), icon: Icons.pickDown, sign: "m a", styles: ["hybrid"] },
        { name: qsTr("Slap"), icon: "", sign: "S P", styles: ["slap"] },
        { name: qsTr("Three fingers"), icon: "", sign: "p i m", styles: ["three-finger"] },
        { name: qsTr("Clawhammer"), icon: "", sign: "i p", styles: ["clawhammer"] },
        { name: qsTr("Thumb"), icon: "", sign: "p", styles: ["thumb"] }
    ].map(hand => Object.assign({ first: offered.findIndex(style => hand.styles.includes(style)) }, hand))
     .filter(hand => hand.first >= 0)
     .sort((a, b) => a.first - b.first)
    /// What the hand in use can do, none for one way alone.
    readonly property var ways: {
        const hand = hands.find(hand => hand.styles.includes(style));
        const own = offered.filter(each => hand?.styles.includes(each));
        return own.length > 1 ? own : [];
    }

    function wayName(style: string): string {
        switch (style) {
        case "pick": return qsTr("On the beat");
        case "pick-alternate": return qsTr("Alternate");
        case "pick-down": return qsTr("Down");
        case "fingers": return qsTr("One a string");
        default: return qsTr("Index and middle");
        }
    }

    function explained(style: string): string {
        switch (style) {
        case "pick": return qsTr("Down on each beat and up in between. A rest does not turn it round.");
        case "pick-alternate": return qsTr("Down and up, note by note, wherever they fall.");
        case "pick-down": return qsTr("Every stroke down: harder and more even, for riffs.");
        case "fingers":
            return strings > 4 ? qsTr("The thumb on the %n low string(s), and a finger for each high one.", "", strings - 3)
                               : qsTr("A finger for each string, from the thumb to the ring finger.");
        case "fingers-alternate": return qsTr("The index and the middle finger by turns, for melodies and scales.");
        case "hybrid": return qsTr("The pick plays the low strings, and the middle and ring fingers the high ones.");
        case "slap": return qsTr("The thumb strikes the low strings and the index pulls the two high ones.");
        case "three-finger": return qsTr("Thumb, index and middle in a roll. No finger plays twice in a row.");
        case "clawhammer": return qsTr("The nail comes down on the strings and the thumb answers on the fifth.");
        case "thumb": return qsTr("Everything with the flesh of the thumb: soft and round.");
        default: return "";
        }
    }

    spacing: 8

    component Tile: AbstractButton {
        id: tile

        required property var modelData
        readonly property bool chosen: modelData.styles.includes(root.style)
        readonly property color ink: chosen ? Theme.accentInk : Theme.ink

        objectName: "playingHand-" + modelData.styles[0]
        text: modelData.name
        implicitHeight: Theme.scaled(58)
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.RadioButton
        Accessible.name: text
        Accessible.checked: chosen
        Keys.onReturnPressed: click()
        Keys.onEnterPressed: click()
        onClicked: {
            if (!chosen)
                root.document.setPlayingStyle(root.track, root.offered[modelData.first]);
        }

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: Theme.radiusCard
            color: tile.chosen ? Theme.accentWash : tile.down ? Theme.pressed : tile.hovered ? Theme.hover : "transparent"
            border.width: tile.visualFocus ? 2 : 1
            border.color: tile.chosen || tile.visualFocus ? Theme.accentInk : Theme.line
        }
        contentItem: Item {
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                y: Theme.scaled(9)
                height: Theme.scaled(20)
                spacing: 5

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: path.length > 0
                    width: Theme.scaled(18)
                    height: width
                    path: tile.modelData.icon
                    color: tile.ink
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: text.length > 0
                    text: tile.modelData.sign
                    textFormat: Text.PlainText
                    font.family: "Georgia"
                    font.italic: true
                    font.weight: Font.DemiBold
                    font.pixelSize: Theme.scaled(15)
                    color: tile.ink
                }
            }
            PlainLabel {
                y: Theme.scaled(34)
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: tile.text
                font.pixelSize: Theme.fontSmall
                color: tile.ink
                elide: Text.ElideRight
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        Accessible.role: Accessible.Grouping
        Accessible.name: qsTr("Playing style")

        Repeater {
            model: root.hands

            delegate: Tile {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
            }
        }
    }

    SegmentedControl {
        objectName: "playingWays"
        visible: root.ways.length > 0
        sidePadding: 8
        fontSize: Theme.fontSmall
        labels: root.ways.map(root.wayName)
        currentIndex: root.ways.indexOf(root.style)
        onActivated: index => root.document.setPlayingStyle(root.track, root.ways[index])
    }

    PlainLabel {
        objectName: "playingExplained"
        Layout.fillWidth: true
        text: root.explained(root.style)
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        wrapMode: Text.Wrap
    }
}
