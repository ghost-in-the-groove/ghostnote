// SPDX-License-Identifier: AGPL-3.0-or-later
// The song by its sections (ADR-0499): each with its measures and what changes
// where it starts, and between them the measures where something else changes.
// A click takes the score there and selects the section, for Play or the loop to
// repeat; a double click or F2 names it in its place.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property SongOutlineModel outline
    /// The view it scrolls with, and where it is in what that view shows.
    required property Flickable view
    required property real offset
    readonly property int rowHeight: Theme.scaled(28)

    signal measureRequested(int measure)
    /// A section was chosen: its measures.
    signal sectionRequested(int first, int last)
    signal loopRequested(int first, int last)
    /// A name is being typed: `write` puts it in the song once it is left,
    /// unless it is null, for one given up.
    signal typed(string text, var write)
    signal finished

    /// Names a section from the caret's measure, in a row of its own.
    function nameHere() {
        outline.naming = outline.document.caretMeasure;
        reveal(outline.here);
    }

    /// Scrolls the least that shows a row.
    function reveal(row: int) {
        const from = offset + row * rowHeight;
        view.contentY = Math.max(0, Math.min(from, Math.max(view.contentY, from + rowHeight - view.height)));
    }

    function step(from: int, by: int) {
        const row = Math.max(0, Math.min(outline.count - 1, from + by));
        reveal(row);
        list.forceLayout();
        list.itemAtIndex(row)?.forceActiveFocus(Qt.TabFocusReason);
    }

    implicitHeight: outline.count * rowHeight

    // Only the rows in sight are made: a song from a sequencer may change its
    // tempo in every measure. The list stays under the view as it scrolls.
    ListView {
        id: list

        objectName: "songOutline"
        width: parent.width
        height: Math.min(root.height, root.view.height)
        y: Math.max(0, Math.min(root.view.contentY - root.offset, root.height - height))
        contentY: originY + y
        interactive: false
        // A current row would take the keyboard from the name typed in one.
        currentIndex: -1
        cacheBuffer: 4 * root.rowHeight
        model: root.outline
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Sections")

        delegate: AbstractButton {
            id: row

            required property int index
            required property int measure
            required property int last
            required property string name
            required property string changes
            readonly property bool naming: root.outline.naming === measure
            readonly property bool section: name.length > 0 || naming
            readonly property bool here: root.outline.here === index

            function openMenu(under: Item) {
                if (!section)
                    return;
                sectionMenu.measure = measure;
                sectionMenu.last = last;
                if (under)
                    sectionMenu.popup(under, Theme.scaled(20), under.height);
                else
                    sectionMenu.popup();
            }

            // The name is left: Enter and Escape give the row the keyboard, Tab and
            // a click take it where they go. The field is gone once `naming` is.
            function leave(back: bool) {
                if (!naming)
                    return;
                root.finished();
                root.outline.naming = -1;
                if (back && section)
                    forceActiveFocus(Qt.TabFocusReason);
            }

            objectName: "songOutlineRow"
            width: list.width
            height: root.rowHeight
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            // A change inside a section is a pixel shorter at each side.
            topInset: section ? 0 : 1
            bottomInset: topInset
            Accessible.role: Accessible.ListItem
            Accessible.name: (section ? qsTr("%1, measures %2 to %3").arg(name).arg(measure + 1).arg(last + 1)
                                      : qsTr("Measure %1").arg(measure + 1)) + (changes ? ", " + changes : "")
            Accessible.selected: here
            onClicked: section ? root.sectionRequested(measure, last) : root.measureRequested(measure)
            onDoubleClicked: {
                if (section)
                    root.outline.naming = measure;
            }
            Keys.onUpPressed: root.step(index, -1)
            Keys.onDownPressed: root.step(index, 1)
            Keys.onReturnPressed: click()
            Keys.onEnterPressed: click()
            // F2, a command elsewhere, is the name's here.
            Keys.onShortcutOverride: event => event.accepted = section && event.key === Qt.Key_F2
                                                               && event.modifiers === Qt.NoModifier
            Keys.onPressed: event => {
                event.accepted = true;
                if (event.key === Qt.Key_F2 && section)
                    root.outline.naming = measure;
                else if (event.key === Qt.Key_Menu
                         || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)))
                    openMenu(row);
                else
                    event.accepted = false;
            }

            HoverHandler { cursorShape: Qt.PointingHandCursor }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: row.openMenu(null)
            }

            background: Rectangle {
                radius: Theme.radiusSmall
                color: row.here || row.naming ? Theme.accentWash : row.hovered ? Theme.hover : "transparent"
                border.width: row.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }

            contentItem: Item {
                visible: !row.naming

                PlainLabel {
                    id: title

                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    // What changes keeps its room; the name gives way.
                    width: Math.min(implicitWidth, Math.max(Theme.scaled(48),
                           range.x - x - 7 - (row.changes ? changed.implicitWidth + 7 : 0)))
                    visible: row.section
                    text: row.name
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: row.here ? Theme.accentInk : Theme.ink
                    elide: Text.ElideRight
                }
                PlainLabel {
                    id: changed

                    x: row.section ? title.x + title.width + 7 : 20
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(implicitWidth, Math.max(0, range.x - 7 - x))
                    text: row.changes
                    font.pixelSize: Theme.fontSmall
                    color: row.here ? Theme.ink : Theme.inkSoft
                    elide: Text.ElideRight
                }
                PlainLabel {
                    id: range

                    x: parent.width - width - 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: (row.measure + 1) + (row.section && row.last > row.measure ? "–" + (row.last + 1) : "")
                    font.pixelSize: Theme.fontSmall
                    font.features: ({ "tnum": 1 })
                    color: row.here ? Theme.ink : Theme.inkSoft
                }
            }

            Loader {
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 6
                anchors.topMargin: 2
                anchors.bottomMargin: 2
                active: row.naming
                onLoaded: (item as Field).selectWhole()

                sourceComponent: Field {
                    objectName: "songSectionName"
                    leftPadding: 6
                    rightPadding: 6
                    text: row.name
                    placeholderText: qsTr("Name of the section")
                    writesOnLeaving: true
                    Accessible.name: qsTr("Name of the section")
                    onTextEdited: {
                        const measure = row.measure;
                        root.typed(text, (doc, track, value) => doc.setSection(measure, value));
                    }
                    onEditingFinished: row.leave(false)
                    // Before `editingFinished`, which Enter gives as well.
                    Keys.onReturnPressed: row.leave(true)
                    Keys.onEnterPressed: row.leave(true)
                    Keys.onEscapePressed: {
                        root.typed("", null);
                        row.leave(true);
                    }
                }
            }
        }
    }

    LaterMenu {
        // Not `menu`, which in an item of a menu is the menu it is in.
        id: sectionMenu

        property int measure: 0
        property int last: 0

        sourceComponent: AppMenu {
            objectName: "songSectionMenu"

            AppMenuItem {
                text: qsTr("Go to the section")
                onTriggered: root.measureRequested(sectionMenu.measure)
            }
            AppMenuItem {
                text: qsTr("Rename")
                keys: "F2"
                onTriggered: root.outline.naming = sectionMenu.measure
            }
            AppMenuItem {
                text: qsTr("Repeat as a loop")
                onTriggered: root.loopRequested(sectionMenu.measure, sectionMenu.last)
            }
            AppMenuItem {
                text: qsTr("Remove the name")
                onTriggered: root.outline.document.setSection(sectionMenu.measure, "")
            }
        }
    }
}
