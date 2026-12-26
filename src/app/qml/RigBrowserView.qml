// SPDX-License-Identifier: AGPL-3.0-or-later
// The browser of rigs (ADR-0441, section 4): over the Rig tab's strip, not a
// dialog, so that the score stays in view and playback goes on. The rigs that
// come with the program, then the player's own, searched and filtered by chips;
// moving through the list hears the rig on the track, Enter or a double click
// chooses it, Escape gives the song's own back. Made only while it is open: the
// RigBrowser that lists, times and hears goes with it, and every way out leaves
// no audition behind.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import Ghostnote.App

FocusScope {
    id: root

    required property RigEditor editor
    /// The caret's track's name.
    property string trackName

    /// Opens the menu of row `row`, whose item is `item`, under `from`.
    function openRowMenu(row: int, item: Item, from: Item) {
        rowMenuLoader.active = true;
        const menu = rowMenuLoader.item;
        menu.row = row;
        menu.anchor = item;
        menu.popup(from, 0, from.height);
    }

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Choose a rig")

    Keys.onEscapePressed: session.cancel()
    Component.onCompleted: {
        searchField.forceActiveFocus();
        if (root.editor.saving)
            root.openSave();
    }

    function openSave() {
        saveLoader.active = true;
        saveLoader.item.open();
    }

    RigBrowser {
        id: session

        objectName: "rigBrowserSession"
        editor: root.editor
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.surface

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.line
        }
    }

    // The title and the doors that take a rig in or out of the player's own.
    Item {
        id: header

        x: 10
        y: 4
        width: parent.width - 20
        height: Theme.toolSmall

        PlainLabel {
            id: title

            objectName: "rigBrowserTitle"
            anchors.verticalCenter: parent.verticalCenter
            // It gives way to the doors beside it, whatever the language says.
            width: Math.max(0, doors.x - x - 8)
            text: root.trackName.length > 0 ? qsTr("Choose a rig for %1").arg(root.trackName)
                                            : qsTr("Choose a rig")
            elide: Text.ElideRight
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        Row {
            id: doors

            objectName: "rigBrowserDoors"
            anchors.right: closeButton.left
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6

            TextButton {
                objectName: "rigOpenFile"
                text: qsTr("Open rig…")
                implicitHeight: Theme.toolSmall
                onClicked: {
                    openLoader.active = true;
                    openLoader.item.open();
                }
            }
            TextButton {
                objectName: "rigSaveMine"
                text: qsTr("Save to my rigs…")
                implicitHeight: Theme.toolSmall
                enabled: session.canSave
                Accessible.description: enabled ? "" : qsTr("The track has no rig to save.")
                onClicked: root.openSave()
            }
        }
        IconButton {
            id: closeButton

            objectName: "rigBrowserClose"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            iconPath: Icons.close
            implicitWidth: Theme.toolSmall
            implicitHeight: Theme.toolSmall
            tip: qsTr("Close and give the song's rig back")
            keys: "Esc"
            Accessible.name: qsTr("Close the browser of rigs")
            onClicked: session.cancel()
        }
    }

    // The search field and the chips.
    Flow {
        id: filters

        x: 10
        y: header.y + header.height + 2
        width: parent.width - 20
        spacing: 4

        Field {
            id: searchField

            objectName: "rigSearch"
            width: 200
            implicitHeight: 26
            placeholderText: qsTr("Search rigs")
            Accessible.name: qsTr("Search rigs")
            text: session.list.searchText
            onTextEdited: session.list.searchText = text
            Keys.onDownPressed: session.step(1)
            Keys.onUpPressed: session.step(-1)
            Keys.onReturnPressed: session.choose(session.current)
            Keys.onEnterPressed: session.choose(session.current)
            Keys.onEscapePressed: session.cancel()
        }
        Repeater {
            model: session.list.styles

            delegate: Chip {
                required property var modelData

                objectName: "styleChip"
                text: modelData.title
                on: session.list.style === modelData.value
                Accessible.name: qsTr("Style %1").arg(modelData.title)
                onClicked: session.list.style = on ? "" : modelData.value
            }
        }
        Repeater {
            model: session.list.gains

            delegate: Chip {
                required property var modelData

                objectName: "gainChip"
                text: modelData.title
                on: session.list.gain === modelData.value
                Accessible.name: qsTr("Gain %1").arg(modelData.title)
                onClicked: session.list.gain = on ? "" : modelData.value
            }
        }
        Repeater {
            model: session.list.costs

            delegate: Chip {
                required property var modelData

                objectName: "costChip"
                text: modelData.title
                on: session.list.cost === modelData.value
                tip: modelData.value === "light" ? qsTr("Under 2 % of a core")
                     : modelData.value === "medium" ? qsTr("From 2 % to 5 % of a core")
                                                    : qsTr("Over 5 % of a core")
                Accessible.name: qsTr("Cost %1").arg(modelData.title)
                onClicked: session.list.cost = on ? "" : modelData.value
            }
        }
        Chip {
            objectName: "favouritesChip"
            text: qsTr("Favourites")
            on: session.list.favouritesOnly
            onClicked: session.list.favouritesOnly = !on
        }
        Chip {
            objectName: "recentChip"
            text: qsTr("Recent")
            on: session.list.recentOnly
            onClicked: session.list.recentOnly = !on
        }
    }

    // What the library or a file said, and what was saved.
    PlainLabel {
        id: problemLine

        objectName: "rigBrowserProblem"
        x: 10
        y: filters.y + filters.height + 2
        width: parent.width - 20
        height: visible ? implicitHeight : 0
        visible: session.problem.length > 0
        text: session.problem
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSmall
        color: Theme.dangerInk
        Accessible.role: Accessible.AlertMessage
        Accessible.name: session.problem
    }

    // The footer: what is heard, and Listen.
    Item {
        id: footer

        x: 10
        y: parent.height - height - 4
        width: parent.width - 20
        height: Theme.toolSmall

        TextButton {
            id: listenButton

            objectName: "rigListen"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            implicitHeight: Theme.toolSmall
            text: session.listening ? qsTr("Listening…") : qsTr("Listen")
            enabled: session.canListen
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: session.canListen ? qsTr("Play the measure under the caret and the three after it")
                          : session.playing ? qsTr("The song is playing: you hear each rig as you move")
                                            : session.current < 0 ? qsTr("Move to a rig first")
                                                                  : session.listenProblem
            Accessible.description: session.canListen ? "" : ToolTip.text
            onClicked: session.listen()
        }
        PlainLabel {
            objectName: "rigHeardLine"
            anchors.left: parent.left
            anchors.right: listenButton.left
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            text: session.heard.length > 0
                  ? qsTr("Hearing %1 on the track. Enter chooses it; Escape gives the song's rig back.")
                        .arg(session.heard)
                  : qsTr("Move through the list to hear each rig on the track.")
        }
    }

    ListView {
        id: list

        objectName: "rigList"
        x: 10
        y: problemLine.y + problemLine.height + 4
        width: parent.width - 20
        height: Math.max(0, footer.y - y - 4)
        clip: true
        model: session.list
        currentIndex: session.current
        keyNavigationEnabled: false
        highlightFollowsCurrentItem: false
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: true
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Rigs")

        ScrollBar.vertical: Scroll {}

        Keys.onUpPressed: session.step(-1)
        Keys.onDownPressed: session.step(1)
        Keys.onReturnPressed: session.choose(session.current)
        Keys.onEnterPressed: session.choose(session.current)
        Keys.onMenuPressed: {
            const item = list.currentItem;
            if (item && session.current >= 0)
                root.openRowMenu(session.current, item, item);
        }

        Connections {
            target: session

            function onCurrentChanged() {
                if (session.current >= 0)
                    list.positionViewAtIndex(session.current, ListView.Contain);
            }
        }
        // What is found shows from its first row, or where the chosen one is.
        Connections {
            target: session.list

            function onFilterChanged() {
                list.positionViewAtBeginning();
                if (session.current >= 0)
                    list.positionViewAtIndex(session.current, ListView.Contain);
            }
        }

        delegate: Item {
            id: row

            required property int index
            required property string name
            required property string tags
            required property string description
            required property string problem
            required property string costText
            required property string costClass
            required property string speech
            required property bool builtin
            required property bool favourite
            required property string style
            required property string gain

            readonly property bool current: ListView.isCurrentItem

            width: ListView.view.width
            height: Theme.toolSmall + 2
            opacity: problem.length > 0 ? 0.55 : 1.0
            Accessible.role: Accessible.ListItem
            Accessible.name: speech
            Accessible.selected: current
            Accessible.onPressAction: session.choose(index)

            Rectangle {
                anchors.fill: parent
                anchors.rightMargin: 8
                radius: Theme.radiusSmall
                color: row.current ? Theme.accentWash : area.containsMouse ? Theme.hover : "transparent"
                border.width: row.current && list.activeFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            // The list steps through the rows with the arrows, chooses with Enter
            // and opens a row's menu with the menu key: the pointer's way is the
            // click, double click and right click (ADR-0235).
            MouseArea {
                id: area

                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                hoverEnabled: true
                Accessible.ignored: true
                onClicked: mouse => {
                    session.current = row.index;
                    if (mouse.button === Qt.RightButton)
                        root.openRowMenu(row.index, row, row);
                }
                onDoubleClicked: session.choose(row.index)
            }

            // The player's rigs can be marked; the program's are not marks to keep.
            IconButton {
                id: star

                objectName: "rigFavourite"
                x: 2
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                visible: !row.builtin
                focusPolicy: Qt.NoFocus
                Accessible.ignored: true
                iconPath: Icons.star
                tip: row.favourite ? qsTr("Remove from favourites") : qsTr("Add to favourites")
                onClicked: session.toggleFavourite(row.index)

                Icon {
                    anchors.fill: parent
                    anchors.margins: (Theme.toolSmall - 16) / 2
                    visible: row.favourite
                    path: Icons.star
                    filled: true
                    color: Theme.accentInk
                    Accessible.ignored: true
                }
            }
            PlainLabel {
                id: nameLabel

                x: Theme.toolSmall + 6
                width: Math.min(220, (parent.width - x) * 0.34)
                anchors.verticalCenter: parent.verticalCenter
                text: row.name
                elide: Text.ElideRight
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
                Accessible.ignored: true
            }
            PlainLabel {
                id: tagsLabel

                x: nameLabel.x + nameLabel.width + 8
                width: Math.max(0, costLabel.x - x - 8)
                anchors.verticalCenter: parent.verticalCenter
                text: row.problem.length > 0 ? qsTr("Cannot be read: %1").arg(row.problem)
                                             : row.tags
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
                Accessible.ignored: true
            }
            PlainLabel {
                id: costLabel

                x: moreButton.x - width - 8
                width: Math.min(implicitWidth, 190)
                anchors.verticalCenter: parent.verticalCenter
                text: row.costText
                elide: Text.ElideLeft
                font.pixelSize: Theme.fontSmall
                color: row.costClass === "heavy" ? Theme.dangerInk : Theme.inkSoft
                Accessible.ignored: true
            }
            IconButton {
                id: moreButton

                objectName: "rigRowMenu"
                x: parent.width - width - 10
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                focusPolicy: Qt.NoFocus
                iconPath: Icons.more
                tip: qsTr("More for this rig")
                Accessible.ignored: true
                onClicked: {
                    session.current = row.index;
                    root.openRowMenu(row.index, row, moreButton);
                }
            }
        }

        PlainLabel {
            anchors.centerIn: parent
            visible: session.list.count === 0
            text: qsTr("No rig matches.")
            color: Theme.inkSoft
            font.pixelSize: Theme.fontBody
        }
    }

    // The menu of a row, made the first time one opens.
    Loader {
        id: rowMenuLoader

        active: false
        sourceComponent: AppMenu {
            id: menu

            /// The row it was opened for and the row's item.
            property int row: -1
            property Item anchor: null
            // No item once its rig is removed.
            readonly property var held: row >= 0 ? list.itemAtIndex(row) : null
            readonly property bool own: !!held && !held.builtin

            objectName: "rigRowMenuPopup"
            previewTitle: held?.name ?? ""
            previewDetail: held ? held.problem || [held.tags, held.costText].filter(Boolean).join(" · ") : ""
            previewIcon: Icons.rig

            AppMenuItem {
                objectName: "rigChoose"
                previewTitle: menu.previewTitle
                previewDetail: root.trackName || root.editor.rigName
                text: qsTr("Choose this rig")
                onTriggered: session.choose(menu.row)
            }
            AppMenuItem {
                objectName: "rigAddAnother"
                previewTitle: menu.previewTitle
                previewDetail: qsTr("Add as another rig")
                text: qsTr("Add as another rig")
                onTriggered: session.addAnother(menu.row)
            }
            AppMenuSeparator {
                visible: menu.own
                height: visible ? implicitHeight : 0
            }
            AppMenuItem {
                objectName: "rigToggleFavourite"
                previewTitle: menu.previewTitle
                previewDetail: text
                previewIcon: Icons.star
                visible: menu.own
                text: menu.held && menu.held.favourite ? qsTr("Remove from favourites")
                                                       : qsTr("Add to favourites")
                onTriggered: session.toggleFavourite(menu.row)
            }
            AppMenuItem {
                objectName: "rigRename"
                visible: menu.own
                text: qsTr("Rename…")
                onTriggered: renameLoader.openFor(menu.row, menu.anchor)
            }
            AppMenu {
                id: styleMenu
                previewTitle: menu.previewTitle
                previewDetail: menu.held?.tags ?? ""
                previewIcon: Icons.rig

                title: qsTr("Style")
                shown: menu.own
                enabled: menu.own

                MenuRows {
                    menu: styleMenu
                    model: session.list.styles

                    delegate: AppMenuItem {
                        required property var modelData

                        text: modelData.title
                        checkable: true
                        previewTitle: menu.previewTitle
                        previewDetail: checked ? qsTr("Remove %1").arg(text) : text
                        checked: menu.held?.style === modelData.value
                        onTriggered: session.setTags(menu.row, checked ? modelData.value : "",
                                                     menu.held ? menu.held.gain : "")
                    }
                }
            }
            AppMenu {
                id: gainMenu
                previewTitle: menu.previewTitle
                previewDetail: menu.held?.tags ?? ""
                previewIcon: Icons.rig

                title: qsTr("Gain")
                shown: menu.own
                enabled: menu.own

                MenuRows {
                    menu: gainMenu
                    model: session.list.gains

                    delegate: AppMenuItem {
                        required property var modelData

                        text: modelData.title
                        checkable: true
                        previewTitle: menu.previewTitle
                        previewDetail: checked ? qsTr("Remove %1").arg(text) : text
                        checked: menu.held?.gain === modelData.value
                        onTriggered: session.setTags(menu.row, menu.held ? menu.held.style : "",
                                                     checked ? modelData.value : "")
                    }
                }
            }
            AppMenuSeparator {
                visible: menu.own
                height: visible ? implicitHeight : 0
            }
            AppMenuItem {
                objectName: "rigRemove"
                previewTitle: menu.previewTitle
                previewDetail: text
                previewIcon: Icons.trash
                visible: menu.own
                text: qsTr("Remove from my rigs…")
                onTriggered: {
                    removeLoader.active = true;
                    removeLoader.item.row = menu.row;
                    removeLoader.item.rigName = menu.held ? menu.held.name : "";
                    removeLoader.item.open();
                }
            }
        }
    }

    // The field that renames a rig of the player's.
    Loader {
        id: renameLoader

        function openFor(row: int, anchor: Item) {
            active = true;
            item.row = row;
            item.parent = anchor;
            item.open();
        }

        active: false
        sourceComponent: Popup {
            id: rename

            property int row: -1
            property string original

            objectName: "rigRenamePopup"
            y: parent ? parent.height + 2 : 0
            padding: 6
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
            onOpened: {
                const held = list.itemAtIndex(row);
                original = held ? held.name : "";
                nameField.text = original;
                nameField.forceActiveFocus();
                nameField.selectAll();
            }

            background: Rectangle {
                radius: Theme.radiusSmall
                color: Theme.surface
                border.width: 1
                border.color: Theme.line
            }
            width: Theme.scaled(206) + leftPadding + rightPadding
            contentItem: Column {
                spacing: 6
                PreviewCard {
                    width: parent.width
                    title: nameField.text.trim() || nameField.Accessible.name
                    detail: title === rename.original ? root.editor.rigName : rename.original
                    icon: Icons.rig
                }
                Field {
                    id: nameField

                    objectName: "rigRenameField"
                    width: parent.width
                    Accessible.name: qsTr("New name of the rig")
                    onAccepted: {
                        if (session.rename(rename.row, text))
                            rename.close();
                    }
                }
            }
        }
    }

    // The confirmation that takes a rig's file away.
    Loader {
        id: removeLoader

        active: false
        sourceComponent: AppDialog {
            id: confirm

            property int row: -1
            property string rigName

            objectName: "rigRemoveDialog"
            parent: Overlay.overlay
            anchors.centerIn: parent
            // A fixed width: the buttons and the words would size each other.
            width: Theme.scaled(308) + leftPadding + rightPadding
            title: qsTr("Remove from my rigs…")
            standardButtons: Dialog.Ok | Dialog.Cancel
            onAccepted: session.removeRow(row)
            onOpened: {
                const ok = standardButton(Dialog.Ok);
                if (ok)
                    ok.text = qsTr("Remove");
            }

            contentItem: Column {
                spacing: 10
                PreviewCard {
                    width: confirm.availableWidth
                    title: confirm.rigName
                    icon: Icons.trash
                    tint: Theme.dangerInk
                }
                PlainLabel {
                    width: confirm.availableWidth
                    wrapMode: Text.Wrap
                    text: qsTr("Its file is deleted from your rigs folder. This cannot be undone.")
                    font.pixelSize: Theme.fontBody
                    color: Theme.ink
                }
            }
        }
    }

    // The file a rig is opened from; a rig from someone else is chosen, and
    // added to the list with Save.
    Loader {
        id: openLoader

        active: false
        sourceComponent: FileDialog {
            objectName: "rigOpenDialog"
            title: qsTr("Open a rig")
            fileMode: FileDialog.OpenFile
            nameFilters: [qsTr("Rig files (*.ghostrig)")]
            onAccepted: session.openFile(selectedFile.toString())
        }
    }

    // The form that saves the rig shown into the player's own.
    Loader {
        id: saveLoader

        active: false
        sourceComponent: Popup {
            id: save

            property string style
            property string gain
            /// The files that go with the rig, and their licences.
            property string carried

            objectName: "rigSavePopup"
            parent: root
            x: Math.max(0, root.width - width - 10)
            y: header.y + header.height
            padding: 12
            closePolicy: Popup.CloseOnEscape
            onOpened: {
                saveName.text = root.editor.rigName;
                save.style = "";
                save.gain = "";
                save.carried = root.editor.files.carriedText();
                saveName.forceActiveFocus();
                saveName.selectAll();
            }

            background: Rectangle {
                radius: Theme.radiusSheet
                color: Theme.surface
                border.width: 1
                border.color: Theme.line
            }
            contentItem: Column {
                spacing: 8

                PreviewCard {
                    width: Theme.scaled(288)
                    title: saveName.text.trim() || qsTr("Name of the rig")
                    detail: [session.list.styles.find(row => row.value === save.style)?.title,
                             session.list.gains.find(row => row.value === save.gain)?.title]
                            .filter(Boolean).join(" · ") || qsTr("Save to my rigs")
                    icon: Icons.save
                }
                Field {
                    id: saveName

                    objectName: "rigSaveName"
                    width: Theme.scaled(222)
                    placeholderText: qsTr("Name")
                    Accessible.name: qsTr("Name of the rig")
                    onAccepted: saveButton.clicked()
                }
                Row {
                    spacing: 8

                    PopupComboBox {
                        popupWidthLimit: Theme.scaled(140)
                        Accessible.name: qsTr("Style")
                        model: [qsTr("Style")].concat(session.list.styles.map(row => row.title))
                        currentIndex: save.style ? session.list.styles.findIndex(row => row.value === save.style) + 1 : 0
                        onActivated: index => save.style = index ? session.list.styles[index - 1].value : ""
                    }
                    PopupComboBox {
                        popupWidthLimit: Theme.scaled(140)
                        Accessible.name: qsTr("Gain")
                        model: [qsTr("Gain")].concat(session.list.gains.map(row => row.title))
                        currentIndex: save.gain ? session.list.gains.findIndex(row => row.value === save.gain) + 1 : 0
                        onActivated: index => save.gain = index ? session.list.gains[index - 1].value : ""
                    }
                }
                PlainLabel {
                    objectName: "rigSaveFiles"
                    visible: save.carried.length > 0
                    width: Theme.scaled(288)
                    wrapMode: Text.WordWrap
                    text: save.carried
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                }
                Row {
                    spacing: 8
                    layoutDirection: Qt.RightToLeft
                    width: Theme.scaled(288)

                    TextButton {
                        id: saveButton

                        objectName: "rigSaveGo"
                        kind: "main"
                        text: qsTr("Save")
                        onClicked: {
                            if (session.saveShown(saveName.text, save.style, save.gain).length > 0)
                                save.close();
                        }
                    }
                    TextButton {
                        text: qsTr("Cancel")
                        onClicked: save.close()
                    }
                }
            }
        }
    }
}
