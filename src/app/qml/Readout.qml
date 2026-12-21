// SPDX-License-Identifier: AGPL-3.0-or-later
// A reading of the transport in a cell of fixed width: its figures change, the
// cell and everything beside it stay where they are.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    /// What it reads now, and what follows it more quietly (" / 64").
    property string value
    property string rest
    /// The widest text it will ever read: the cell is sized for it.
    property string widest
    required property string caption
    property bool highlighted: false
    property bool alignSuffix: false
    property string tip
    /// When true, acts as a button in the command bar while keeping the exact
    /// fixed cell size.
    property bool interactive: false
    property bool active: false
    property bool wasActiveOnPress: false

    signal clicked

    implicitWidth: Math.ceil(Math.max(metrics.advanceWidth, heading.implicitWidth)) + 18
    implicitHeight: column.implicitHeight + 4
    activeFocusOnTab: interactive
    Accessible.role: interactive ? Accessible.Button : Accessible.StaticText
    Accessible.name: tip + ": " + value + rest
    Keys.onReturnPressed: {
        if (interactive) {
            wasActiveOnPress = false;
            clicked();
        }
    }
    Keys.onSpacePressed: {
        if (interactive) {
            wasActiveOnPress = false;
            clicked();
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: 1
        radius: Theme.radiusSmall - 1
        visible: root.interactive && (hover.hovered || root.active || root.activeFocus)
        color: root.active ? Theme.nightPressed
                           : hover.hovered ? Theme.nightHover : "transparent"
        border.width: root.activeFocus ? 1 : 0
        border.color: Theme.lilac
    }

    TextMetrics {
        id: metrics

        font: figures.font
        text: root.widest
    }

    Column {
        id: column

        anchors.left: parent.left
        anchors.leftMargin: 9
        anchors.verticalCenter: parent.verticalCenter

        Label {
            id: heading

            width: root.alignSuffix ? metrics.advanceWidth : implicitWidth
            horizontalAlignment: root.alignSuffix ? Text.AlignHCenter : Text.AlignLeft
            text: root.caption
            font.pixelSize: Theme.fontCaption
            font.weight: Font.Medium
            color: Theme.pearlSoft
        }

        Row {
            Label {
                id: figures

                width: root.alignSuffix ? metrics.advanceWidth - suffix.implicitWidth : implicitWidth
                horizontalAlignment: root.alignSuffix ? Text.AlignRight : Text.AlignLeft
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: Theme.fontSmall
                text: root.value
                textFormat: Text.PlainText
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
                font.features: {
                    "tnum": 1
                }
                color: root.highlighted ? Theme.lilac : Theme.pearl
            }
            Label {
                id: suffix

                text: root.rest
                textFormat: Text.PlainText
                anchors.baseline: figures.baseline
                font: Theme.figuresSmall
                color: Theme.pearlSoft
            }
        }
    }

    HoverHandler {
        id: hover

        cursorShape: root.interactive ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    TapHandler {
        enabled: root.interactive
        onPressedChanged: {
            if (pressed)
                root.wasActiveOnPress = root.active;
        }
        onTapped: root.clicked()
    }

    ToolTip.visible: (hover.hovered || activeFocus) && tip.length > 0 && !active
    ToolTip.delay: Theme.tipDelay
    ToolTip.text: tip
}
