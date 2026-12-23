// SPDX-License-Identifier: AGPL-3.0-or-later
// The open effect's drawing and nothing else (ADR-0484): what its full view
// draws, without its numbers, edge to edge in a dark well. Its handles move the
// effect as in the full view; the one under the pointer and its knob light
// together (`touched`, `lit`).
import QtQuick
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
        "reverb": reverbView, "delay": delayView, "saturation": saturationView,
        "transient-shaper": transientView, "utility": utilityView
    })
    /// It has a drawing, not only its picture.
    readonly property bool draws: view.item?.draws ?? view.sourceComponent !== null

    color: Theme.desk
    radius: Theme.radiusCard
    clip: true

    Loader {
        id: view
        anchors.fill: parent
        opacity: root.editor.openBypassed ? 0.45 : 1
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
