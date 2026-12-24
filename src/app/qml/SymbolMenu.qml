// SPDX-License-Identifier: AGPL-3.0-or-later
// The menu of a guitar's symbol, opened where it is drawn (ADR-0476). First
// what it is on this note, an edit of the song that can be undone; apart, how
// every symbol of its kind is drawn and coloured, a preference of the reader.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property ScoreDocument document
    /// Where the preferences are kept; the menu has no second part without it.
    property WindowState settings: null
    /// The symbols of the note at the caret, by name.
    readonly property alias symbols: note.symbols
    /// The symbol looked at, as the preferences know it.
    readonly property var kind: preferences.symbols.find(entry => entry.id === note.symbol) ?? ({})
    // Over a staff these have one drawing: what is chosen is the tablature's.
    readonly property bool drawnOnStaff: ["palm-mute", "let-ring", "stroke"].includes(note.symbol)
    readonly property bool staffAlone: document.view === ScoreDocument.Standard
    // What the chosen notes can have, asked while the menu shows: closed, it
    // is kept and every edit would work it out again.
    property var forms: []

    /// Asks for the page of the settings with every symbol, at this one.
    signal settingsRequested(string symbol)

    /// Shows the symbols of the note at the caret, `symbol` first.
    function show(symbol: string) {
        note.symbol = symbol;
        open();
    }

    width: widthInside(Theme.scaled(364))
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onAboutToShow: forms = note.forms
    onOpened: closeButton.forceActiveFocus(Qt.PopupFocusReason)

    NoteSymbols {
        id: note

        document: root.document
        // The note has no symbol left, or the caret went elsewhere.
        onChanged: {
            if (root.visible)
                root.forms = note.forms;
            if (root.opened && note.symbol.length === 0)
                root.close();
        }
    }
    SymbolPreferences {
        id: preferences

        state: root.settings
    }
    ColorDialog {
        id: colourDialog

        property string symbol

        title: qsTr("Colour of the symbol")
        onAccepted: preferences.setColour(symbol, selectedColor.toString())
    }

    component Caption: Label {
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        wrapMode: Text.Wrap
    }

    contentItem: ColumnLayout {
        spacing: 10
        Accessible.role: Accessible.Grouping
        Accessible.name: note.title

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            PlainLabel {
                objectName: "symbolMenuTitle"
                text: note.title
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            Caption {
                Layout.fillWidth: true
                text: qsTr("Measure %1").arg(note.measure)
            }
            IconButton {
                id: closeButton

                objectName: "symbolMenuClose"
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }

        // The other symbols of the note.
        Flow {
            Layout.fillWidth: true
            visible: note.symbols.length > 1
            spacing: 4
            Accessible.role: Accessible.Grouping
            Accessible.name: qsTr("Symbols of this note")

            Repeater {
                model: note.symbols.length

                Chip {
                    required property int index
                    readonly property string name: note.symbols[index] ?? ""

                    objectName: "symbolMenuKind-" + name
                    text: preferences.symbol(name).title ?? ""
                    on: name === note.symbol
                    fontSize: Theme.fontSmall
                    Accessible.role: Accessible.RadioButton
                    onClicked: note.symbol = name
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0

                PlainLabel {
                    text: note.passage > 0 ? qsTr("This passage") : qsTr("This note")
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }
                Caption {
                    objectName: "symbolMenuPassage"
                    Layout.fillWidth: true
                    visible: note.passage > 0
                    text: qsTr("%n beat(s) in a row", "", note.passage)
                }
            }
            TextButton {
                objectName: "symbolMenuRemove"
                implicitHeight: Theme.toolSmall
                text: qsTr("Remove")
                onClicked: note.remove()
            }
        }

        Repeater {
            model: root.forms.length

            ColumnLayout {
                id: form

                required property int index
                readonly property var group: root.forms[index] ?? ({ name: "", choices: [], many: false })

                Layout.fillWidth: true
                spacing: 4

                Caption {
                    Layout.fillWidth: true
                    visible: form.group.name.length > 0
                    text: form.group.name
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 4
                    Accessible.role: Accessible.Grouping
                    Accessible.name: form.group.name.length > 0 ? form.group.name : note.title

                    Repeater {
                        // Their number: a choice made keeps the chips, and the
                        // keyboard on them.
                        model: form.group.choices.length

                        Chip {
                            required property int index
                            readonly property var choice: form.group.choices[index]
                                                          ?? ({ name: "", on: false, refusal: "" })

                            objectName: "symbolMenuForm-" + form.index + "-" + index
                            text: choice.name
                            on: choice.on
                            // As beside the score: one that cannot go there is
                            // dimmed, and says why.
                            tip: choice.refusal
                            opacity: choice.refusal.length > 0 ? 0.38 : 1
                            Accessible.description: choice.refusal
                            Accessible.role: form.group.many ? Accessible.CheckBox : Accessible.RadioButton
                            onClicked: {
                                if (form.group.many || !on)
                                    note.choose(form.index, index);
                            }
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            visible: root.settings !== null
            color: Theme.line
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: root.settings !== null
            spacing: 6

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0

                PlainLabel {
                    objectName: "symbolMenuAll"
                    text: root.kind.all ?? ""
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }
                Caption {
                    Layout.fillWidth: true
                    text: qsTr("In every song you open")
                }
            }
            SymbolTiles {
                Layout.fillWidth: true
                visible: (root.kind.drawings ?? []).length > 0
                preferences: preferences
                symbol: root.kind
            }
            Caption {
                objectName: "symbolMenuStaffOnly"
                Layout.fillWidth: true
                visible: root.staffAlone && !root.drawnOnStaff && (root.kind.drawings ?? []).length > 0
                text: qsTr("This is how tablature draws it. Standard notation has one drawing.")
            }
            SymbolSwatches {
                Layout.fillWidth: true
                preferences: preferences
                symbol: root.kind
                onOtherRequested: (symbol, from) => {
                    colourDialog.symbol = symbol;
                    colourDialog.selectedColor = from;
                    colourDialog.open();
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 2
                spacing: 6

                TextButton {
                    objectName: "symbolMenuReset"
                    implicitHeight: Theme.toolSmall
                    enabled: root.kind.isDefault === false
                    text: qsTr("Reset")
                    onClicked: preferences.reset(note.symbol)
                }
                Item {
                    Layout.fillWidth: true
                }
                TextButton {
                    objectName: "symbolMenuSettings"
                    implicitHeight: Theme.toolSmall
                    text: qsTr("More settings…")
                    onClicked: {
                        const symbol = note.symbol;
                        root.close();
                        root.settingsRequested(symbol);
                    }
                }
            }
        }
    }
}
