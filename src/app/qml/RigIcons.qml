// SPDX-License-Identifier: AGPL-3.0-or-later
pragma Singleton
import QtQuick

// 24-unit paths for the rig's view selectors and canvas tools.
QtObject {
    readonly property string quick: "M14 2 3 14h8l-1 8 11-13h-8z"
    readonly property string pedals: "M3 4h7v16H3zM14 4h7v16h-7zM5 8h3m8 0h3M6.5 16h.1m10.9 0h.1"
    readonly property string free: "M3 4h7v6H3zM14 3h7v10h-7zM4 14h6v7H4zM14 17h6v4h-6z"
    readonly property string catalog: "M3 4h4v16H3zM3 9h4M10 4h3v16h-3zM15 5l3-1 4 15-3 1z"
    readonly property string direct: "M3 16v-4a9 9 0 0 1 18 0v4m-18 2v-3q0-2 2-2h2v7H5q-2 0-2-2zm18 0v-3q0-2-2-2h-2v7h2q2 0 2-2z"
    readonly property string arrange: "M2 9h5v6H2zM10 6h5v12h-5zM18 9h4v6h-4zM2 3h20M2 21h20"
    readonly property string restore: "M3 4v6h6M3 10a9 9 0 1 1 1 7M12 7v5l4 2"
    readonly property string grid: "M5 5h.3M12 5h.3M19 5h.3M5 12h.3M12 12h.3M19 12h.3M5 19h.3M12 19h.3M19 19h.3"
    readonly property string expand: "M8 3H3v5m13-5h5v5M3 16v5h5m8 0h5v-5"
    readonly property string collapse: "M3 8h5V3m8 0v5h5M8 21v-5H3m18 0h-5v5"
    readonly property string grip: "M9 5h.2m5.8 0h.2M9 12h.2m5.8 0h.2M9 19h.2m5.8 0h.2"
    readonly property color mint: "#65f0cb"
    readonly property color silver: "#c5cfd5"
    readonly property color edge: "#373f46"
    readonly property color well: "#0f1215"
    readonly property color panel: "#1a1e22"
}
