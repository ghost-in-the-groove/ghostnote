// SPDX-License-Identifier: AGPL-3.0-or-later
// What the song is (ADR-0499): its name and artist on a card, its credits, what
// it starts with, its sections and its length, and its notes. A part that is
// folded says in one line what is in it.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Templates as T
import Ghostnote.App

Flickable {
    id: root

    required property ScoreDocument document
    readonly property var credits: document.credits

    /// Something is being typed: `write` puts it in the song once it is left
    /// (SongPane::remember); null, it was given up.
    signal typed(string text, var write)
    signal finished
    signal measureRequested(int measure)
    signal sectionRequested(int first, int last)
    signal loopRequested(int first, int last)

    /// A line of the credits, by its place in ghostnote::core::Credit.
    function credit(line: int): string {
        return credits[line] ?? "";
    }
    /// "m:ss" for a number of seconds.
    function clock(seconds: real): string {
        const whole = Math.max(0, Math.floor(seconds));
        return Math.floor(whole / 60) + ":" + String(whole % 60).padStart(2, "0");
    }
    /// Notes are shown when there are some; the player folds them after.
    function openNotes() {
        notesPart.open = credit(8).length > 0;
    }

    contentWidth: width
    contentHeight: fields.height + fields.y + 16
    boundsBehavior: Flickable.StopAtBounds
    clip: true
    onDocumentChanged: openNotes()
    Component.onCompleted: openNotes()

    ScrollBar.vertical: Scroll {}

    Connections {
        target: root.document

        function onSongReplaced() {
            root.openNotes();
        }
    }

    SongOutlineModel {
        id: outline
        document: root.document
    }

    // The name of a part, over a line that sets it off from the one before. One
    // that folds hides what is under it, and says it at the right.
    component Heading: Item {
        id: heading

        property string text
        property string summary
        /// The summary says that there is nothing.
        property bool blank: false
        property bool folds: true
        property bool open: true
        property bool divided: true
        default property alias tools: tools.data

        width: parent?.width ?? 0
        height: Theme.scaled(divided ? 48 : 38)

        Rectangle {
            y: 10
            width: parent.width
            height: 1
            visible: heading.divided
            color: Theme.line
        }
        AbstractButton {
            id: fold

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 1
            height: Theme.scaled(28)
            enabled: heading.folds
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            Accessible.role: heading.folds ? Accessible.Button : Accessible.Heading
            Accessible.name: heading.summary ? heading.text + ", " + heading.summary : heading.text
            onClicked: heading.open = !heading.open

            background: Rectangle {
                radius: 4
                color: "transparent"
                border.width: fold.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            contentItem: Item {
                PlainLabel {
                    id: title

                    anchors.verticalCenter: parent.verticalCenter
                    text: heading.text
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: fold.hovered ? Theme.ink : Theme.inkSoft
                }
                PlainLabel {
                    anchors.left: title.right
                    anchors.leftMargin: 10
                    anchors.right: chevron.left
                    anchors.rightMargin: 10 + (tools.width > 0 ? tools.width : 0)
                    anchors.verticalCenter: parent.verticalCenter
                    text: heading.summary
                    font.pixelSize: Theme.fontSmall
                    color: heading.blank ? Theme.inkSoft : Theme.ink
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideRight
                }
                Icon {
                    id: chevron

                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14
                    height: 14
                    visible: heading.folds
                    path: heading.open ? Icons.chevronDown : Icons.chevronRight
                    color: Theme.inkSoft
                }
            }
        }
        // Over the heading's button, before its chevron.
        Row {
            id: tools

            anchors.right: parent.right
            anchors.rightMargin: 20
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 1
        }
    }

    // One of the two lines of the card with the song's name.
    component NameField: StoredField {
        id: nameField

        property color tint: Theme.ink
        /// Longer than its room: at rest it shows its start, elided.
        readonly property bool cut: !activeFocus && contentWidth > whole.width

        leftPadding: 11
        rightPadding: 11
        autoScroll: activeFocus
        color: cut ? "transparent" : tint
        onEditingFinished: root.finished()

        PlainLabel {
            id: whole

            x: nameField.leftPadding
            y: nameField.topPadding
            width: nameField.width - nameField.leftPadding - nameField.rightPadding
            height: nameField.height - nameField.topPadding - nameField.bottomPadding
            visible: nameField.cut
            text: nameField.text
            font: nameField.font
            color: nameField.tint
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            Accessible.ignored: true
        }

        background: Rectangle {
            radius: Theme.radiusCard - 1
            color: nameField.hovered && !nameField.activeFocus ? Theme.hover : "transparent"
            border.width: nameField.activeFocus ? 2 : 0
            border.color: Theme.accentInk
        }
    }

    component Caption: PlainLabel {
        width: parent?.width ?? 0
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        elide: Text.ElideRight
    }

    // A name and what it is the name of.
    component Named: RowLayout {
        id: named

        property string text

        width: parent?.width ?? 0
        spacing: 8

        PlainLabel {
            Layout.preferredWidth: Theme.scaled(92)
            text: named.text
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            elide: Text.ElideRight
        }
    }

    component CreditField: Named {
        id: credit

        required property int line

        StoredField {
            Layout.fillWidth: true
            stored: root.credit(credit.line)
            Accessible.name: credit.text
            onTextEdited: root.typed(text, (doc, track, value) => doc.setCredit(credit.line, value))
            onEditingFinished: root.finished()
        }
    }

    Column {
        id: fields

        x: 14
        y: 12
        width: Math.max(0, root.width - 28)

        Rectangle {
            width: parent.width
            height: title.height + artist.height + 2
            radius: Theme.radiusCard
            color: Theme.surface
            border.color: Theme.line

            NameField {
                id: title

                objectName: "songTitle"
                x: 1
                y: 1
                width: parent.width - 2
                height: Theme.scaled(36)
                topPadding: 3
                font.pixelSize: Theme.scaled(17)
                // Empty, it says so in a lighter hand.
                font.weight: length > 0 ? Font.DemiBold : Font.Normal
                stored: root.document.songTitle
                placeholderText: qsTr("Untitled")
                Accessible.name: qsTr("Title")
                onTextEdited: root.typed(text, (doc, track, value) => doc.setSongTitle(value))
            }
            NameField {
                id: artist

                objectName: "songArtist"
                x: 1
                y: title.height + 1
                width: parent.width - 2
                height: Theme.scaled(28)
                bottomPadding: 4
                tint: activeFocus ? Theme.ink : Theme.inkSoft
                stored: root.document.artist
                placeholderText: qsTr("Artist")
                Accessible.name: qsTr("Artist")
                onTextEdited: root.typed(text, (doc, track, value) => doc.setArtist(value))
            }
        }

        Heading {
            id: creditsPart

            readonly property string filled: [
                root.credit(1),
                root.credit(4) && qsTr("Words by %1").arg(root.credit(4)),
                root.credit(5) && qsTr("Music by %1").arg(root.credit(5)),
                root.credit(3),
                root.credit(7) && qsTr("Transcribed by %1").arg(root.credit(7)),
                root.credit(6)
            ].filter(line => line.length > 0).join(" · ")

            objectName: "songCredits"
            divided: false
            open: false
            text: qsTr("Credits")
            blank: filled.length === 0
            summary: open ? "" : filled || qsTr("Not filled in")
        }

        // The lines of the credits (ADR-0059), those the score shows apart.
        Column {
            width: parent.width
            spacing: 6
            visible: creditsPart.open

            Caption { text: qsTr("Shown in the score") }
            CreditField { line: 1; text: qsTr("Subtitle") }
            CreditField { line: 4; text: qsTr("Words by") }
            CreditField { line: 5; text: qsTr("Music by") }
            CreditField { line: 6; text: qsTr("Copyright") }
            Caption { topPadding: 2; text: qsTr("Only kept in the file") }
            CreditField { line: 3; text: qsTr("Album") }
            CreditField { line: 7; text: qsTr("Transcribed by") }
        }

        Heading {
            text: qsTr("Initial values")
            folds: false
        }
        SongStart {
            objectName: "songStart"
            width: parent.width
            document: root.document
            outline: outline
        }

        Heading {
            id: structurePart

            readonly property string measures: qsTr("%n measure(s)", "", root.document.measureCount)
            readonly property string length: root.clock(root.document.duration)

            objectName: "songStructure"
            text: qsTr("Structure")
            summary: open ? length
                          : [outline.sections > 0 ? qsTr("%n section(s)", "", outline.sections) : "", measures, length]
                                .filter(part => part.length > 0).join(" · ")

            Item {
                width: visible ? Theme.toolSmall : 0
                height: Theme.toolSmall
                visible: structurePart.open && outline.sections > 0

                IconButton {
                    objectName: "songAddSection"
                    anchors.fill: parent
                    padding: 6
                    enabled: !outline.startsHere && outline.naming < 0
                    opacity: enabled ? 1.0 : 0.35
                    iconPath: Icons.plus
                    tip: qsTr("Name a section from measure %1").arg(root.document.caretMeasure + 1)
                    onClicked: sections.nameHere()
                }
                HoverHandler { id: addHover }
                ToolTip.visible: addHover.hovered && outline.startsHere
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("A section starts here already")
            }
        }
        SongOutline {
            id: sections

            width: parent.width
            visible: structurePart.open && outline.count > 0
            outline: outline
            view: root
            offset: fields.y + y
            onMeasureRequested: measure => root.measureRequested(measure)
            onSectionRequested: (first, last) => root.sectionRequested(first, last)
            onLoopRequested: (first, last) => root.loopRequested(first, last)
            onTyped: (text, write) => root.typed(text, write)
            onFinished: root.finished()
        }
        Column {
            width: parent.width
            topPadding: 2
            bottomPadding: 6
            spacing: 8
            visible: structurePart.open && outline.sections === 0

            PlainLabel {
                width: parent.width
                text: qsTr("Name the parts (intro, verse, solo…) to see them here and go from one to another.")
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
                wrapMode: Text.Wrap
            }
            TextButton {
                objectName: "songFirstSection"
                text: qsTr("Name from measure %1").arg(root.document.caretMeasure + 1)
                onClicked: sections.nameHere()
            }
        }
        Item {
            width: 1
            height: 6
            visible: structurePart.open
        }
        Named {
            visible: structurePart.open
            text: qsTr("Measures")

            Stepper {
                objectName: "songMeasures"
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.tool
                Accessible.name: qsTr("Measures")
                from: 1
                to: 9999
                value: root.document.measureCount
                onValueModified: root.document.setMeasureCount(value)
            }
        }

        Heading {
            id: notesPart

            objectName: "songNotesPart"
            text: qsTr("Notes")
            blank: root.credit(8).length === 0
            summary: open ? "" : root.credit(8).split("\n")[0] || qsTr("No notes")
        }
        T.TextArea {
            id: notes

            /// As a Field's.
            readonly property bool writesOnLeaving: true

            objectName: "songNotes"
            width: parent.width
            visible: notesPart.open
            height: Math.max(Theme.scaled(64), contentHeight + 16)
            padding: 8
            leftPadding: 9
            rightPadding: 9
            placeholderText: qsTr("Fingerings, doubts, what is left to check")
            text: root.credit(8)
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.Wrap
            selectByMouse: true
            hoverEnabled: true
            font.pixelSize: Theme.fontBody
            color: Theme.ink
            selectionColor: Qt.alpha(Theme.accent, 0.4)
            selectedTextColor: Theme.ink
            placeholderTextColor: Theme.inkSoft
            Accessible.name: qsTr("Notes")
            // As a StoredField does.
            Keys.onEscapePressed: event => {
                text = Qt.binding(() => root.credit(8));
                event.accepted = false;
            }
            onTextEdited: root.typed(text, (doc, track, value) => doc.setCredit(8, value))
            onEditingFinished: root.finished()

            Text {
                x: notes.leftPadding
                y: notes.topPadding
                width: notes.availableWidth
                visible: notes.length === 0 && notes.preeditText.length === 0
                text: notes.placeholderText
                font: notes.font
                color: notes.placeholderTextColor
                wrapMode: Text.Wrap
            }

            background: Rectangle {
                radius: Theme.radiusSmall
                color: Theme.surface
                border.width: notes.activeFocus ? 2 : 1
                border.color: notes.activeFocus ? Theme.accentInk : notes.hovered ? Theme.faint : Theme.line
            }
        }
    }
}
