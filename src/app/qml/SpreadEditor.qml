// SPDX-License-Identifier: AGPL-3.0-or-later
// When the strings of a strum or an arpeggio sound: the chord opened in time,
// each note on its string and at its moment, the beat in the middle. An end is
// dragged to take longer or shorter, the chord to start or end on the beat; the
// score changes when it is let go (ADR-0478).
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import Ghostnote.App

Column {
    id: root

    required property SymbolPanel panel
    required property PanelSymbolState symbol

    /// The chord of the score, and when it sounds while it is dragged.
    readonly property var written: panel.revision >= 0 ? panel.spread(symbol.id) : ({})
    property var drawn: null
    readonly property bool chord: written.notes !== undefined
    readonly property bool active: chord && written.on
    readonly property var notes: chord ? written.notes : []
    readonly property int most: chord ? written.most : 1
    readonly property int ticks: drawn ? drawn.ticks : chord ? written.ticks : 1
    readonly property real before: drawn ? drawn.before : chord ? written.before : 0
    readonly property int least: Math.min(30, most)

    readonly property var figures: [{
            ticks: 30,
            glyph: "\uECAD",
            name: qsTr("a sixty-fourth note")
        }, {
            ticks: 60,
            glyph: "\uECAB",
            name: qsTr("a thirty-second note")
        }, {
            ticks: 120,
            glyph: "\uECA9",
            name: qsTr("a sixteenth note")
        }, {
            ticks: 240,
            glyph: "\uECA7",
            name: qsTr("an eighth note")
        }, {
            ticks: 480,
            glyph: "\uECA5",
            name: qsTr("a quarter note")
        }]

    readonly property real unit: graph.width / 300
    readonly property real middle: 150
    readonly property real perTick: 134 / most
    readonly property real rowStep: 17
    readonly property real floor: notes.length * rowStep + 8

    spacing: 4

    /// When the note `index` sounds, in ticks from the beat.
    function timeOf(index: int): real {
        const last = Math.max(1, notes.length - 1);
        return ticks * ((written.lowFirst ? last - index : index) / last - before / 100);
    }
    function write(length: int, part: real) {
        panel.setSpread(symbol.id, Math.max(least, Math.min(most, length)), Math.round(part));
        drawn = null;
    }

    // What it does, in a sentence.
    readonly property string says: {
        if (!chord)
            return "";
        if (!active && !drawn)
            return qsTr("Choose how the hand goes above.");
        const exact = figures.find(figure => figure.ticks === ticks);
        const over = figures.findIndex(figure => figure.ticks > ticks);
        const long = exact ? exact.name
                   : over === 0 ? qsTr("less than %1").arg(figures[0].name)
                   : qsTr("between %1 and %2").arg(figures[over - 1].name).arg(figures[over].name);
        const seconds = panel.quarters > 0 ? ticks / 480 * panel.seconds / panel.quarters : 0;
        const falls = before < 1 ? qsTr("starts on the beat")
                    : before > 99 ? qsTr("ends on the beat") : qsTr("goes across the beat");
        return qsTr("It takes %1 (%2 s) and %3.").arg(long)
            .arg(seconds.toLocaleString(Qt.locale(), "f", 2)).arg(falls);
    }

    PlainLabel {
        objectName: "spreadRefusal"
        width: parent.width
        visible: !root.chord
        text: root.symbol.refusal
        font.pixelSize: Theme.fontBody
        wrapMode: Text.Wrap
        color: Theme.warning
    }

    Rectangle {
        id: graph

        objectName: "spreadGraph"
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width, Theme.scaled(380))
        height: (root.notes.length * root.rowStep + 27) * unit
        readonly property real unit: width / 300

        visible: root.chord
        radius: Theme.radiusSmall
        color: Theme.bar
        opacity: root.active || root.drawn ? 1 : 0.6
        border.width: activeFocus ? 2 : 0
        border.color: Theme.accentInk
        activeFocusOnTab: root.chord
        Accessible.role: Accessible.Slider
        Accessible.focusable: true
        Accessible.name: qsTr("How long the chord takes")
        Accessible.description: root.says

        // While it is dragged, Escape is the drag's: not the popup's to close.
        Keys.onShortcutOverride: event => event.accepted = event.key === Qt.Key_Escape && mouse.held !== ""
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Escape && mouse.held !== "") {
                mouse.letGo();
                event.accepted = true;
                return;
            }
            const longer = event.key === Qt.Key_Right || event.key === Qt.Key_Up;
            if (!longer && event.key !== Qt.Key_Left && event.key !== Qt.Key_Down)
                return;
            event.accepted = true;
            const fits = root.figures.map(figure => figure.ticks).filter(length => length <= root.most);
            const next = longer ? fits.find(length => length > root.ticks)
                                : fits.reverse().find(length => length < root.ticks);
            if (next)
                root.write(next, root.before);
        }

        Repeater {
            model: [-4, -3, -2, -1, 1, 2, 3, 4]

            Rectangle {
                required property int modelData

                x: (root.middle + modelData * root.most / 4 * root.perTick) * root.unit
                y: 4 * root.unit
                width: 1
                height: (root.floor - 4) * root.unit
                color: Theme.line
            }
        }
        Repeater {
            model: root.notes.length

            Rectangle {
                required property int index

                x: 6 * root.unit
                y: (13 + index * root.rowStep) * root.unit
                width: graph.width - 12 * root.unit
                height: 1
                color: Theme.faint
            }
        }
        Rectangle {
            x: root.middle * root.unit - 1
            width: 2
            height: (root.floor + 3) * root.unit
            color: Theme.beatInk
        }

        component Word: PlainLabel {
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 1
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        Word {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("beat")
            font.weight: Font.DemiBold
            color: Theme.beatInk
        }
        Word {
            anchors.left: parent.left
            anchors.leftMargin: 8 * root.unit
            text: qsTr("before")
        }
        Word {
            anchors.right: parent.right
            anchors.rightMargin: 8 * root.unit
            text: qsTr("after")
        }

        Shape {
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer

            ShapePath {
                strokeColor: Theme.accentInk
                strokeWidth: 2
                fillColor: "transparent"
                joinStyle: ShapePath.RoundJoin

                PathPolyline {
                    path: root.notes.map((note, i) => Qt.point((root.middle + root.timeOf(i) * root.perTick) * root.unit,
                                                               (13 + i * root.rowStep) * root.unit))
                }
            }
        }
        Repeater {
            model: root.notes.length

            Rectangle {
                id: dot

                required property int index
                readonly property bool end: index === 0 || index === root.notes.length - 1

                objectName: "spreadNote-" + index
                width: (end ? 18 : 15) * root.unit
                height: width
                radius: width / 2
                x: (root.middle + root.timeOf(index) * root.perTick) * root.unit - width / 2
                y: (13 + index * root.rowStep) * root.unit - height / 2
                color: end ? Theme.accentInk : Theme.surface
                border.width: 1.2
                border.color: Theme.accentInk

                PlainLabel {
                    anchors.centerIn: parent
                    text: root.notes[dot.index] ?? ""
                    font.pixelSize: Math.min(11 * root.unit, dot.width * 1.6 / Math.max(2, text.length))
                    font.weight: Font.DemiBold
                    color: dot.end ? Theme.accentText : Theme.ink
                }
            }
        }

        MouseArea {
            id: mouse

            // What is held: "start", "end" or "all", and where it all was.
            property string held: ""
            property real pressAt: 0
            property real start: 0
            property real end: 0

            anchors.fill: parent
            preventStealing: true
            hoverEnabled: true
            cursorShape: held === "all" ? Qt.ClosedHandCursor
                         : held !== "" || grip(mouseX / root.unit) !== "all" ? Qt.SizeHorCursor
                                                                             : Qt.OpenHandCursor

            function grip(x: real): string {
                const from = root.middle - root.before / 100 * root.ticks * root.perTick;
                const left = Math.abs(x - from);
                const right = Math.abs(x - from - root.ticks * root.perTick);
                return Math.min(left, right) >= 13 ? "all" : right <= left ? "end" : "start";
            }
            onPressed: event => {
                graph.forceActiveFocus(Qt.MouseFocusReason);
                pressAt = event.x / root.unit;
                held = grip(pressAt);
                start = -root.before / 100 * root.ticks;
                end = start + root.ticks;
            }
            onPositionChanged: event => {
                if (!pressed || held === "")
                    return;
                const by = (event.x / root.unit - pressAt) / root.perTick;
                if (!root.drawn && Math.abs(by * root.perTick) < 2)
                    return;
                pull(by);
            }
            // It takes the beat and the note lengths as it passes by them.
            function pull(by: real) {
                const near = 6 / root.perTick;
                const figure = length => root.figures.find(
                    at => at.ticks <= root.most && Math.abs(at.ticks - length) < Math.min(near, at.ticks * 0.3));
                let from = start;
                let to = end;
                if (held === "all") {
                    const length = to - from;
                    from = Math.max(-length, Math.min(0, from + by));
                    if (from > -near)
                        from = 0;
                    else if (from < near - length)
                        from = -length;
                    to = from + length;
                } else if (held === "end") {
                    to = Math.max(0, from + root.least, Math.min(from + root.most, to + by));
                    const at = figure(to - from);
                    if (to < near && -from >= root.least)
                        to = 0;
                    else if (at && from + at.ticks >= 0)
                        to = from + at.ticks;
                } else {
                    from = Math.min(0, to - root.least, Math.max(to - root.most, from + by));
                    const at = figure(to - from);
                    if (from > -near && to >= root.least)
                        from = 0;
                    else if (at && to - at.ticks <= 0)
                        from = to - at.ticks;
                }
                root.drawn = {
                    ticks: Math.round(to - from),
                    before: -from / (to - from) * 100
                };
            }
            onReleased: {
                held = "";
                if (root.drawn)
                    root.write(root.drawn.ticks, root.drawn.before);
            }
            onCanceled: letGo()
            /// The drag is given up: nothing is written.
            function letGo() {
                held = "";
                root.drawn = null;
            }
        }
    }

    component Choice: AbstractButton {
        id: choice

        property bool active: false

        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        opacity: enabled ? 1 : 0.45
        Accessible.role: Accessible.RadioButton
        Accessible.checked: active
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        background: PaletteLit {
            lit: choice.active
            hovered: choice.hovered
            focused: choice.visualFocus
        }
    }

    Row {
        width: parent.width
        visible: root.chord
        spacing: 2
        Accessible.role: Accessible.Grouping
        Accessible.name: qsTr("How long the chord takes")

        Repeater {
            model: root.figures

            Choice {
                id: figure

                required property var modelData

                objectName: "spreadFigure-" + modelData.ticks
                width: (root.width - (root.figures.length - 1) * 2) / root.figures.length
                height: Theme.scaled(34)
                enabled: modelData.ticks <= root.most
                active: (root.active || root.drawn !== null) && root.ticks === modelData.ticks
                Accessible.name: modelData.name
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tipDelay
                ToolTip.text: qsTr("It takes %1").arg(modelData.name)
                onClicked: root.write(modelData.ticks, root.before)
                contentItem: Item {
                    MusicSymbol {
                        anchors.centerIn: parent
                        width: implicitWidth
                        height: implicitHeight
                        symbol: figure.modelData.glyph
                        size: Theme.scaled(26)
                        color: figure.active ? Theme.accentInk : Theme.ink
                    }
                }
            }
        }
    }
    Row {
        width: parent.width
        visible: root.chord
        spacing: 2
        Accessible.role: Accessible.Grouping
        Accessible.name: qsTr("Where it falls")

        Repeater {
            model: [{
                    before: 0,
                    name: qsTr("Starts on the beat")
                }, {
                    before: 100,
                    name: qsTr("Ends on the beat")
                }]

            Choice {
                id: place

                required property var modelData

                objectName: "spreadFrom-" + modelData.before
                width: (root.width - 2) / 2
                height: Math.max(Theme.scaled(28), implicitContentHeight + 6)
                active: (root.active || root.drawn !== null) && Math.abs(root.before - modelData.before) < 1
                Accessible.name: modelData.name
                onClicked: root.write(root.ticks, modelData.before)
                contentItem: PlainLabel {
                    text: place.modelData.name
                    font.pixelSize: Theme.fontBody
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: place.active ? Theme.accentInk : Theme.ink
                }
            }
        }
    }
    PaletteListen {
        objectName: "hearSpread"
        width: parent.width
        visible: root.chord
        listens: root.active && root.panel.sound !== null && root.panel.canHear(root.symbol.id)
        tip: qsTr("Hear it with the metronome")
        onClicked: root.panel.hear(root.symbol.id, root.symbol.form)
        saysName: "spreadSays"
        text: root.says
    }
}
