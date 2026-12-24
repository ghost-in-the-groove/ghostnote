// SPDX-License-Identifier: AGPL-3.0-or-later
// A row of Settings (ADR-0490): the option's name, a way back when it is not as
// it was at first, and its control. Tiles go under the name, across the row.
// Pointing at it or reaching it with the keyboard shows it on the stage.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

FocusScope {
    id: root

    required property var entry
    required property PreferenceValues values
    /// Shown on the stage now.
    property bool current: false
    property bool tight: false
    /// What the search found: the `title` with the words marked, the `words`, and
    /// the `choice` they named, or null; null when nothing is looked for.
    property var hit: null

    readonly property string prefId: entry.prefId
    readonly property real em: Theme.fontBody
    readonly property bool wide: (entry.kind === "tiles" && !entry.symbol) || entry.kind === "mark"
    readonly property var symbol: entry.symbol ? values.symbolsByName[entry.symbol] : null
    readonly property real edge: 0.7 * em
    readonly property real indent: entry.symbol ? 2 * em : edge
    readonly property bool resettable: values.changed(prefId)
    readonly property var choice: hit?.choice ?? null

    /// The pointer or the keyboard is on the option, or on a value of it not
    /// chosen; by the keyboard it is shown at once.
    signal pointed(var value, bool byKeyboard)
    signal used
    signal restored
    signal acted
    signal stepped(int delta)
    signal colourRequested(Item from)
    /// A mark asks for a colour of the reader's own.
    signal otherRequested(color from)

    // The buttons that do these go away as they are done: not in their handlers.
    function restore() {
        values.reset(prefId);
        used();
        takeFocus();
        restored();
    }

    function use() {
        values.write(prefId, choice.value);
        used();
    }

    function takeFocus(): bool {
        if (control.takeFocus())
            return true;
        name.forceActiveFocus(Qt.TabFocusReason);
        return true;
    }

    objectName: "prefRow-" + prefId
    implicitHeight: wide ? label.height + control.implicitHeight + (tight ? 1.2 : 1.7) * em
                         : Math.max((tight ? 2.45 : 3.1) * em, side.height + (tight ? 0.2 : 0.7) * em)
    Accessible.role: Accessible.Grouping
    Accessible.name: entry.title
    onActiveFocusChanged: {
        if (activeFocus)
            root.pointed(undefined, true);
    }
    Keys.onUpPressed: stepped(-1)
    Keys.onDownPressed: stepped(1)

    HoverHandler {
        id: hover

        onHoveredChanged: {
            if (hovered)
                root.pointed(undefined, false);
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusCard
        visible: root.current
        color: Qt.alpha(Theme.accentInk, 0.08)
    }

    Row {
        id: label

        x: root.indent
        y: root.wide ? (root.tight ? 0.35 : 0.6) * root.em : (parent.height - height) / 2
        height: Math.max(name.implicitHeight, 1.75 * root.em)
        spacing: 0.5 * root.em

        AbstractButton {
            id: name

            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: Math.min(words.implicitWidth, root.width - root.indent - root.edge
                                    - (root.resettable ? 2.4 * root.em : 0) - (root.wide ? 0 : side.width + root.em))
            implicitHeight: words.implicitHeight
            focusPolicy: Qt.NoFocus
            Accessible.ignored: true
            onClicked: root.pointed(undefined, true)
            contentItem: PlainLabel {
                id: words

                text: root.hit ? root.hit.title : root.entry.title
                textFormat: root.hit ? Text.RichText : Text.PlainText
                elide: root.hit ? Text.ElideNone : Text.ElideRight
                clip: true
                font.pixelSize: Theme.fontBody
                color: Theme.ink
            }
        }
        Loader {
            anchors.verticalCenter: parent.verticalCenter
            active: root.resettable
            visible: active
            sourceComponent: IconButton {
                objectName: "prefReset-" + root.prefId
                implicitWidth: 1.75 * root.em
                implicitHeight: 1.75 * root.em
                padding: 0.25 * root.em
                iconPath: Icons.undo
                tip: root.entry.symbol ? qsTr("Back to its default")
                                       : qsTr("Back to “%1”").arg(root.values.label(root.entry, root.values.standard(root.prefId)))
                Accessible.name: qsTr("Reset %1").arg(root.entry.title)
                onClicked: root.restore()
            }
        }
    }

    Row {
        id: side

        // Under the name when it fills the row, at the right of it otherwise.
        x: root.wide ? root.indent : root.width - width - root.edge
        y: root.wide ? label.y + label.height + 0.5 * root.em : (parent.height - height) / 2
        spacing: 0.6 * root.em

        Loader {
            anchors.verticalCenter: parent.verticalCenter
            active: root.choice !== null && !["segments", "tiles"].includes(root.entry.kind)
                    && root.values.read(root.prefId) !== root.choice.value
            visible: active
            sourceComponent: TextButton {
                objectName: "prefUse-" + root.prefId
                text: qsTr("Use %1").arg(root.choice?.name ?? "")
                onClicked: root.use()
            }
        }
        Loader {
            id: tone

            anchors.verticalCenter: parent.verticalCenter
            active: root.symbol !== null
            visible: active
            sourceComponent: AbstractButton {
                id: toneButton

                objectName: "prefTone-" + (root.entry.symbol ?? "")
                implicitWidth: 1.9 * root.em
                implicitHeight: 1.9 * root.em
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                Accessible.role: Accessible.ButtonMenu
                Accessible.name: qsTr("Colour of %1").arg(root.entry.title)
                onClicked: root.colourRequested(toneButton)
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: Accessible.name

                HoverHandler { cursorShape: Qt.PointingHandCursor }

                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: Theme.page
                    border.width: toneButton.visualFocus ? 2 : 1
                    border.color: toneButton.visualFocus ? Theme.accentInk : toneButton.hovered ? Theme.faint : Theme.line
                }
                contentItem: Item {
                    Rectangle {
                        anchors.centerIn: parent
                        width: 0.95 * root.em
                        height: width
                        radius: width / 2
                        color: root.values.symbols.shown(root.symbol?.colour ?? "notes", Theme.page, Theme.pageInk)
                    }
                }
            }
        }
        PreferenceControl {
            id: control

            anchors.verticalCenter: root.wide ? undefined : parent.verticalCenter
            width: root.wide ? root.width - root.indent - root.edge : implicitWidth
            entry: root.entry
            values: root.values
            words: root.hit?.words ?? []
            room: root.width - root.indent - root.edge - (root.wide ? 0 : 10 * root.em)
                  - (tone.visible ? tone.width + parent.spacing : 0)
            onTried: value => {
                if (value !== undefined)
                    root.pointed(value, false);
                else if (hover.hovered)
                    root.pointed(undefined, false);
            }
            onUsed: root.used()
            onActed: root.acted()
            onStepped: delta => root.stepped(delta)
            onColourRequested: from => root.otherRequested(from)
        }
    }
}
