// SPDX-License-Identifier: AGPL-3.0-or-later
// The right side of Settings (ADR-0490): the option on show drawn with the
// value it has or the one pointed at, what it does in words, and where and to
// what it applies. In a narrow window it lies under the list, side by side.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App
import "PreferencesSearch.js" as Search

FocusScope {
    id: root

    required property PreferenceValues values
    /// The option on show, an entry of PreferencesCatalog, or null.
    property var entry: null
    /// A value not chosen to show it with, or undefined for the one it has.
    property var trial: undefined
    /// Drawing and words side by side.
    property bool across: false
    /// "Reset everything" has been asked for and is to be confirmed.
    property bool asking: false

    readonly property real em: Theme.fontBody
    readonly property string prefId: entry?.prefId ?? ""
    readonly property var kept: entry ? values.read(prefId) : undefined
    readonly property var shown: trial === undefined ? kept : trial
    readonly property bool trying: trial !== undefined && trial !== kept
    readonly property string about: entry ? values.about(entry, shown) : ""
    /// The mouse's gestures are told one at a time.
    property int gesture: 0
    property string message: ""

    signal resetConfirmed
    signal resetRefused

    /// Says `text` over the drawing for a moment.
    function say(text: string) {
        message = text;
        quiet.restart();
    }

    function hear() {
        if (shown === false) {
            say(qsTr("With this option off it does not sound"));
            return;
        }
        switch (prefId) {
        case "hearOnEntry":
            values.playback.playTestTone(196, 0.5);
            break;
        case "a4":
            values.playback.playTestTone(shown, 2.4);
            break;
        case "outputDevice":
            values.playback.playTestTone(440, 1.5);
            break;
        default:
            values.playback.auditionClicks();
        }
    }

    function askFocus() {
        confirm.forceActiveFocus(Qt.TabFocusReason);
    }

    // Once both have settled, for the drawing to change once.
    function draw() {
        art.show(entry, shown);
    }
    onEntryChanged: Qt.callLater(draw)
    onShownChanged: Qt.callLater(draw)

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Preview")

    Timer {
        id: quiet
        interval: 2200
        onTriggered: root.message = ""
    }

    Rectangle {
        id: view

        width: root.across ? root.width / 2 : root.width
        height: root.across ? root.height : Math.min(23 * root.em, 0.56 * root.height)
        // The theme that is not in use is seen in its window alone.
        color: ["lightTheme", "darkTheme", "lightThemePage", "darkThemePage"].includes(root.prefId) ? Theme.desk : art.c.desk
        clip: true

        PreferencePreview {
            id: art

            readonly property real most: view.height - 2 * margin
            readonly property real margin: (root.across ? 1 : 1.6) * root.em

            objectName: "prefPreview"
            anchors.centerIn: parent
            width: view.width - 2 * margin
            scale: Math.min(1, most / Math.max(1, height))
            values: root.values
            gesture: root.gesture
            Accessible.role: Accessible.Graphic
            Accessible.name: root.entry ? root.entry.title + ": " + root.values.label(root.entry, root.shown) : ""
            Accessible.description: root.about
        }
        Rectangle {
            visible: root.trying || root.message.length > 0
            x: 0.8 * root.em
            y: 0.8 * root.em
            width: flag.implicitWidth + 1.3 * root.em
            height: flag.implicitHeight + 0.4 * root.em
            radius: Theme.radiusSmall
            color: Theme.night

            Label {
                id: flag

                objectName: "prefTrial"
                anchors.centerIn: parent
                text: root.message.length > 0 ? root.message
                    : qsTr("It would look like this: %1").arg(root.entry ? root.values.label(root.entry, root.shown) : "")
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: Theme.pearl
            }
        }
        TextButton {
            objectName: "prefListen"
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 0.8 * root.em
            visible: root.entry?.listen !== undefined
            enabled: !root.values.playback.playing
            kind: "main"
            iconPath: Icons.sound
            text: root.entry?.listen ?? ""
            onClicked: root.hear()
        }
    }
    Rectangle {
        x: root.across ? view.width : 0
        y: root.across ? 0 : view.height
        width: root.across ? 1 : parent.width
        height: root.across ? parent.height : 1
        color: Theme.line
    }

    component Fact: Row {
        id: fact

        required property string name
        required property string said

        visible: said.length > 0
        spacing: root.em

        PlainLabel {
            width: 7 * root.em
            text: fact.name
            font.pixelSize: Theme.fontBody
            color: Theme.inkSoft
        }
        Label {
            width: fact.parent.width - 8 * root.em
            text: fact.said
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontBody
            color: Theme.ink
        }
    }

    component Told: Label {
        width: parent?.width ?? 0
        visible: text.length > 0
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        lineHeight: 1.25
        font.pixelSize: root.em
        color: Theme.ink
    }

    Flickable {
        id: told

        readonly property real side: (root.across ? 1.2 : 1.5) * root.em

        x: root.across ? view.width + 1 : 0
        y: root.across ? 0 : view.height + 1
        width: root.width - x
        height: root.height - y
        contentWidth: width
        contentHeight: words.height + 2.6 * root.em
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: Scroll {}

        Column {
            id: words

            x: told.side
            y: (root.across ? 1 : 1.3) * root.em
            width: told.width - 2 * x
            spacing: 0.7 * root.em
            visible: root.entry !== null

            Told {
                objectName: "prefStageTitle"
                text: root.entry?.title ?? ""
                font.pixelSize: 1.2 * root.em
                font.weight: Font.DemiBold
                Accessible.role: Accessible.Heading
            }
            Told {
                objectName: "prefStageText"
                text: root.entry?.description ?? ""
            }
            Rectangle {
                visible: root.about.length > 0
                width: parent.width
                height: choice.height + 1.2 * root.em
                radius: Theme.radiusCard
                color: Qt.alpha(Theme.accentInk, 0.08)

                Told {
                    id: choice

                    x: 0.8 * root.em
                    y: 0.6 * root.em
                    width: parent.width - 2 * x
                    textFormat: Text.StyledText
                    text: root.entry ? "<b>" + Search.safe(root.values.label(root.entry, root.shown)) + ".</b> "
                                       + Search.safe(root.about) : ""
                }
            }
            Told {
                text: root.entry?.tip ?? ""
                color: Theme.inkSoft
            }
            Told {
                text: root.entry?.note ?? ""
                color: Theme.inkSoft
            }
            Told {
                objectName: "prefNotice"
                text: root.prefId.length > 0 ? root.values.notice(root.prefId) : ""
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                color: ["outputDevice", "soundFont", "buildUpdates"].includes(root.prefId) ? Theme.dangerInk : Theme.inkSoft
            }

            Rectangle {
                visible: root.asking && root.prefId === "resetAll"
                width: parent.width
                height: question.height + 1.4 * root.em
                radius: 9
                color: "transparent"
                border.color: Theme.danger

                Column {
                    id: question

                    x: 0.8 * root.em
                    y: 0.7 * root.em
                    width: parent.width - 2 * x
                    spacing: 0.6 * root.em
                    Told {
                        text: qsTr("Reset %n option(s)?", "", root.values.changes.length)
                        font.weight: Font.DemiBold
                    }
                    Row {
                        spacing: 0.6 * root.em
                        TextButton {
                            id: confirm
                            objectName: "prefResetAllConfirm"
                            kind: "danger"
                            text: qsTr("Reset")
                            onClicked: root.resetConfirmed()
                        }
                        TextButton {
                            objectName: "prefResetAllCancel"
                            text: qsTr("Cancel")
                            onClicked: root.resetRefused()
                        }
                    }
                }
            }

            // The reader's own palettes of the symbols: kept by a name.
            Row {
                id: palettes

                readonly property var inForce: root.values.symbols.palettes.find(palette => palette.id === root.values.symbols.palette) ?? null

                visible: root.prefId === "symbols" && (inForce === null || inForce.own)
                spacing: 0.6 * root.em

                Field {
                    id: paletteName

                    objectName: "symbolPaletteName"
                    visible: palettes.inForce === null
                    maximumLength: 24
                    placeholderText: qsTr("Name of your palette")
                    Accessible.name: placeholderText
                    onAccepted: {
                        if (root.values.symbols.keepPalette(text))
                            clear();
                    }
                }
                TextButton {
                    objectName: "symbolPaletteKeep"
                    visible: palettes.inForce === null
                    enabled: paletteName.text.trim().length > 0
                    text: qsTr("Keep palette")
                    onClicked: paletteName.accepted()
                }
                TextButton {
                    objectName: "symbolPaletteRemove"
                    visible: palettes.inForce !== null
                    text: qsTr("Delete palette")
                    onClicked: root.values.symbols.removePalette(palettes.inForce.id)
                }
            }

            Item {
                width: parent.width
                height: 0.4 * root.em
                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 1
                    color: Theme.line
                }
            }
            Column {
                width: parent.width
                spacing: 0.3 * root.em

                Fact {
                    name: qsTr("Applies to")
                    said: root.entry ? PreferencesCatalog.scopeText(root.entry.scope) : ""
                }
                Fact {
                    name: qsTr("Default")
                    said: root.entry ? root.values.label(root.entry, root.values.standard(root.prefId)) : ""
                }
                Fact {
                    name: qsTr("Shortcut")
                    said: [root.entry?.command, root.entry?.command2].map(command => KeyMap.labels[command ?? ""] ?? "")
                                                                     .filter(keys => keys.length > 0).join(", ")
                }
                Fact {
                    name: qsTr("Also in")
                    said: root.entry?.also ?? ""
                }
            }
        }
    }
}
