// SPDX-License-Identifier: AGPL-3.0-or-later
// How the score is seen, beside the zoom on the status bar (UX-09, ADR-0500):
// a button with the view chosen, which opens the four there are, drawn (pages
// or one strip, down or across), and the way to the paper and its settings.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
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
    readonly property string viewLabel: titleOf(continuous, isHorizontal)
    readonly property string paperLabel: paperLandscape ? qsTr("Landscape") : qsTr("Portrait")
    readonly property bool menuOpen: views.opened

    /// Emitted when the player picks "vertical" or "horizontal".
    signal readingDirectionChosen(string direction)
    /// Emitted when the player picks page (false) or continuous (true) view.
    signal continuousChosen(bool continuous)
    /// Emitted when the player activates the paper's settings.
    signal layoutSettingsRequested

    function titleOf(strip: bool, across: bool): string {
        return strip ? (across ? qsTr("Continuous across") : qsTr("Continuous down"))
                     : (across ? qsTr("Pages across") : qsTr("Pages down"));
    }

    function toggleMenu() {
        if (views.opened) {
            views.close();
            return;
        }
        views.made().byKeyboard = root.activeFocus;
        views.openBy(root);
    }

    /// Shows the score as a strip or in pages, down or across.
    function choose(strip: bool, across: bool) {
        if (across !== isHorizontal) {
            readingDirection = across ? "horizontal" : "vertical";
            readingDirectionChosen(readingDirection);
        }
        if (strip !== continuous) {
            continuous = strip;
            continuousChosen(strip);
        }
    }

    objectName: "scoreOrientationButton"
    implicitHeight: 24
    implicitWidth: Math.ceil(buttonRow.implicitWidth) + 14
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Score view: %1, %2 paper").arg(viewLabel).arg(paperLabel)
    Accessible.expandable: true
    Accessible.expanded: menuOpen
    ToolTip.visible: hovered && !menuOpen
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: Accessible.name
    onClicked: toggleMenu()
    Keys.onReturnPressed: toggleMenu()
    Keys.onEnterPressed: toggleMenu()

    HoverHandler {
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    background: Rectangle {
        radius: Theme.radiusSmall
        color: root.menuOpen ? Theme.accentWash
             : root.down || root.hovered ? Theme.pressed : Theme.hover
        border.width: root.visualFocus ? 2 : root.menuOpen ? 1 : 0
        border.color: Theme.accentInk
    }
    contentItem: Item {
        implicitWidth: buttonRow.implicitWidth

        Row {
            id: buttonRow

            anchors.centerIn: parent
            spacing: 6

            Icon {
                objectName: "scoreViewModeGlyph"
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.scaled(18)
                height: width
                path: root.continuous ? (root.isHorizontal ? Icons.continuousAcross : Icons.continuousView)
                                      : (root.isHorizontal ? Icons.pagesAcross : Icons.pageView)
                color: root.menuOpen ? Theme.accentInk : Theme.ink
            }
            PlainLabel {
                objectName: "scoreOrientationButtonLabel"
                anchors.verticalCenter: parent.verticalCenter
                text: root.continuous ? qsTr("Continuous") : qsTr("Pages")
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                color: root.menuOpen ? Theme.accentInk : Theme.ink
            }
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                width: 12
                height: 12
                path: root.menuOpen ? Icons.chevronDown : Icons.chevronUp
                color: root.menuOpen ? Theme.accentInk : Theme.inkSoft
            }
        }
    }

    // One of the four views, drawn on a grid of 120 x 62: its sheets, their
    // staves and the way they go.
    component ViewTile: AbstractButton {
        id: tile

        required property bool strip
        required property bool across
        readonly property bool chosen: strip === root.continuous && across === root.isHorizontal

        function sheet(x: real, y: real, wide: real, tall: real): string {
            return `M${x} ${y}H${x + wide}V${y + tall}H${x}Z`;
        }
        function staves(x: real, tops: var, wide: real): string {
            return tops.map(y => [0, 2.4, 4.8].map(line => `M${x} ${y + line}H${x + wide}`).join("")).join("");
        }

        Layout.fillWidth: true
        Layout.preferredWidth: 1
        implicitHeight: scene.height + caption.height + Theme.scaled(14)
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        text: root.titleOf(strip, across)
        checkable: false
        Accessible.role: Accessible.RadioButton
        Accessible.checkable: true
        Accessible.checked: chosen
        onClicked: root.choose(strip, across)
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: Theme.radiusCard
            color: tile.chosen ? Theme.accentWash : tile.down ? Theme.pressed : tile.hovered ? Theme.hover : Theme.bar
            border.width: tile.visualFocus ? 2 : 1
            border.color: tile.visualFocus || tile.chosen ? Theme.accentInk : Theme.line
        }
        contentItem: Item {
            Item {
                id: scene

                x: 1
                y: 1
                width: tile.width - 2
                height: width * 62 / 120
                clip: true

                Shape {
                    width: 120
                    height: 62
                    scale: scene.width / 120
                    transformOrigin: Item.TopLeft
                    preferredRendererType: Shape.CurveRenderer

                    ShapePath {
                        strokeColor: Theme.inkSoft
                        strokeWidth: 1
                        fillColor: Theme.page
                        joinStyle: ShapePath.RoundJoin
                        PathSvg {
                            path: tile.strip ? (tile.across ? tile.sheet(-6, 13, 140, 26) : tile.sheet(34, -6, 52, 80))
                                : tile.across ? tile.sheet(13, 7, 42, 40) + tile.sheet(60, 7, 42, 40) + tile.sheet(107, 7, 42, 40)
                                              : tile.sheet(34, 5, 52, 38) + tile.sheet(34, 48, 52, 38)
                        }
                    }
                    ShapePath {
                        strokeColor: Theme.inkSoft
                        strokeWidth: 0.8
                        fillColor: "transparent"
                        PathSvg {
                            path: tile.strip ? (tile.across ? tile.staves(0, [23.6], 120)
                                                              + [22, 52, 82, 112].map(x => `M${x} 23.6V28.4`).join("")
                                                            : tile.staves(40, [5, 17, 29, 41, 53], 40))
                                : tile.across ? tile.staves(18, [13, 23, 33], 32) + tile.staves(65, [13, 23, 33], 32)
                                              : tile.staves(40, [11, 21, 31, 54], 40)
                        }
                    }
                    ShapePath {
                        strokeColor: tile.chosen ? Theme.accentInk : Theme.inkSoft
                        strokeWidth: 1.8
                        fillColor: "transparent"
                        capStyle: ShapePath.RoundCap
                        joinStyle: ShapePath.RoundJoin
                        PathSvg {
                            path: tile.across ? "M46 54H74M69.5 49.5L74 54L69.5 58.5" : "M104 16V44M99.5 39.5L104 44L108.5 39.5"
                        }
                    }
                }
            }
            PlainLabel {
                id: caption

                y: scene.height + Theme.scaled(6)
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                tells: false
                text: tile.text
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSmall
                font.weight: tile.chosen ? Font.DemiBold : Font.Normal
                color: tile.chosen ? Theme.accentInk : Theme.ink
            }
        }
    }

    LaterMenu {
        id: views

        sourceComponent: Popup {
            id: menu

            /// Opened with the keyboard: it goes to the view chosen, and back
            /// to the button.
            property bool byKeyboard: false

            objectName: "scoreOrientationMenu"
            x: root.width - width
            y: root.mapToItem(null, 0, 0).y > height + 12 ? -height - 6 : root.height + 6
            width: Theme.scaled(312)
            padding: 10
            margins: 4
            focus: true
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

            onOpened: {
                if (byKeyboard)
                    tiles.children.find(tile => tile.chosen)?.forceActiveFocus(Qt.TabFocusReason);
            }
            onClosed: {
                if (byKeyboard)
                    root.forceActiveFocus(Qt.TabFocusReason);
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
                    duration: Theme.motion(80)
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
                spacing: 8

                GridLayout {
                    id: tiles

                    Layout.fillWidth: true
                    columns: 2
                    rowSpacing: 6
                    columnSpacing: 6

                    ViewTile {
                        id: pagesDown

                        objectName: "pagesDownOption"
                        strip: false
                        across: false
                        KeyNavigation.right: pagesAcross
                        KeyNavigation.down: stripDown
                    }
                    ViewTile {
                        id: pagesAcross

                        objectName: "pagesAcrossOption"
                        strip: false
                        across: true
                        KeyNavigation.down: stripAcross
                    }
                    ViewTile {
                        id: stripDown

                        objectName: "continuousDownOption"
                        strip: true
                        across: false
                        KeyNavigation.right: stripAcross
                        KeyNavigation.down: paperButton
                    }
                    ViewTile {
                        id: stripAcross

                        objectName: "continuousAcrossOption"
                        strip: true
                        across: true
                    }
                }

                // The paper's shape, which no view changes, and its settings.
                AbstractButton {
                    id: paperButton

                    objectName: "paperLayoutSettingsButton"
                    Layout.fillWidth: true
                    implicitHeight: Theme.control
                    hoverEnabled: true
                    focusPolicy: Qt.TabFocus
                    Accessible.name: qsTr("Paper and layout settings")
                    Accessible.description: paperText.text
                    onClicked: {
                        menu.byKeyboard = false;
                        menu.close();
                        root.layoutSettingsRequested();
                    }
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: paperButton.down ? Theme.pressed : paperButton.hovered ? Theme.hover : "transparent"
                        border.width: paperButton.visualFocus ? 2 : 0
                        border.color: Theme.accentInk
                    }
                    contentItem: RowLayout {
                        spacing: 8

                        Rectangle {
                            Layout.leftMargin: 6
                            implicitWidth: root.paperLandscape ? 17 : 12
                            implicitHeight: root.paperLandscape ? 12 : 17
                            radius: 1.5
                            color: "transparent"
                            border.width: 1.5
                            border.color: Theme.inkSoft
                        }
                        PlainLabel {
                            id: paperText

                            objectName: "paperOrientationLabel"
                            Layout.fillWidth: true
                            tells: false
                            text: qsTr("Paper: %1").arg(root.paperLabel)
                            font.pixelSize: Theme.fontBody
                            color: Theme.ink
                            elide: Text.ElideRight
                        }
                        PlainLabel {
                            tells: false
                            text: qsTr("Settings…")
                            font.pixelSize: Theme.fontBody
                            color: Theme.inkSoft
                        }
                        Icon {
                            Layout.rightMargin: 4
                            implicitWidth: 14
                            implicitHeight: 14
                            path: Icons.chevronRight
                            color: Theme.inkSoft
                        }
                    }
                }
            }
        }
    }
}
