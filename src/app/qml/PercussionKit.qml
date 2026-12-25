// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property PercussionPane pane
    readonly property int preset: pane.preset
    // Both studio kits share a camera. The electronic kick sits on a tower.
    readonly property var targets: preset === 1 ? progressiveTargets : kitTargets
    readonly property int pieceCount: targets.length - 1 // The kick head and pedal share a stroke.
    readonly property real artWidth: preset === 1 ? 1660 : 1750
    readonly property real artHeight: preset === 1 ? 944 : 960
    readonly property real ratio: Math.max(0, Math.min(width / artWidth, height / artHeight))
    // Several physical cymbals can share one written stroke. Light only
    // the one that was struck, or the main cymbal on score playback.
    property int struck: -1
    onPresetChanged: struck = -1
    /// What is seen of the rim of the kick, in the art: the drums in front of
    /// it cover the rest.
    readonly property string kickRim: {
        const kick = targets.find(row => row[0] === 36);
        const front = targets.filter(row => row[7] > 0);
        const covered = (x, y) => front.some(([, cx, cy, rx, ry, , , deep]) => {
            const across = (x - cx) / rx;
            if (Math.abs(across) >= 1)
                return false;
            const bow = ry * Math.sqrt(1 - across * across);
            return y > cy - bow && y < cy + deep + bow;
        });
        let path = "";
        let on = false;
        for (let step = 0; step <= 180; ++step) {
            const turn = step * Math.PI / 90;
            const x = kick[1] + kick[3] * Math.cos(turn);
            const y = kick[2] + kick[4] * Math.sin(turn);
            const seen = !covered(x, y);
            if (seen)
                path += (on ? "L" : "M") + (x - kick[1] + kick[3]).toFixed(1) + " " + (y - kick[2] + kick[4]).toFixed(1);
            on = seen;
        }
        return path;
    }
    clip: true

    // In the coordinate system of each render: stroke, centre, radii, tilt,
    // layer and shell depth (-1 for a footboard). Keep artwork and targets
    // under the same uniform scale, including when the kit is mirrored.
    readonly property var kickPad: [36, 795, 640, 109, 106, 0, 0, 0]
    readonly property var kitTargets: [
        [49, 567, 127, 159, 48, 3, -1.8, 0],
        [36, 795, 624, 184, 178, 0, 0, 0],
        [36, 801, 832, 29, 60, 12, 4, -1],
        [38, 646, 515, 127, 47, 2, 2.02, 65],
        [41, 1328, 594, 189, 49, 0, 3.72, 255],
        [42, 422, 415, 129, 37, 0, 1.92, 0],
        [43, 1059, 515, 149, 36, 0, 2.17, 201],
        [45, 1004, 276, 111, 47, -5, 0.7, 124],
        [47, 761, 251, 102, 46, 0, 0.65, 113],
        [49, 323, 226, 144, 43, 4, -1.36, 0],
        [50, 542, 291, 91, 38, 5, 0.8, 105],
        [51, 1293, 395, 204, 63, -4, 1.06, 0],
        [52, 1427, 241, 184, 68, -9, -0.45, 0],
        [54, 199, 410, 84, 38, 5, 1.56, 0],
        [55, 810, 157, 80, 27, 2, -0.67, 0],
        [56, 1571, 470, 63, 41, -14, 2.59, 0],
        [57, 1084, 137, 174, 52, -2, -1.73, 0],
        [44, 448, 852, 29, 50, -15, 4, -1],
        [35, 537, 852, 29, 50, -14, 4, -1]
    ]
    readonly property var progressiveTargets: [
        [49, 386, 134, 113, 47, 3, -1.62, 0],
        [57, 609, 68, 128, 51, 2, -2.14, 0],
        [49, 879, 118, 143, 60, -1, -1.95, 0],
        [57, 1150, 72, 129, 52, -3, -2.32, 0],
        [59, 1505, 582, 138, 61, -4, 2.87, 0],
        [52, 285, 400, 133, 57, 6, 0.9, 0],
        [36, 818, 589, 179, 168, 0, 0, 0],
        [36, 826, 800, 29, 67, 9, 4, -1],
        [38, 680, 532, 116, 58, 1, 2.12, 59],
        [41, 1269, 667, 142, 55, 0, 3.54, 192],
        [42, 507, 469, 114, 49, 0, 2.59, 0],
        [43, 1067, 566, 129, 46, 0, 2.17, 174],
        [45, 1010, 285, 93, 53, -5, 0.75, 104],
        [47, 795, 248, 87, 51, 0, 0.94, 93],
        [49, 289, 257, 128, 55, 4, -0.62, 0],
        [50, 599, 312, 73, 42, 5, 0.71, 81],
        [51, 1307, 464, 164, 74, -3, 2.1, 0],
        [52, 1368, 323, 154, 63, -8, 0.32, 0],
        [54, 251, 537, 85, 42, 6, 2.44, 0],
        [55, 515, 220, 76, 33, 2, -0.9, 0],
        [56, 1543, 445, 58, 40, -12, 2.88, 0],
        [57, 1239, 209, 143, 60, -3, -1.16, 0],
        [44, 536, 829, 29, 60, -16, 4, -1],
        [35, 623, 829, 29, 60, -16, 4, -1]
    ]

    Image {
        anchors.fill: parent
        source: root.preset === 1 ? "qrc:/percussion/stage.jpg" : "qrc:/percussion/studio.jpg"
        fillMode: Image.PreserveAspectCrop
        mipmap: true
    }
    Item {
        id: frame
        anchors.centerIn: parent
        width: root.artWidth * root.ratio
        height: root.artHeight * root.ratio
        transform: Scale { origin.x: frame.width / 2; xScale: root.pane.mirrored ? -1 : 1 }

        Image {
            anchors.fill: parent
            z: -5
            source: root.preset === 2 ? "qrc:/percussion/electronic.png"
                : root.preset === 1 ? "qrc:/percussion/progressive.png" : "qrc:/percussion/kit.png"
            mipmap: true
        }
        Repeater {
            model: root.targets
            DrumTarget {
                required property int index
                required property var modelData
                readonly property var face: root.preset === 2 && code === 36 && !pedal
                    ? root.kickPad : modelData
                readonly property bool primary: code === 36 ||
                    (root.targets[root.struck]?.[0] === code ? index === root.struck
                        : !root.targets.some((row, i) => row[0] === code && i > index))
                code: modelData[0]
                x: face[1] * root.ratio - width / 2
                y: face[2] * root.ratio - faceHeight / 2
                z: modelData[6]
                width: 2 * face[3] * root.ratio + Math.abs(slant)
                faceHeight: 2 * face[4] * root.ratio
                // The pad rim projects about 19% of the head radius below the mesh.
                height: faceHeight + (modelData[7] <= 0 ? 0
                    : root.preset === 2 ? width * 0.095 : modelData[7] * root.ratio)
                tilt: modelData[5]
                pedal: modelData[7] < 0
                rimSeen: code === 36 && !pedal && root.preset !== 2 ? root.kickRim : ""
                artScale: root.ratio
                text: code === 44 ? root.pane.editor.label(44) : root.pane.pieceTitle(code)
                labels: root.pane.labels && root.ratio > 0.32 && (!pedal || code !== 36)
                leftHanded: root.pane.mirrored
                // The kick is its head: its pedal is only pressed.
                readonly property bool shows: primary && !(pedal && code === 36)
                selected: shows && root.pane.targetOf(root.pane.variation) === code
                lit: shows && root.pane.litPieces.includes(code)
                upcoming: shows && root.pane.nextPieces.includes(code)
                onStrike: stroke => {
                    root.struck = index;
                    const useSelected = stroke === code && selected && !pedal;
                    root.pane.play(useSelected ? root.pane.variation : stroke);
                }
            }
        }
    }
}
