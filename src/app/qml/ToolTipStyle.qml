// SPDX-License-Identifier: AGPL-3.0-or-later
// The look and the timing of every tool tip of the window. Qt Quick Controls
// shows the attached `ToolTip.visible/.text` through one tip shared by the
// whole engine, built from the style's own ToolTip.qml; this item, placed once
// in the window, redresses that tip (docs/interface.md, "Tool tips"):
//
//  - a raised surface with a hairline, the small corner and a soft shadow;
//  - the text wraps at `maxWidth`; what follows a unit separator in the text
//    (`KeyMap.tip(name, keys)`) is drawn as a keycap at the right;
//  - one delay for all (`Theme.tipDelay`, which each control gives to its
//    `ToolTip.delay`, as Qt keeps the delay per control), and none while the
//    pointer moves along a row of buttons: a tip that shows lets the next one
//    show at once, until a pause of `chainWindow` without tips.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    /// The wait before the first tip of a run shows, in ms (`Theme.tipDelay`
    /// is this, or 0 within a run).
    readonly property int delay: 500
    /// How long after a tip hides a neighbour's still shows at once, in ms.
    readonly property int chainWindow: 600
    /// The widest a tip grows, padding included, before its text wraps.
    readonly property int maxWidth: 280
    readonly property int fade: Theme.motion(120)
    /// What separates the name from the keys in a tip's text.
    readonly property string separator: "\u001f"
    /// The shared tip, once dressed.
    property var tip: null

    /// The shared tip wears the theme's surface and keycap (smoke test).
    readonly property bool dressed: tip !== null && tip.background.color === Theme.surface && tip.contentItem.parts !== undefined

    objectName: "toolTipStyle"
    width: 0
    height: 0

    function dress(): void {
        const shared = ToolTip.toolTip;
        if (shared === null || tip === shared) {
            return;
        }
        tip = shared;
        shared.background = backgroundComponent.createObject(root);
        // A content made under `root` stays there: the popup only adopts one
        // that has no parent.
        const content = contentComponent.createObject(root, {
            tip: shared
        });
        const oldContent = shared.contentItem;
        shared.contentItem = content;
        // Replacing contentItem leaves the style's own Text alive and bound to
        // shared.text with AutoText, so markup in a tip would still parse HTML.
        if (oldContent && oldContent !== content) {
            if (oldContent.textFormat !== undefined)
                oldContent.textFormat = Text.PlainText;
            if (oldContent.text !== undefined)
                oldContent.text = "";
        }
        content.parent = shared.background.parent;
        shared.enter = fadeIn.createObject(shared);
        shared.exit = fadeOut.createObject(shared);
        shared.margins = 8;
        shared.horizontalPadding = 10;
        shared.verticalPadding = 6;
        shared.x = Qt.binding(() => shared.parent ? (shared.parent.width - shared.implicitWidth) / 2 : 0);
        // Under what it names; above it where the window has no room below,
        // so that it never covers what the pointer is on.
        shared.y = Qt.binding(() => {
            const parentItem = shared.parent;
            if (!parentItem) {
                return 0;
            }
            const bottom = parentItem.mapToItem(null, 0, parentItem.height).y;
            return bottom + shared.implicitHeight + 16 < parentItem.Window.height ? parentItem.height + 6 : -shared.implicitHeight - 6;
        });
    }

    Component.onCompleted: dress()

    Connections {
        target: root.tip

        function onAboutToShow(): void {
            idle.stop();
            Theme.tipDelay = 0;
        }

        function onAboutToHide(): void {
            idle.restart();
        }
    }

    Timer {
        id: idle

        interval: root.chainWindow
        onTriggered: Theme.tipDelay = root.delay
    }

    Component {
        id: fadeIn

        Transition {
            NumberAnimation {
                property: "opacity"
                from: 0
                to: 1
                duration: root.fade
            }
        }
    }

    Component {
        id: fadeOut

        Transition {
            NumberAnimation {
                property: "opacity"
                from: 1
                to: 0
                duration: root.fade
            }
        }
    }

    Component {
        id: backgroundComponent

        Rectangle {
            color: Theme.surface
            border.width: 1
            border.color: Theme.line
            radius: Theme.radiusSmall

            Elevation {
                radius: parent.radius
                offset.y: 3
                blur: 12
            }
        }
    }

    Component {
        id: contentComponent

        Item {
            id: content

            required property var tip
            readonly property var parts: content.tip.text.split(root.separator)
            readonly property real room: root.maxWidth - content.tip.leftPadding - content.tip.rightPadding

            implicitWidth: row.implicitWidth
            implicitHeight: row.implicitHeight

            TextMetrics {
                id: natural

                font.pixelSize: Theme.fontSmall
                text: content.parts[0]
            }

            Row {
                id: row

                spacing: 10

                Text {
                    id: name

                    width: Math.min(Math.ceil(natural.advanceWidth) + 1, content.room - (content.parts.length > 1 ? keycap.width + row.spacing : 0))
                    text: content.parts[0]
                    // A tip may name a file or a song: never styled text.
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: Theme.ink
                    font.pixelSize: Theme.fontSmall
                }

                Rectangle {
                    id: keycap

                    visible: content.parts.length > 1
                    anchors.verticalCenter: parent.verticalCenter
                    width: keys.implicitWidth + 10
                    height: keys.implicitHeight + 2
                    radius: 3
                    color: Theme.bar
                    border.width: 1
                    border.color: Theme.line

                    Text {
                        id: keys

                        anchors.centerIn: parent
                        text: content.parts.length > 1 ? content.parts[1] : ""
                        color: Theme.inkSoft
                        font: Theme.figuresSmall
                    }
                }
            }
        }
    }
}
