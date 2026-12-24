// SPDX-License-Identifier: AGPL-3.0-or-later
// The thumbnail of a choice in Settings (ADR-0490): the thing itself as small
// as it still tells the choices apart, by the entry's `art`.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import Ghostnote.App

Loader {
    id: root

    required property var entry
    required property var choice
    required property PreferenceValues values
    readonly property real em: Theme.fontBody

    // After the rows: its place is kept, and a category shows at once.
    asynchronous: true
    height: {
        switch (entry.art) {
        case "landscape":
            return 5 * em;
        case "palette":
            return 2.7 * em;
        case "paper":
            return 2.6 * em;
        case "symbols":
            return 2.3 * em;
        case "face":
            return 4.4 * em;
        case "drawing":
            return width / 1.85;
        case "dial":
            return 3.4 * em;
        case "timeline":
            return 2.6 * em;
        case "lowerTabs":
        case "lowerFold":
            return 5 * em;
        }
        return 3 * em;
    }
    sourceComponent: ({
            landscape: landscape,
            palette: strips,
            paper: paper,
            symbols: symbols,
            face: face,
            drawing: drawing,
            meter: meter,
            dial: dial,
            timeline: timeline,
            lowerTabs: lowerTabs,
            lowerFold: lowerFold
        })[entry.art] ?? null

    // A piece of a sample: `across` staff spaces of it from `from`.
    component Closeup: Item {
        id: closeup

        property point from
        property real across: 12
        property alias score: sample
        readonly property real space: width / across

        clip: true

        ScoreSample {
            id: sample

            x: (area.x - closeup.from.x) * closeup.space
            y: (area.y - closeup.from.y) * closeup.space
            width: Math.ceil(area.width * closeup.space)
            height: Math.ceil(width * ratio)
            paper: Theme.page
            ink: Theme.pageInk
            staff: Theme.pageStaff
        }
    }

    // A theme as a sky over hills.
    Component {
        id: landscape

        Canvas {
            onPaint: {
                const ctx = getContext("2d");
                ctx.reset();
                // Cut at the sides rather than squeezed.
                const scale = Math.max(width / 200, height / 90);
                ctx.beginPath();
                ctx.roundedRect(0, 0, width, height, 6, 6);
                ctx.clip();
                ctx.translate((width - 200 * scale) / 2, (height - 90 * scale) / 2);
                ctx.scale(scale, scale);
                const id = root.choice.value;
                const night = id === "ghostnote-dark";
                const high = id === "high-contrast";
                const colours = high ? ["#000000", "#000000", "#ffd60a", "#ffffff", "#ffd60a", "#000000"]
                    : night ? ["#191531", "#9275ff", "#fffbea", "#8167cc", "#493880", "#191531"]
                    : id === "sepia" ? ["#edb77e", "#fff2c8", "#fff9e4", "#c67b4a", "#995030", "#392326"]
                    : ["#b3a4ff", "#fff3ed", "#fff9e4", "#a38cea", "#7153d4", "#35296c"];
                const sky = ctx.createLinearGradient(0, 0, 0, 85);
                sky.addColorStop(0, colours[0]);
                sky.addColorStop(1, colours[1]);
                ctx.fillStyle = sky;
                ctx.fillRect(0, 0, 200, 90);
                if (night || high) {
                    ctx.fillStyle = "#ffffff";
                    for (let i = 1; i < 44; ++i)
                        ctx.fillRect((i * 73) % 200, (i * i * 19) % 43, 1, 1);
                }
                ctx.fillStyle = colours[2];
                ctx.beginPath();
                ctx.arc(night ? 140 : 62, 33, 17, 0, 2 * Math.PI);
                ctx.fill();
                if (night) {
                    ctx.fillStyle = sky;
                    ctx.beginPath();
                    ctx.arc(148, 26, 16, 0, 2 * Math.PI);
                    ctx.fill();
                }
                for (let layer = 0; layer < 3; ++layer) {
                    ctx.fillStyle = colours[3 + layer];
                    ctx.beginPath();
                    ctx.moveTo(0, 90);
                    for (let x = 0; x <= 200; ++x) {
                        const y = 44 + 14 * layer + 10 * Math.sin(x / 28 + layer * 3)
                            + 4 * Math.cos(x / 7 + layer) + 2 * Math.sin(x * 13);
                        ctx.lineTo(x, y);
                    }
                    ctx.lineTo(200, 90);
                    ctx.fill();
                }
            }
        }
    }

    Component {
        id: strips

        Item {
            Repeater {
                model: root.choice.samples

                Rectangle {
                    required property int index
                    required property string modelData

                    // The first one is what the window lies on: twice as wide.
                    x: (index === 0 ? 0 : index + 1) * parent.width / 6
                    width: (index === 0 ? 2 : 1) * parent.width / 6
                    height: parent.height
                    topLeftRadius: index === 0 ? 6 : 0
                    bottomLeftRadius: topLeftRadius
                    topRightRadius: index === 4 ? 6 : 0
                    bottomRightRadius: topRightRadius
                    color: modelData
                }
            }
            Rectangle {
                anchors.fill: parent
                radius: 6
                color: "transparent"
                border.color: Theme.line
            }
        }
    }

    Component {
        id: paper

        Rectangle {
            radius: 6
            color: root.choice.paper
            border.color: Theme.line

            Shape {
                anchors.centerIn: parent
                width: 40
                height: 18
                scale: 2 * root.em / 18
                preferredRendererType: Shape.CurveRenderer

                ShapePath {
                    strokeColor: root.choice.staff
                    strokeWidth: 0.6
                    fillColor: "transparent"
                    PathSvg { path: "M2 5H38M2 8H38M2 11H38M2 14H38" }
                }
                ShapePath {
                    strokeColor: "transparent"
                    fillColor: root.choice.ink
                    PathSvg {
                        path: "M12 9.5a2.4 1.8 -20 1 0 4.6 -1.5a2.4 1.8 -20 1 0 -4.6 1.5M16 8.5V2h.8V8.5zM25 12.5a2.4 1.8 -20 1 0 4.6 -1.5a2.4 1.8 -20 1 0 -4.6 1.5M29 11.5V5h.8v6.5z"
                    }
                }
            }
        }
    }

    Component {
        id: symbols

        Rectangle {
            radius: 6
            color: Theme.page
            border.color: Theme.line

            Row {
                anchors.centerIn: parent
                spacing: 0.35 * root.em

                Repeater {
                    model: root.choice.samples

                    Rectangle {
                        required property string modelData

                        width: 0.75 * root.em
                        height: width
                        radius: width / 2
                        color: root.values.symbols.shown(modelData, Theme.page, Theme.pageInk)
                    }
                }
            }
        }
    }

    // The clef and the first notes, in the choice's own music font.
    Component {
        id: face

        Rectangle {
            radius: 6
            color: Theme.page
            border.color: Theme.line

            Closeup {
                anchors.centerIn: parent
                width: height * across / 9
                height: 4 * root.em
                from: Qt.point(0, -2.4)
                across: 10.2
                score.sample: "face"
                score.view: "standard"
                score.engraving: root.choice.value
            }
        }
    }

    Component {
        id: drawing

        Closeup {
            // Where the symbol is in its sample, and how much of it there is.
            readonly property var seen: ({
                    vibrato: [5.3, -2.4, 11.6],
                    bend: [5.5, -3, 12.8],
                    legato: [5.3, 0.4, 9.3],
                    slide: [6, 0.8, 8.2],
                    tie: [5.3, 0.9, 9.3],
                    ornament: [2.9, -3.3, 13.1],
                    "palm-mute": [2.3, -3, 12.4],
                    "palm-mute sleeve": [5.7, 2.9, 11],
                    "let-ring": [5.9, -2.7, 11.6],
                    "let-ring arcs": [4.9, -0.7, 13.7],
                    stroke: [6.4, -2.7, 8.8]
                })
            readonly property var box: seen[root.entry.symbol + " " + root.choice.value] ?? seen[root.entry.symbol] ?? [0, 0, 12]

            from: Qt.point(box[0], box[1])
            across: box[2]
            score.sample: root.entry.symbol
            score.view: "tab"
            score.metre: false
            score.drawing: root.choice.value
            score.colours: root.values.windowSettings.symbolColours
        }
    }

    // One of the volume controls of the mixer: only what the option changes is
    // as chosen, the rest is as plain as it can be.
    Component {
        id: meter

        Item {
            readonly property string prefId: root.entry.prefId

            TrackMeterFader {
                anchors.centerIn: parent
                width: parent.width - 1.2 * root.em
                height: Theme.scaled(36)
                enabled: false
                hub: null
                point: ""
                stored: 0.62
                example: true
                active: false
                showReset: false
                Accessible.ignored: true
                tint: Theme.accentInk
                design: parent.prefId === "mixerMeter" ? root.choice.value : parent.prefId === "mixerStereo" ? MixerStyle.meter : 0
                stereo: parent.prefId === "mixerStereo" && root.choice.value
                handleStyle: parent.prefId === "mixerHandle" ? root.choice.value
                           : parent.prefId === "mixerFilled" ? (MixerStyle.handleStyle < 2 ? MixerStyle.handleStyle : 1) : -1
                handleFilled: parent.prefId !== "mixerFilled" || root.choice.value
                handleStrength: 100
            }
        }
    }

    Component {
        id: dial

        Item {
            PanDial {
                anchors.centerIn: parent
                width: linearDial ? Math.min(parent.width - 8, 4.6 * root.em) : height
                height: 3.1 * root.em
                enabled: false
                stored: -0.4
                example: true
                design: root.choice.value
                tint: Theme.accentInk
                opacity: 1
            }
        }
    }

    Component {
        id: lowerTabs

        PreviewLowerPanel { tabLook: root.choice.value }
    }

    Component {
        id: lowerFold

        PreviewLowerPanel { foldLook: root.choice.value }
    }

    Component {
        id: timeline

        PreviewTimeline {
            mode: root.choice.value
            labels: 0
            compact: true
            played: true
            framed: false
        }
    }
}
