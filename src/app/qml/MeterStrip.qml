// SPDX-License-Identifier: AGPL-3.0-or-later
// The meters at the end of the effects' strip (ADR-0413): the shown chain's
// point and the master, each its level and true peak held, its momentary
// loudness and its stereo correlation, on the one decibel scale, with the
// short-term loudness and the true peak held in words. They read the
// window's MeterHub while they show, and nothing while hidden.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property MeterHub hub
    /// The shown chain's point ("track:2", "reverb", "delay"); empty, or
    /// "master", for the master's alone.
    property string point
    /// The shown chain as the window names it: the track's name, "Reverb bus".
    property string pointName
    /// The track's hue, or the accent on a bus.
    property color tint: Theme.accent

    /// Room for the words under the bars.
    readonly property bool roomy: height >= 132
    /// The bars' height, the correlation's strip under them included.
    readonly property real barsHeight: Math.max(0, height - bars.y - (roomy ? words.height + 6 : 0))
    /// The meters it shows: the chain's, then the master's.
    readonly property var meters: {
        const master = {
            point: "master",
            name: qsTr("Master"),
            tint: Theme.accent
        };
        if (point.length === 0 || point === "master")
            return [master];
        return [{
                point: root.point,
                name: root.pointName,
                tint: root.tint
            }, master];
    }

    /// A level in dB in words, "–" for nothing.
    function decibels(value: real): string {
        return isFinite(value) ? value.toFixed(1) : "–";
    }

    implicitWidth: scaleColumn.width + 6 + meterRow.width
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Meters")

    // The decibel scale the bars stand on, its labels on its left, and the
    // words' names under it.
    Item {
        id: scaleColumn

        width: 30
        height: parent.height

        DecibelScale {
            // Not `scale`: inside the labels' delegate, an item's own scale
            // property is found before this id, and the labels stood at NaN.
            id: decibelScale

            objectName: "meterScale"
            x: parent.width - width
            y: bars.y
            width: 5
            height: Math.max(0, root.barsHeight - 8)
            colour: Theme.faint
        }
        FontMetrics {
            id: numberMetrics

            font.pixelSize: Theme.fontCaption - 1
        }
        Repeater {
            // Every 12 dB in a short meter, every labelled tick in a tall one,
            // and no two numbers on top of one another: where the room is
            // short, every other one, from the top.
            model: {
                const gap = Math.ceil(numberMetrics.height) + 1;
                const kept = [];
                let last = -gap;
                for (const tick of decibelScale.ticks) {
                    if (!tick.labelled || (decibelScale.height < 220 && tick.decibels % 12 !== 0)
                            || tick.at - last < gap)
                        continue;
                    kept.push(tick);
                    last = tick.at;
                }
                return kept;
            }

            delegate: PlainLabel {
                required property var modelData

                objectName: "meterScaleLabel"
                x: 0
                width: scaleColumn.width - decibelScale.width - 2
                y: decibelScale.y + modelData.at - height / 2
                horizontalAlignment: Text.AlignRight
                text: modelData.label
                font.pixelSize: Theme.fontCaption - 1
                color: Theme.inkSoft
                Accessible.ignored: true
            }
        }
        Column {
            visible: root.roomy
            y: words.y
            width: parent.width

            PlainLabel {
                width: parent.width
                horizontalAlignment: Text.AlignRight
                text: qsTr("LUFS")
                font.pixelSize: Theme.fontCaption - 1
                color: Theme.inkSoft
                Accessible.ignored: true
            }
            PlainLabel {
                width: parent.width
                horizontalAlignment: Text.AlignRight
                text: qsTr("dBTP")
                font.pixelSize: Theme.fontCaption - 1
                color: Theme.inkSoft
                Accessible.ignored: true
            }
        }
    }

    Item {
        id: bars

        y: 18
    }
    Item {
        id: words

        y: bars.y + root.barsHeight + 6
        height: 30
    }

    Row {
        id: meterRow

        x: scaleColumn.width + 6
        height: parent.height
        spacing: 8

        Repeater {
            model: root.meters

            delegate: Item {
                id: column

                required property var modelData

                objectName: "levelMeterColumn"
                width: 40
                height: meterRow.height
                Accessible.role: Accessible.Indicator
                Accessible.name: !meter.live
                                 ? qsTr("%1: silent").arg(modelData.name)
                                 : qsTr("%1: short-term loudness %2 LUFS, true peak %3 dBTP, correlation %4")
                                   .arg(modelData.name)
                                   .arg(root ? root.decibels(meter.shortTerm) : "–")
                                   .arg(root ? root.decibels(meter.truePeakHeld) : "–")
                                   .arg(meter.correlation.toFixed(2))

                PlainLabel {
                    width: parent.width
                    height: 16
                    horizontalAlignment: Text.AlignHCenter
                    text: column.modelData.name
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontCaption
                    color: Theme.inkSoft
                    Accessible.ignored: true
                }
                LevelMeter {
                    id: meter

                    objectName: "levelMeter"
                    x: (parent.width - width) / 2
                    y: bars.y
                    width: 22
                    height: root.barsHeight
                    hub: root.hub
                    point: column.modelData.point
                    colour: column.modelData.tint
                    loudness: Qt.alpha(column.modelData.tint, 0.55)
                    hot: Theme.danger
                    hold: Theme.ink
                    track: Qt.alpha(Theme.ink, 0.08)
                }
                Column {
                    visible: root.roomy
                    y: words.y
                    width: parent.width

                    PlainLabel {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: root ? root.decibels(meter.shortTerm) : "–"
                        font.pixelSize: Theme.fontCaption
                        font.features: {
                            "tnum": 1
                        }
                        color: Theme.ink
                        Accessible.ignored: true
                    }
                    PlainLabel {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: root ? root.decibels(meter.truePeakHeld) : "–"
                        font.pixelSize: Theme.fontCaption
                        font.features: {
                            "tnum": 1
                        }
                        color: meter.truePeakHeld > 0 ? Theme.dangerInk : Theme.ink
                        Accessible.ignored: true
                    }
                }
            }
        }
    }
}
