// SPDX-License-Identifier: AGPL-3.0-or-later
pragma Singleton
import QtQuick

// 24-unit paths for the rig's view selectors and canvas tools.
QtObject {
    readonly property string quick: "M13.5 2 4.3 13.2h6.9L10.3 22 20 10.2h-7.5L13.5 2Z"
    readonly property string pedals: "M3.3 3.8h5.3q1.4 0 1.4 1.5v13.4q0 1.5-1.4 1.5H3.3q-1.4 0-1.4-1.5V5.3q0-1.5 1.4-1.5ZM4.8 7.7h2.3M6 16h.1M15.4 3.8h5.3q1.4 0 1.4 1.5v13.4q0 1.5-1.4 1.5h-5.3q-1.4 0-1.4-1.5V5.3q0-1.5 1.4-1.5Zm1.5 3.9h2.3M18 16h.1"
    readonly property string free: "M3 4h7v6H3zM14 2h7v11h-7zM3 14h7v7H3zM14 17h7v4h-7z"
    readonly property string catalog: "M3 4h4v16H3zM10 4h3v16h-3zM15 5l3.5-1 3.6 15.2-3.5.8zM3 8h4M10 15h3"
    readonly property string direct: "M3 16v-4a9 9 0 0 1 18 0v4m-18 2v-3q0-2 2-2h2v7H5q-2 0-2-2zm18 0v-3q0-2-2-2h-2v7h2q2 0 2-2z"
    readonly property string arrange: "M2 9h5v6H2zM10 6h5v12h-5zM18 9h4v6h-4zM2 3h20M2 21h20"
    readonly property string restore: "M3 4v6h6M3 10a9 9 0 1 1 1 7M12 7v5l4 2"
    readonly property string grid: "M5 5h.3M12 5h.3M19 5h.3M5 12h.3M12 12h.3M19 12h.3M5 19h.3M12 19h.3M19 19h.3"
    readonly property string expand: "M8 3H3v5m13-5h5v5M3 16v5h5m8 0h5v-5"
    readonly property string collapse: "M3 8h5V3m8 0v5h5M8 21v-5H3m18 0h-5v5"
    readonly property string grip: "M9 5h.2m5.8 0h.2M9 12h.2m5.8 0h.2M9 19h.2m5.8 0h.2"
    readonly property string chip: "M5 5h14v14H5zM9 9h6v6H9zM2 9h3m-3 6h3m14-6h3m-3 6h3M9 2v3m6-3v3M9 19v3m6-3v3"
    readonly property string plug: "M5 3v6m4-6v6M3 9h8v1a4 4 0 1 1-8 0zM7 14v2a5 5 0 0 0 10 0v-3m-3-4a3 3 0 1 0 6 0V6h-6zM17 6V3"
    readonly property string power: "M12 2v10M6.5 5.5a9 9 0 1 0 11 0"
    readonly property string reset: "M4 4v6h6M4 10a8.6 8.6 0 1 1 .8 7"
    readonly property string copy: "M9 9h11v12H9zM5 15H3V3h11v2"
    readonly property string sliders: "M3 6h4m4 0h10M3 12h10m4 0h4M3 18h4m4 0h10M7 4h4v4H7zM13 10h4v4h-4zM7 16h4v4H7z"
    readonly property string amp: "M2 5h20v14H2zM2 13h20M6 16h.1M10 16h.1M14 16h.1M18 16h.1"
    readonly property string compressor: "M2 17h4l7-10h9M2 7h4l7 10h9"
    readonly property string cabinet: "M3 3h18v18H3zM10 8a2 2 0 1 1-4 0 2 2 0 1 1 4 0m8 0a2 2 0 1 1-4 0 2 2 0 1 1 4 0m-8 8a2 2 0 1 1-4 0 2 2 0 1 1 4 0m8 0a2 2 0 1 1-4 0 2 2 0 1 1 4 0"
    readonly property string reverb: "M2 12h1m3-8v16m4-14v12m4-10v8m4-6v4m4-3v2"
    readonly property string delay: "M3 18V5h3v13m5 0V9h3v9m5 0v-5h3v5"
    readonly property string overdrive: "M2 16h4l4-9h5l4 9h3"

    /// The amplifier circuits, in core's order, with what each plays and its
    /// picture; and the captures' pictures.
    readonly property var circuits: ["Chime", "Edge", "Roar", "Bloom", "Forge"]
    readonly property var circuitHints: [qsTr("Clean"), qsTr("Light crunch"), qsTr("Classic crunch"), qsTr("Lead"), qsTr("High gain")]
    readonly property var captures: ["American Clean", "British Lead", "Modern High Gain", "Vintage Crunch"]
    readonly property var captureSkins: ["american", "british", "modern", "sunset"]

    /// Which of the captures' pictures goes with a file of this name.
    function artwork(file: string): int {
        const f = file.toLowerCase();
        if (f.includes("vintage") || f.includes("crunch") || f.includes("sunset"))
            return 3;
        if (f.includes("modern") || f.includes("high gain") || f.includes("metal"))
            return 2;
        if (f.includes("british") || f.includes("lead"))
            return 1;
        return 0;
    }

    /// The name to put over the one painted on that picture; empty where it is
    /// already the right one.
    function plate(title: string): string {
        return title.startsWith(captures[artwork(title)]) ? "" : title;
    }
    /// The picture of a capture of a pedal.
    function pedalSkin(title: string): string {
        return skin(title.toLowerCase().includes("fuzz") ? "fuzz" : "overdrive");
    }

    /// The picture of a block of `kind`, but an amplifier's and a capture's,
    /// which have several.
    function skin(kind: string): string {
        switch (kind) {
        case "compressor":
            return "comp";
        case "utility":
        case "volume":
        case "octaver":
            return "boost";
        case "eq":
        case "gate":
        case "limiter":
            return "eq";
        case "saturation":
        case "distortion":
        case "fuzz":
            return "red";
        case "tremolo":
        case "phaser":
            return "trem";
        case "chorus":
        case "flanger":
        case "rotary":
            return "chorus";
        case "delay":
        case "reverb":
        case "cabinet":
            return kind;
        case "overdrive":
            return "pedal";
        case "input":
        case "output":
            return "jack";
        default:
            return "filter";
        }
    }

    readonly property color amber: "#ffbf67"
    readonly property color mint: "#65f0cb"
    readonly property color silver: "#c5cfd5"
    readonly property color edge: "#373f46"
    readonly property color well: "#0f1215"
    readonly property color panel: "#1a1e22"
}
