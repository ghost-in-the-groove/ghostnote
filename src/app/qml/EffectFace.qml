// SPDX-License-Identifier: AGPL-3.0-or-later
// The open effect's drawing and nothing else (ADR-0484): what its full view
// draws, without its numbers, edge to edge in a dark well. Its handles move the
// effect as in the full view; the one under the pointer and its knob light
// together (`touched`, `lit`). Not enabled, in a tile that only shows it, a
// saturation is the wave it bends and a utility the fan it opens.
import QtQuick
import QtQuick.Shapes
import Ghostnote.App

Rectangle {
    id: root

    required property EffectEditor editor
    property MeterHub meters: null
    property string chainPoint
    property color tint: Theme.accent
    /// The parameter whose handle is lit, -1 for none.
    property int lit: -1
    /// The parameter of the handle under the pointer, -1 for none.
    readonly property int touched: view.item?.touchedPlace ?? -1
    /// The equaliser's bands, while it is one.
    readonly property var bands: view.item?.bands ?? null
    readonly property var views: ({
        "eq": eqView, "compressor": compressorView, "limiter": limiterView, "multiband": multibandView,
        "reverb": reverbView, "delay": delayView, "saturation": enabled ? saturationView : waveSketch,
        "transient-shaper": transientView, "utility": enabled ? utilityView : fanSketch
    })
    /// It has a drawing, not only its picture.
    readonly property bool draws: view.item?.draws ?? view.sourceComponent !== null

    readonly property color line: editor.openBypassed ? Theme.gauge : tint

    color: Theme.desk
    radius: Theme.radiusCard
    clip: true

    Loader {
        id: view
        anchors.fill: parent
        opacity: root.editor.openBypassed ? 0.75 : 1
        sourceComponent: root.editor.open < 0 ? null : root.views[root.editor.openKind] ?? shapeView
    }
    Binding {
        target: view.item
        property: "litHandle"
        value: root.lit
        when: view.item !== null
    }
    // Nothing to draw: what it is.
    Icon {
        anchors.centerIn: parent
        visible: root.editor.open >= 0 && !root.draws
        width: Math.min(48, parent.height * 0.6)
        height: width
        path: Icons.effect(root.editor.openKind)
        color: Theme.faint
    }

    Component {
        id: waveSketch
        Shape {
            id: wave
            property int litHandle: -1 // no handle to light
            preferredRendererType: Shape.CurveRenderer
            /// A cycle and a half as it goes in, or as `bent` leaves it.
            function cycle(bent: var): var {
                const outs = [];
                for (let i = 0; i <= 60; ++i)
                    outs.push(bent(0.9 * Math.sin(i / 20 * Math.PI)));
                const most = Math.max(0.01, ...outs.map(Math.abs));
                const reach = Math.max(0, height / 2 - 8);
                return outs.map((out, i) => Qt.point(i / 60 * width, height / 2 - out / most * reach));
            }
            SaturationEditor {
                id: sat
                editor: root.editor
            }
            ShapePath {
                strokeColor: Qt.alpha(Theme.inkSoft, 0.35)
                strokeWidth: 1.5
                fillColor: "transparent"
                PathPolyline { path: wave.cycle(x => x) }
            }
            ShapePath {
                strokeColor: root.line
                strokeWidth: 2
                fillColor: "transparent"
                joinStyle: ShapePath.RoundJoin
                // What the curve is told by, read for the binding to follow it.
                PathPolyline { path: sat.top > 0 && sat.drive > -999 && sat.style >= 0 ? wave.cycle(x => sat.outputAt(x)) : [] }
            }
        }
    }
    Component {
        id: fanSketch
        Shape {
            id: fan
            property int litHandle: -1 // no handle to light
            preferredRendererType: Shape.CurveRenderer
            readonly property real reach: Math.max(4, Math.min(width / 2 - 6, height - 14))
            readonly property point foot: Qt.point(width / 2, height / 2 + reach / 2)
            /// Half the angle it opens: nothing in mono, all of it at twice as wide.
            readonly property real half: util.mono ? 1.5 : Math.max(1.5, Math.min(1, util.width / 200) * 88)
            UtilityEditor {
                id: util
                editor: root.editor
            }
            component Ray: ShapePath {
                property real across: 0
                strokeColor: Theme.line
                strokeWidth: 1
                startX: fan.foot.x
                startY: fan.foot.y
                PathLine {
                    x: fan.foot.x + across * fan.reach
                    y: fan.foot.y - Math.sqrt(1 - across * across) * fan.reach
                }
            }
            Ray { across: -0.7071 }
            Ray { across: 0 }
            Ray { across: 0.7071 }
            ShapePath {
                strokeColor: Theme.line
                strokeWidth: 1
                fillColor: "transparent"
                PathAngleArc {
                    centerX: fan.foot.x
                    centerY: fan.foot.y
                    radiusX: fan.reach
                    radiusY: fan.reach
                    startAngle: 180
                    sweepAngle: 180
                }
            }
            ShapePath {
                strokeWidth: -1
                fillColor: Qt.alpha(root.line, 0.3)
                startX: fan.foot.x
                startY: fan.foot.y
                PathAngleArc {
                    centerX: fan.foot.x
                    centerY: fan.foot.y
                    radiusX: fan.reach * 0.72
                    radiusY: fan.reach * 0.72
                    startAngle: 270 - fan.half
                    sweepAngle: 2 * fan.half
                    moveToStart: false
                }
            }
            ShapePath {
                strokeColor: root.line
                strokeWidth: 2.5
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                PathAngleArc {
                    centerX: fan.foot.x
                    centerY: fan.foot.y
                    radiusX: fan.reach * 0.72
                    radiusY: fan.reach * 0.72
                    startAngle: 270 - fan.half
                    sweepAngle: 2 * fan.half
                }
            }
        }
    }
    Component {
        id: eqView
        EqView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
    Component {
        id: compressorView
        CompressorView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
    Component {
        id: limiterView
        LimiterView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
    Component {
        id: multibandView
        MultibandView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
    Component {
        id: reverbView
        ReverbView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
    Component {
        id: delayView
        DelayView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
    Component {
        id: saturationView
        SaturationView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
    Component {
        id: transientView
        TransientView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
    Component {
        id: utilityView
        UtilityView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
    Component {
        id: shapeView
        ShapeView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: true
        }
    }
}
