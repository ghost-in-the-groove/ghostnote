// SPDX-License-Identifier: AGPL-3.0-or-later
// The drawing of the open effect's kind, made while one of that kind is open:
// the same over the knobs of its full view and, `compact`, alone in a tile
// (EffectFace). A kind without one, and a block that plays files while there
// are none to ask, has no `sourceComponent`.
import QtQuick
import Ghostnote.App

Loader {
    id: root

    required property EffectEditor editor
    /// The window's meters, and the point after the chain as they name it.
    property MeterHub meters: null
    property string chainPoint
    /// The files of the rig, for a capture's or a cabinet's view (ADR-0441).
    property RigFiles files: null
    property color tint: Theme.accent
    /// The drawing without its numbers.
    property bool compact: false
    readonly property string kind: editor.openKind
    readonly property var views: ({
        "eq": eqView, "compressor": compressorView, "limiter": limiterView, "multiband": multibandView,
        "reverb": reverbView, "delay": delayView, "saturation": saturationView,
        "transient-shaper": transientView, "utility": utilityView,
        "capture": files ? captureView : undefined, "cabinet": files ? cabinetView : undefined
    })

    sourceComponent: views[kind] ?? null

    Component {
        id: eqView
        EqView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: root.compact
        }
    }
    Component {
        id: compressorView
        CompressorView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: root.compact
        }
    }
    Component {
        id: limiterView
        LimiterView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: root.compact
        }
    }
    Component {
        id: multibandView
        MultibandView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: root.compact
        }
    }
    Component {
        id: reverbView
        ReverbView {
            objectName: "reverbView"
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: root.compact
        }
    }
    Component {
        id: delayView
        DelayView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: root.compact
        }
    }
    Component {
        id: saturationView
        SaturationView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: root.compact
        }
    }
    Component {
        id: transientView
        TransientView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: root.compact
        }
    }
    Component {
        id: utilityView
        UtilityView {
            editor: root.editor
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
            compact: root.compact
        }
    }
    Component {
        id: captureView
        CaptureView {
            objectName: "captureView"
            editor: root.editor
            files: root.files
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
        }
    }
    Component {
        id: cabinetView
        CabinetView {
            objectName: "cabinetView"
            editor: root.editor
            files: root.files
            meters: root.meters
            chainPoint: root.chainPoint
            tint: root.tint
        }
    }
}
