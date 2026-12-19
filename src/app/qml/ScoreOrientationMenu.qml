// SPDX-License-Identifier: AGPL-3.0-or-later
// Score orientation menu beside view and zoom in the status bar (UX-09):
// chooses vertical or horizontal reading direction, distinguishes scrolling
// direction from page/continuous view and portrait/landscape paper, and offers
// a direct route to paper and layout settings.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AbstractButton {
    id: root

    /// Reading / scrolling direction on screen: "vertical" or "horizontal".
    property string readingDirection: "vertical"
    /// True when the score uses continuous scroll instead of discrete pages.
    property bool continuous: false
    /// True when the song's paper is wider than it is tall (landscape).
    property bool paperLandscape: false

    readonly property bool isHorizontal: readingDirection === "horizontal"
    readonly property string directionLabel: isHorizontal ? qsTr("Horizontal") : qsTr("Vertical")
    readonly property string viewLabel: continuous ? qsTr("Continuous view") : qsTr("Page view")
    readonly property string paperLabel: paperLandscape ? qsTr("Landscape") : qsTr("Portrait")
    readonly property bool menuOpen: menuPopup.visible

    /// Emitted when the player picks "vertical" or "horizontal".
    signal readingDirectionChosen(string direction)
    /// Emitted when the player picks page (false) or continuous (true) view.
    signal continuousChosen(bool continuous)
    /// Emitted when the player activates "Paper & layout settings…".
    signal layoutSettingsRequested

    function openMenu() {
        menuPopup.restoreButtonFocusOnClose = root.activeFocus;
        menuPopup.open();
    }

    function closeMenu() {
        menuPopup.close();
    }

    function toggleMenu() {
        if (menuPopup.visible)
            menuPopup.close();
        else
            openMenu();
    }

    function chooseReadingDirection(direction: string) {
        const normalized = direction === "horizontal" ? "horizontal" : "vertical";
        if (readingDirection !== normalized)
            readingDirection = normalized;
        readingDirectionChosen(normalized);
    }

    function chooseContinuous(value: bool) {
        if (continuous !== value)
            continuous = value;
        continuousChosen(value);
    }

    function requestLayoutSettings() {
        menuPopup.restoreButtonFocusOnClose = false;
        menuPopup.close();
        layoutSettingsRequested();
    }

    objectName: "scoreOrientationButton"
    implicitHeight: 24
    implicitWidth: Math.ceil(buttonRow.implicitWidth) + 14
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Score orientation: %1, %2, %3 paper")
                         .arg(directionLabel)
                         .arg(viewLabel)
                         .arg(paperLabel)
    Accessible.description: qsTr("Change reading direction, page or continuous view, and open paper settings")
    Accessible.expandable: true
    Accessible.expanded: menuPopup.visible
    ToolTip.visible: hovered && !menuPopup.visible
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: qsTr("Score orientation: %1 · %2 · %3 paper")
                      .arg(directionLabel)
                      .arg(viewLabel)
                      .arg(paperLabel)
    onClicked: toggleMenu()
    Keys.onReturnPressed: event => {
        event.accepted = true;
        toggleMenu();
    }
    Keys.onEnterPressed: event => {
        event.accepted = true;
        toggleMenu();
    }
    onVisibleChanged: {
        if (!visible)
            menuPopup.close();
    }

    HoverHandler {
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    // Miniature page sheet with two subtle staff lines.
    component MiniSheet: Rectangle {
        id: sheet

        property color sheetFill: Theme.page
        property color sheetBorder: Theme.inkSoft
        property color staffInk: Qt.alpha(Theme.pageInk, 0.35)
        property bool compact: false

        color: sheetFill
        border.width: 1
        border.color: sheetBorder
        radius: 1.5

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: sheet.compact ? 1.5 : 3
            y: Math.round(parent.height * 0.34)
            height: 1
            color: sheet.staffInk
            visible: parent.height >= 6 && parent.width >= 6
        }
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: sheet.compact ? 1.5 : 3
            y: Math.round(parent.height * 0.64)
            height: 1
            color: sheet.staffInk
            visible: parent.height >= 8 && parent.width >= 6
        }
    }

    // Miniature page arrangement diagram drawn with crisp vector rectangles.
    // Supports: "vertical", "horizontal", "page", "continuous", "portrait", "landscape".
    component ArrangementGlyph: Item {
        id: glyph

        property string mode: "vertical"
        property bool horizontalLayout: false
        property bool activeAccent: false
        property bool compact: false

        readonly property color sheetFill: Theme.page
        readonly property color sheetBorder: activeAccent ? Theme.accentInk : Theme.inkSoft
        readonly property color staffInk: Qt.alpha(Theme.pageInk, 0.35)
        readonly property color arrowInk: activeAccent ? Theme.accentInk : Theme.inkSoft

        // 1. Vertical reading: pages stacked top-to-bottom + vertical scroll indicator.
        Item {
            anchors.fill: parent
            visible: glyph.mode === "vertical"

            MiniSheet {
                x: glyph.compact ? 2 : 5
                y: glyph.compact ? 1 : 2
                width: Math.max(6, Math.round(parent.width * (glyph.compact ? 0.56 : 0.44)))
                height: Math.max(4, Math.floor((parent.height - (glyph.compact ? 4 : 6)) / 2))
                sheetFill: glyph.sheetFill
                sheetBorder: glyph.sheetBorder
                staffInk: glyph.staffInk
                compact: glyph.compact
            }
            MiniSheet {
                x: glyph.compact ? 2 : 5
                y: parent.height - height - (glyph.compact ? 1 : 2)
                width: Math.max(6, Math.round(parent.width * (glyph.compact ? 0.56 : 0.44)))
                height: Math.max(4, Math.floor((parent.height - (glyph.compact ? 4 : 6)) / 2))
                sheetFill: glyph.sheetFill
                sheetBorder: glyph.sheetBorder
                staffInk: glyph.staffInk
                compact: glyph.compact
            }
            // Vertical scroll guide bar at the right.
            Rectangle {
                x: parent.width - (glyph.compact ? 4 : 8)
                y: glyph.compact ? 2 : 4
                width: glyph.compact ? 1.5 : 2
                height: parent.height - (glyph.compact ? 4 : 8)
                radius: 1
                color: glyph.arrowInk
            }
            Rectangle {
                visible: !glyph.compact
                x: parent.width - 10
                y: parent.height - 7
                width: 6
                height: 2
                radius: 1
                color: glyph.arrowInk
            }
        }

        // 2. Horizontal reading: pages side-by-side left-to-right + horizontal scroll indicator.
        Item {
            anchors.fill: parent
            visible: glyph.mode === "horizontal"

            MiniSheet {
                x: glyph.compact ? 1 : 2
                y: glyph.compact ? 1 : 2
                width: Math.max(5, Math.floor((parent.width - (glyph.compact ? 4 : 7)) / 2))
                height: Math.max(5, parent.height - (glyph.compact ? 5 : 9))
                sheetFill: glyph.sheetFill
                sheetBorder: glyph.sheetBorder
                staffInk: glyph.staffInk
                compact: glyph.compact
            }
            MiniSheet {
                x: parent.width - width - (glyph.compact ? 1 : 2)
                y: glyph.compact ? 1 : 2
                width: Math.max(5, Math.floor((parent.width - (glyph.compact ? 4 : 7)) / 2))
                height: Math.max(5, parent.height - (glyph.compact ? 5 : 9))
                sheetFill: glyph.sheetFill
                sheetBorder: glyph.sheetBorder
                staffInk: glyph.staffInk
                compact: glyph.compact
            }
            // Horizontal scroll guide bar along the bottom.
            Rectangle {
                x: glyph.compact ? 2 : 4
                y: parent.height - (glyph.compact ? 2.5 : 5)
                width: parent.width - (glyph.compact ? 4 : 8)
                height: glyph.compact ? 1.5 : 2
                radius: 1
                color: glyph.arrowInk
            }
            Rectangle {
                visible: !glyph.compact
                x: parent.width - 7
                y: parent.height - 7
                width: 2
                height: 6
                radius: 1
                color: glyph.arrowInk
            }
        }

        // 3. Page view: two discrete separated pages.
        Item {
            anchors.fill: parent
            visible: glyph.mode === "page"

            MiniSheet {
                x: glyph.horizontalLayout ? 2 : Math.round((parent.width - width) / 2)
                y: glyph.horizontalLayout ? Math.round((parent.height - height) / 2) : 2
                width: glyph.horizontalLayout ? Math.floor((parent.width - 7) / 2) : Math.round(parent.width * 0.56)
                height: glyph.horizontalLayout ? Math.round(parent.height * 0.72) : Math.floor((parent.height - 6) / 2)
                sheetFill: glyph.sheetFill
                sheetBorder: glyph.sheetBorder
                staffInk: glyph.staffInk
                compact: glyph.compact
            }
            MiniSheet {
                x: glyph.horizontalLayout ? parent.width - width - 2 : Math.round((parent.width - width) / 2)
                y: glyph.horizontalLayout ? Math.round((parent.height - height) / 2) : parent.height - height - 2
                width: glyph.horizontalLayout ? Math.floor((parent.width - 7) / 2) : Math.round(parent.width * 0.56)
                height: glyph.horizontalLayout ? Math.round(parent.height * 0.72) : Math.floor((parent.height - 6) / 2)
                sheetFill: glyph.sheetFill
                sheetBorder: glyph.sheetBorder
                staffInk: glyph.staffInk
                compact: glyph.compact
            }
        }

        // 4. Continuous view: one unbroken strip without page break gaps.
        Item {
            anchors.fill: parent
            visible: glyph.mode === "continuous"

            Rectangle {
                anchors.centerIn: parent
                width: glyph.horizontalLayout ? Math.max(12, parent.width - 4) : Math.round(parent.width * 0.54)
                height: glyph.horizontalLayout ? Math.round(parent.height * 0.62) : Math.max(10, parent.height - 4)
                radius: 1.5
                color: glyph.sheetFill
                border.width: 1
                border.color: glyph.sheetBorder

                Repeater {
                    model: 3

                    delegate: Rectangle {
                        required property int index

                        x: glyph.horizontalLayout ? Math.round((parent.width - 4) * (index + 0.5) / 3) : 3
                        y: glyph.horizontalLayout ? 3 : Math.round((parent.height - 2) * (index + 1) / 4)
                        width: glyph.horizontalLayout ? 1 : Math.max(4, parent.width - 6)
                        height: glyph.horizontalLayout ? Math.max(4, parent.height - 6) : 1
                        color: glyph.staffInk
                    }
                }
            }
        }

        // 5. Paper portrait: upright sheet (height > width).
        Item {
            anchors.fill: parent
            visible: glyph.mode === "portrait"

            MiniSheet {
                anchors.centerIn: parent
                width: Math.max(8, Math.round(parent.height * 0.62))
                height: Math.max(10, parent.height - 4)
                sheetFill: glyph.sheetFill
                sheetBorder: glyph.sheetBorder
                staffInk: glyph.staffInk
                compact: glyph.compact
            }
        }

        // 6. Paper landscape: wide sheet (width > height).
        Item {
            anchors.fill: parent
            visible: glyph.mode === "landscape"

            MiniSheet {
                anchors.centerIn: parent
                width: Math.max(12, parent.width - 6)
                height: Math.max(8, Math.round((parent.width - 6) * 0.64))
                sheetFill: glyph.sheetFill
                sheetBorder: glyph.sheetBorder
                staffInk: glyph.staffInk
                compact: glyph.compact
            }
        }
    }

    component MenuChoiceRow: AbstractButton {
        id: choice

        required property string title
        required property string subtitle
        required property string glyphMode
        property bool horizontalGlyph: false
        property bool activeChoice: false
        property string checkObjectName: ""

        Layout.fillWidth: true
        implicitHeight: Math.max(Theme.scaled(42), choiceRow.implicitHeight + 12)
        checkable: true
        checked: activeChoice
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.RadioButton
        Accessible.checked: activeChoice
        Keys.onReturnPressed: event => {
            event.accepted = true;
            choice.clicked();
        }
        Keys.onEnterPressed: event => {
            event.accepted = true;
            choice.clicked();
        }

        HoverHandler {
            cursorShape: choice.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        background: Rectangle {
            radius: Theme.radiusSmall
            color: choice.activeChoice
                   ? Theme.accentWash
                   : choice.down
                     ? Theme.pressed
                     : choice.hovered ? Theme.hover : "transparent"
            border.width: choice.visualFocus ? 2 : (choice.activeChoice ? 1 : 0)
            border.color: choice.visualFocus
                          ? Theme.accentInk
                          : choice.activeChoice ? Qt.alpha(Theme.accentInk, 0.45) : "transparent"
        }

        contentItem: RowLayout {
            id: choiceRow

            spacing: 10

            ArrangementGlyph {
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: Theme.scaled(34)
                implicitHeight: Theme.scaled(26)
                mode: choice.glyphMode
                horizontalLayout: choice.horizontalGlyph
                activeAccent: choice.activeChoice
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                spacing: 1

                PlainLabel {
                    Layout.fillWidth: true
                    text: choice.title
                    font.pixelSize: Theme.fontBody
                    font.weight: choice.activeChoice ? Font.DemiBold : Font.Normal
                    color: choice.activeChoice ? Theme.accentInk : Theme.ink
                    elide: Text.ElideRight
                }
                PlainLabel {
                    Layout.fillWidth: true
                    text: choice.subtitle
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    wrapMode: Text.WordWrap
                }
            }

            Item {
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: 16
                implicitHeight: 16

                Icon {
                    objectName: choice.checkObjectName
                    anchors.fill: parent
                    visible: choice.activeChoice
                    path: Icons.check
                    lineWidth: 2.2
                    color: Theme.accentInk
                }
            }
        }
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: menuPopup.visible
               ? Theme.accentWash
               : root.down
                 ? Theme.pressed
                 : root.hovered ? Theme.pressed : Theme.hover
        border.width: root.visualFocus ? 2 : (menuPopup.visible ? 1 : 0)
        border.color: root.visualFocus || menuPopup.visible ? Theme.accentInk : "transparent"
    }

    contentItem: Item {
        implicitWidth: buttonRow.implicitWidth

        Row {
            id: buttonRow

            anchors.centerIn: parent
            spacing: 5

            ArrangementGlyph {
                objectName: "scoreOrientationButtonGlyph"
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(18)
                height: Theme.scaled(14)
                compact: true
                mode: root.isHorizontal ? "horizontal" : "vertical"
                activeAccent: menuPopup.visible
            }
            PlainLabel {
                objectName: "scoreOrientationButtonLabel"
                anchors.verticalCenter: parent.verticalCenter
                text: root.directionLabel
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: menuPopup.visible ? Theme.accentInk : Theme.ink
            }
            Icon {
                objectName: "scoreViewModeGlyph"
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(18)
                height: width
                path: root.continuous ? Icons.continuousView : Icons.pageView
                color: menuPopup.visible ? Theme.accentInk : Theme.ink
            }
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                width: 12
                height: 12
                path: menuPopup.visible ? Icons.chevronDown : Icons.chevronUp
                color: menuPopup.visible ? Theme.accentInk : Theme.inkSoft
            }
        }
    }

    Popup {
        id: menuPopup

        property bool restoreButtonFocusOnClose: false

        objectName: "scoreOrientationMenu"
        x: root.width - width
        y: root.mapToItem(null, 0, 0).y > height + 12 ? -height - 6 : root.height + 6
        width: Theme.scaled(312)
        padding: 10
        margins: 4
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        onOpened: {
            if (restoreButtonFocusOnClose) {
                if (root.isHorizontal)
                    horizontalDirectionOption.forceActiveFocus(Qt.TabFocusReason);
                else
                    verticalDirectionOption.forceActiveFocus(Qt.TabFocusReason);
            }
        }
        onClosed: {
            if (restoreButtonFocusOnClose) {
                restoreButtonFocusOnClose = false;
                root.forceActiveFocus(Qt.TabFocusReason);
            }
        }

        enter: Transition {
            NumberAnimation {
                property: "opacity"
                from: 0
                to: 1
                duration: Theme.quick
            }
        }
        exit: Transition {
            NumberAnimation {
                property: "opacity"
                to: 0
                duration: 80
            }
        }

        background: Rectangle {
            radius: Theme.radiusSheet
            color: Theme.surface
            border.color: Theme.line

            Elevation {
                radius: parent.radius
            }
        }

        contentItem: ColumnLayout {
            spacing: 6

            // Section 1: Reading / scrolling direction.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                PlainLabel {
                    Layout.fillWidth: true
                    text: qsTr("Reading direction")
                    font.pixelSize: Theme.fontCaption
                    font.weight: Font.DemiBold
                    color: Theme.inkSoft
                    Accessible.role: Accessible.Heading
                }
                PlainLabel {
                    Layout.fillWidth: true
                    text: qsTr("Scroll direction on screen; printed pages stay unchanged")
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    wrapMode: Text.WordWrap
                }
            }

            MenuChoiceRow {
                id: verticalDirectionOption

                objectName: "verticalDirectionOption"
                checkObjectName: "verticalDirectionCheck"
                title: qsTr("Vertical")
                subtitle: qsTr("Pages stacked top to bottom")
                glyphMode: "vertical"
                activeChoice: !root.isHorizontal
                Accessible.name: qsTr("Vertical reading direction")
                Accessible.description: qsTr("Arrange and scroll score pages top to bottom")
                KeyNavigation.down: horizontalDirectionOption
                onClicked: root.chooseReadingDirection("vertical")
            }

            MenuChoiceRow {
                id: horizontalDirectionOption

                objectName: "horizontalDirectionOption"
                checkObjectName: "horizontalDirectionCheck"
                title: qsTr("Horizontal")
                subtitle: qsTr("Pages arranged left to right")
                glyphMode: "horizontal"
                activeChoice: root.isHorizontal
                Accessible.name: qsTr("Horizontal reading direction")
                Accessible.description: qsTr("Arrange and scroll score pages left to right")
                KeyNavigation.up: verticalDirectionOption
                KeyNavigation.down: pageViewOption
                onClicked: root.chooseReadingDirection("horizontal")
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 2
                Layout.bottomMargin: 2
                implicitHeight: 1
                color: Theme.line
            }

            // Section 2: View mode (explicitly separate from reading direction).
            PlainLabel {
                Layout.fillWidth: true
                text: qsTr("View mode")
                font.pixelSize: Theme.fontCaption
                font.weight: Font.DemiBold
                color: Theme.inkSoft
                Accessible.role: Accessible.Heading
            }

            MenuChoiceRow {
                id: pageViewOption

                objectName: "pageViewOption"
                checkObjectName: "pageViewCheck"
                title: qsTr("Page view")
                subtitle: qsTr("Discrete pages with page breaks")
                glyphMode: "page"
                horizontalGlyph: root.isHorizontal
                activeChoice: !root.continuous
                Accessible.name: qsTr("Page view")
                Accessible.description: qsTr("Show discrete pages separated by page breaks")
                KeyNavigation.up: horizontalDirectionOption
                KeyNavigation.down: continuousViewOption
                onClicked: root.chooseContinuous(false)
            }

            MenuChoiceRow {
                id: continuousViewOption

                objectName: "continuousViewOption"
                checkObjectName: "continuousViewCheck"
                title: qsTr("Continuous view")
                subtitle: qsTr("Unbroken scroll without page breaks")
                glyphMode: "continuous"
                horizontalGlyph: root.isHorizontal
                activeChoice: root.continuous
                Accessible.name: qsTr("Continuous view")
                Accessible.description: qsTr("Show the score as one continuous strip")
                KeyNavigation.up: pageViewOption
                KeyNavigation.down: paperLayoutSettingsButton
                onClicked: root.chooseContinuous(true)
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 2
                Layout.bottomMargin: 2
                implicitHeight: 1
                color: Theme.line
            }

            // Section 3: Paper orientation summary and direct route to settings.
            RowLayout {
                objectName: "paperOrientationSummary"
                Layout.fillWidth: true
                Layout.leftMargin: 4
                Layout.rightMargin: 4
                spacing: 10

                ArrangementGlyph {
                    objectName: "paperOrientationGlyph"
                    Layout.alignment: Qt.AlignVCenter
                    implicitWidth: Theme.scaled(34)
                    implicitHeight: Theme.scaled(26)
                    mode: root.paperLandscape ? "landscape" : "portrait"
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 1

                    PlainLabel {
                        objectName: "paperOrientationLabel"
                        Layout.fillWidth: true
                        text: qsTr("Paper: %1").arg(root.paperLabel)
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        elide: Text.ElideRight
                    }
                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("Printed page shape (portrait or landscape)")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        wrapMode: Text.WordWrap
                    }
                }
            }

            AbstractButton {
                id: paperLayoutSettingsButton

                objectName: "paperLayoutSettingsButton"
                Layout.fillWidth: true
                implicitHeight: Theme.control
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                text: qsTr("Paper & layout settings…")
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Paper and layout settings")
                Accessible.description: qsTr("Open paper size, portrait or landscape orientation, and page layout settings")
                KeyNavigation.up: continuousViewOption
                onClicked: root.requestLayoutSettings()
                Keys.onReturnPressed: event => {
                    event.accepted = true;
                    root.requestLayoutSettings();
                }
                Keys.onEnterPressed: event => {
                    event.accepted = true;
                    root.requestLayoutSettings();
                }

                HoverHandler {
                    cursorShape: paperLayoutSettingsButton.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                }

                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: paperLayoutSettingsButton.down
                           ? Theme.pressed
                           : paperLayoutSettingsButton.hovered ? Theme.hover : "transparent"
                    border.width: paperLayoutSettingsButton.visualFocus ? 2 : 1
                    border.color: paperLayoutSettingsButton.visualFocus ? Theme.accentInk : Theme.line
                }

                contentItem: RowLayout {
                    spacing: 8

                    PlainLabel {
                        Layout.fillWidth: true
                        Layout.leftMargin: 6
                        text: paperLayoutSettingsButton.text
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        elide: Text.ElideRight
                    }
                    Icon {
                        Layout.rightMargin: 4
                        width: 14
                        height: 14
                        path: Icons.chevronRight
                        color: Theme.inkSoft
                    }
                }
            }
        }
    }
}
