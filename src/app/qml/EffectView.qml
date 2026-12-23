// SPDX-License-Identifier: AGPL-3.0-or-later
// The full view of an effect (ADR-0413): its header, then its parameters as
// knobs in the groups of its kind (effectSections()). The expert sections
// are folded until opened, and made only then; a section not at its
// defaults shows a mark and a reset, one undo step. An equaliser shows its
// curve over them (EqView, ADR-0424), a compressor its levels and its transfer
// curve (CompressorView, ADR-0442), a saturation its curve and harmonics
// (SaturationView, ADR-0444), a reverb its decay and tail (ReverbView,
// ADR-0446), a delay its repeats (DelayView, ADR-0446), a limiter its levels and
// ceiling (LimiterView, ADR-0449), a transient shaper its followers and
// response (TransientView), a utility its image and lows (UtilityView), a
// multiband its bands, crossovers and gain reduction (MultibandView, ADR-0450)
// and a capture's or a cabinet's block the files it plays (CaptureView, CabinetView).
// The graph stays over the knobs, which scroll under it; in a short view the
// graph takes the room there is and scrolls away with them.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    property bool inspector: false
    /// It is in a sheet of its own, which its header closes (EffectSheet).
    property bool inSheet: false
    signal closed()
    /// The track's hue, or the accent on a bus.
    property color tint: Theme.accent
    /// What the knobs are drawn in: faint while the effect is off.
    readonly property color ink: editor.openBypassed ? Theme.faint : tint
    /// The window's meters, and the point after the chain as they name it,
    /// for an equaliser's spectra.
    property MeterHub meters: null
    property string chainPoint
    /// The files of the rig, for a capture's or a cabinet's view (ADR-0441).
    property RigFiles files: null

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("%1, all its values").arg(root.editor.openName)

    EffectHeader {
        id: header

        objectName: "effectViewHeader"
        visible: !root.inspector
        height: visible ? implicitHeight : 0
        width: parent.width
        editor: root.editor
        tint: root.tint
        inSheet: root.inSheet
        onClosed: root.closed()
    }

    /// What is left under the header.
    readonly property real room: Math.max(0, height - header.height)
    /// Too little of it to keep a graph in sight over a row of knobs.
    readonly property bool cramped: room < 240
    readonly property real graphMost: Math.max(120, room)

    /// A graph's height: its share of the room between `least` and `most`, and
    /// never more than there is.
    function graphHeight(least: real, most: real, share: real): real {
        return Math.min(graphMost, Math.max(least, Math.min(most, room * share)));
    }

    Item {
        id: graphSlot

        y: header.height
        width: parent.width
        height: root.cramped ? 0 : graphs.height
    }

    // The graph of the open effect: over the knobs, or in what scrolls with
    // them in a short view.
    Item {
        id: graphs

        parent: root.cramped ? body.contentItem : graphSlot
        width: root.width
        height: curveLoader.height + compressorLoader.height + saturationLoader.height
                + reverbLoader.height + delayLoader.height + limiterLoader.height
                + transientLoader.height + utilityLoader.height + multibandLoader.height
                + captureLoader.height + cabinetLoader.height

        // An equaliser's curve, made only while one is open.
        Loader {
            id: curveLoader

            objectName: "eqViewLoader"
            width: graphs.width
            height: active ? root.graphHeight(150, 340, 0.62) : 0
            active: root.editor.openKind === "eq"
            visible: active
            sourceComponent: EqView {
                objectName: "eqView"
                editor: root.editor
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A compressor's levels and curve, made only while one is open.
        Loader {
            id: compressorLoader

            objectName: "compressorViewLoader"
            width: graphs.width
            height: active ? root.graphHeight(150, 260, 0.5) : 0
            active: root.editor.openKind === "compressor"
            visible: active
            sourceComponent: CompressorView {
                objectName: "compressorView"
                editor: root.editor
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A saturation's curve and harmonics, made only while one is open.
        Loader {
            id: saturationLoader

            objectName: "saturationViewLoader"
            width: graphs.width
            // The room the splits' display takes comes on top, while the sound is split.
            height: active ? root.graphHeight(170, 260, 0.5)
                             + (item !== null ? item.splitsRoom : 0)
                           : 0
            active: root.editor.openKind === "saturation"
            visible: active
            sourceComponent: SaturationView {
                objectName: "saturationView"
                editor: root.editor
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A reverb's decay and tail, made only while one is open.
        Loader {
            id: reverbLoader

            objectName: "reverbViewLoader"
            width: graphs.width
            height: active ? root.graphHeight(170, 260, 0.5) : 0
            active: root.editor.openKind === "reverb"
            visible: active
            sourceComponent: ReverbView {
                objectName: "reverbView"
                editor: root.editor
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A delay's repeats, made only while one is open.
        Loader {
            id: delayLoader

            objectName: "delayViewLoader"
            width: graphs.width
            height: active ? root.graphHeight(170, 260, 0.5) : 0
            active: root.editor.openKind === "delay"
            visible: active
            sourceComponent: DelayView {
                objectName: "delayView"
                editor: root.editor
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A limiter's levels and ceiling, made only while one is open.
        Loader {
            id: limiterLoader

            objectName: "limiterViewLoader"
            width: graphs.width
            height: active ? root.graphHeight(150, 260, 0.5) : 0
            active: root.editor.openKind === "limiter"
            visible: active
            sourceComponent: LimiterView {
                objectName: "limiterView"
                editor: root.editor
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A transient shaper's followers and response, made only while one is open.
        Loader {
            id: transientLoader

            objectName: "transientViewLoader"
            width: graphs.width
            height: active ? root.graphHeight(170, 260, 0.5) : 0
            active: root.editor.openKind === "transient-shaper"
            visible: active
            sourceComponent: TransientView {
                objectName: "transientView"
                editor: root.editor
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A utility's image and lows, made only while one is open.
        Loader {
            id: utilityLoader

            objectName: "utilityViewLoader"
            width: graphs.width
            height: active ? root.graphHeight(170, 260, 0.5) : 0
            active: root.editor.openKind === "utility"
            visible: active
            sourceComponent: UtilityView {
                objectName: "utilityView"
                editor: root.editor
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A capture's file and what it is, made only while one is open.
        Loader {
            id: captureLoader

            objectName: "captureViewLoader"
            width: graphs.width
            height: active ? Math.min(root.graphMost,
                                     Math.max(120, Math.min(item ? item.implicitHeight : 200,
                                                            root.room * 0.62))) : 0
            active: root.editor.openKind === "capture" && root.files !== null
            visible: active
            sourceComponent: CaptureView {
                objectName: "captureView"
                editor: root.editor
                files: root.files
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A cabinet's responses and their curves, made only while one is open.
        Loader {
            id: cabinetLoader

            objectName: "cabinetViewLoader"
            width: graphs.width
            height: active ? Math.min(root.graphMost,
                                     Math.max(120, Math.min(item ? item.implicitHeight : 200,
                                                            root.room * 0.62))) : 0
            active: root.editor.openKind === "cabinet" && root.files !== null
            visible: active
            sourceComponent: CabinetView {
                objectName: "cabinetView"
                editor: root.editor
                files: root.files
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }

        // A multiband's bands and crossovers, made only while one is open.
        Loader {
            id: multibandLoader

            objectName: "multibandViewLoader"
            width: graphs.width
            height: active ? root.graphHeight(150, 260, 0.55) : 0
            active: root.editor.openKind === "multiband"
            visible: active
            sourceComponent: MultibandView {
                objectName: "multibandView"
                editor: root.editor
                meters: root.meters
                chainPoint: root.chainPoint
                tint: root.tint
            }
        }
    }

    Flickable {
        id: body

        objectName: "effectViewBody"
        y: header.height + graphSlot.height
        width: parent.width
        height: Math.max(0, parent.height - y)
        contentWidth: width
        contentHeight: sections.y + sections.height + 10
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        // Drags turn knobs; the wheel over a knob turns it, elsewhere
        // scrolls.
        interactive: false

        ScrollBar.vertical: Scroll {}

        Flow {
            id: sections

            x: 10
            y: (root.cramped ? graphs.height : 0) + 6
            width: body.width - 20
            spacing: 10

            // The macros of the card, here too: pointing at one lights the
            // knobs it moves (ADR-0417).
            Rectangle {
                objectName: "effectViewMacros"
                visible: root.editor.openMacros.length > 0
                width: macroRow.width + 16
                height: macroRow.height + 16
                radius: Theme.radiusCard
                color: "transparent"
                border.width: 1
                border.color: Theme.line
                Accessible.role: Accessible.Grouping
                Accessible.name: qsTr("Macros")

                MacroKnobs {
                    id: macroRow

                    x: 8
                    y: 8
                    editor: root.editor
                    macros: root.editor.openMacros
                    tint: root.ink
                }
            }

            Repeater {
                model: root.editor.openSections

                delegate: Rectangle {
                    id: section

                    required property int index
                    required property var modelData

                    readonly property bool expert: modelData.expert
                    property bool folded: expert
                    readonly property bool atDefaults: {
                        // Compiled, a value a binding only reads is no dependency of it: each
                        // binding here uses the one it runs again for.
                        return root.editor.openValues.length >= 0 && root.editor.sectionAtDefaults(index);
                    }

                    objectName: "effectSection"
                    width: Math.max(titleRow.implicitWidth + 16, knobsLoader.width + 16)
                    height: titleRow.height + (knobsLoader.active ? knobsLoader.height + 8 : 0) + 8
                    radius: Theme.radiusCard
                    color: "transparent"
                    border.width: 1
                    border.color: Theme.line
                    Accessible.role: Accessible.Grouping
                    Accessible.name: modelData.title.length > 0 ? modelData.title
                                                                : root.editor.openName

                    Row {
                        id: titleRow

                        x: 4
                        y: 4
                        height: 28
                        spacing: 2

                        IconButton {
                            objectName: "effectSectionFold"
                            visible: section.expert
                            anchors.verticalCenter: parent.verticalCenter
                            implicitWidth: Theme.toolSmall
                            implicitHeight: Theme.toolSmall
                            iconPath: section.folded ? Icons.chevronRight : Icons.chevronDown
                            tip: section.folded ? qsTr("Show %1").arg(section.modelData.title)
                                                : qsTr("Hide %1").arg(section.modelData.title)
                            onClicked: section.folded = !section.folded
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            leftPadding: section.expert ? 0 : 6
                            rightPadding: 4
                            text: section.modelData.title
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontSmall
                            font.weight: Font.DemiBold
                            color: Theme.inkSoft
                        }
                        // The mark of values moved from their defaults.
                        Rectangle {
                            objectName: "effectSectionMark"
                            visible: !section.atDefaults
                            anchors.verticalCenter: parent.verticalCenter
                            width: 6
                            height: 6
                            radius: 3
                            color: root.tint
                            Accessible.ignored: true
                        }
                        // Made only while there is something to reset: an
                        // EQ's view has two dozen sections, most untouched.
                        Loader {
                            active: !section.atDefaults
                            visible: active
                            anchors.verticalCenter: parent.verticalCenter
                            sourceComponent: IconButton {
                                objectName: "effectSectionReset"
                                implicitWidth: Theme.toolSmall
                                implicitHeight: Theme.toolSmall
                                iconPath: Icons.undo
                                tip: qsTr("Reset %1").arg(section.modelData.title)
                                onClicked: root.editor.resetSection(section.index)
                            }
                        }
                    }

                    Loader {
                        id: knobsLoader

                        x: 8
                        y: titleRow.y + titleRow.height + 4
                        active: !section.folded
                        visible: active
                        sourceComponent: Grid {
                            columns: Math.max(1, Math.min(root.inspector ? Math.floor((body.width - 36) / 82) : 6,
                                                         section.modelData.parameters.length))
                            columnSpacing: 6
                            rowSpacing: 8
                            // A name on two lines keeps its dial and value in
                            // line with its neighbours'.
                            verticalItemAlignment: root.inspector ? Grid.AlignBottom : Grid.AlignTop

                            Repeater {
                                model: section.modelData.parameters

                                delegate: Loader {
                                    id: control

                                    required property var modelData

                                    sourceComponent: modelData.unit === "switch" ? switchControl
                                                                                 : knobControl

                                    Component {
                                        id: knobControl

                                        Knob {
                                            objectName: "effectKnob"
                                            width: root.inspector ? 76 : implicitWidth
                                            editor: root.editor
                                            parameter: control.modelData
                                            value: root.editor.openValues[control.modelData.place] ?? 0
                                            tint: root.ink
                                            // What the macro under the pointer on
                                            // the card moves (ADR-0417).
                                            lit: root.editor.lit.indexOf(control.modelData.place) >= 0
                                        }
                                    }
                                    Component {
                                        id: switchControl

                                        Item {
                                            readonly property bool on: (root.editor.openValues[control.modelData.place]
                                                                        ?? 0) >= 0.5

                                            // As wide as its name takes, outside
                                            // the narrow inspector's columns.
                                            implicitWidth: root.inspector
                                                           ? 76 : Math.max(76, chip.implicitWidth)
                                            implicitHeight: 82

                                            Chip {
                                                id: chip

                                                objectName: "effectSwitch"
                                                anchors.centerIn: parent
                                                width: Math.min(implicitWidth, parent.width)
                                                text: control.modelData.name
                                                wraps: root.inspector
                                                fontSize: root.inspector ? Theme.fontCaption : Theme.fontBody
                                                on: parent.on
                                                onClicked: root.editor.commit(control.modelData.place,
                                                                              on ? 0 : 1)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Another effect opens at its top.
    Connections {
        target: root.editor
        function onOpenChanged() {
            body.contentY = 0;
        }
    }

    // The wheel scrolls the view where no knob takes it.
    WheelHandler {
        target: null
        onWheel: event => {
            const most = Math.max(0, body.contentHeight - body.height);
            body.contentY = Math.max(0, Math.min(most, body.contentY - event.angleDelta.y / 2));
        }
    }
}
