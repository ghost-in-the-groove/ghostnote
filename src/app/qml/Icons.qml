// SPDX-License-Identifier: AGPL-3.0-or-later
// The interface's icons: one family of line drawings on a 24 x 24 grid, drawn
// by Icon with round ends at one width. Each is an SVG path; `play`, `pause`
// and `towards` are filled.
pragma Singleton
import QtQuick
import Ghostnote.App

QtObject {
    readonly property string strokeOpen: "M3 12a9 9 0 1 1 18 0a9 9 0 1 1-18 0Z"
    readonly property string strokeHalf: strokeOpen + " M6 18L18 6"
    readonly property string strokePedal: "M3 16L18 5l2 3L6 19H3ZM3 21H21M6 17l-2-2"
    readonly property string strokeDiamond: "M4 12L12 4L20 12L12 20Z"
    readonly property string strokeHead: "M5 15C3 9 15 3 19 9C22 15 9 21 5 15Z"
    readonly property string strokeGrid: "M3 3h7v7H3z M14 3h7v7h-7z M3 14h7v7H3z M14 14h7v7h-7z"
    readonly property string strokeList: "M4 5h2v2H4zM10 6h10M4 11h2v2H4zM10 12h10M4 17h2v2H4zM10 18h10"
    readonly property string strokeListen: "M3 16v-4a9 9 0 0 1 18 0v4M3 12h3q1 0 1 1v6q0 1-1 1H5q-2 0-2-2ZM21 12h-3q-1 0-1 1v6q0 1 1 1h1q2 0 2-2Z"
    readonly property string strokeEdit: "M4 16L16 4q1-1 2 0l2 2q1 1 0 2L8 20l-5 1ZM14 6l4 4"
    readonly property string hiHat: "M12 2V22M2 10Q12 4 22 10H2ZM2 13H22Q12 18 2 13ZM6 21l6-4 6 4"
    readonly property string drumShell: "M2 8C2 2 22 2 22 8V17Q12 23 2 17ZM2 8Q12 15 22 8 M6 10v8M17 11v8"
    readonly property string referenceNote: "M2.5 9.25H6L10.5 5.5V18.5L6 14.75H2.5Z M18 15.5V5.75C18.6 8 21.5 8.25 21.5 11 M18 15.5C18 13 13 14 13 16.5S18 18 18 15.5Z M14.5 16.4L16.5 15.6"
    /// The rows of a list, roomy and close together.
    readonly property string rowsRoomy: "M4 4.5H20V10H4ZM4 14H20V19.5H4Z"
    readonly property string rowsTight: "M4 5H20M4 9.7H20M4 14.3H20M4 19H20"
    readonly property string gear: "M10 2H14L14.6 4.6L16 5.2L18.3 3.9L21 6.7L19.6 9L20.2 10.3L22 10.6V14L19.7 14.6L19 16L20.2 18.4L17.6 21L15.3 19.5L14 20L13.5 22H10L9.5 19.8L8 19.1L5.8 20.3L3.2 17.6L4.5 15.3L4 14L2 13.5V10L4.4 9.4L5 8L3.8 5.7L6.5 3.1L8.7 4.5L9.6 4Z M15.5 12A3.5 3.5 0 1 1 8.5 12A3.5 3.5 0 1 1 15.5 12Z"

    /// The panels, each known by its shape (ADR-0488, ADR-0499), drawn by
    /// TabIcon: `line` is stroked, `bold` with a thicker line, `solid` filled,
    /// and `lit` is the piece that lights while the panel is open.
    readonly property var tabs: ({
        "note-effects": {
            line: "M9.4 16.6V3.6",
            solid: "M2.82 18.96A3.7 2.8 -20 1 1 9.78 16.44A3.7 2.8 -20 1 1 2.82 18.96Z",
            lit: "M16.1 5A1.3 1.3 0 1 1 18.7 5A1.3 1.3 0 1 1 16.1 5ZM14.6 11.6H20.4H14.6ZM14.6 16.4L20.4 18.6L14.6 20.8L20.4 18.6Z"
        },
        "sight": {
            line: "M3 8.4C5.6 4.2 8.6 2.6 12 2.6S18.4 4.2 21 8.4C18.4 12.6 15.4 14.2 12 14.2S5.6 12.6 3 8.4ZM3.4 17.9H20.6M3.4 21.4H20.6",
            lit: "M10.1 8.4A1.9 1.9 0 1 1 13.9 8.4A1.9 1.9 0 1 1 10.1 8.4Z"
        },
        "song": {
            line: "M6.2 2.8H17.8Q20 2.8 20 5V19Q20 21.2 17.8 21.2H6.2Q4 21.2 4 19V5Q4 2.8 6.2 2.8ZM8 13.4H16M8 17H13",
            lit: "M8.8 6.6H15.2Q16 6.6 16 7.4V8.6Q16 9.4 15.2 9.4H8.8Q8 9.4 8 8.6V7.4Q8 6.6 8.8 6.6Z"
        },
        "track": {
            line: "M4.6 18.2C2.4 20 3.2 22.2 6 21.6C10.6 20.6 13.8 14.4 18 14.4C21.6 14.4 21.8 18 19.6 21.6",
            lit: "M5.52 15.52L5.81 13.84L10.06 9.60L12.60 12.14L8.36 16.39L6.68 16.68Z",
            bold: "M13.88 8.32L15.71 6.49M18.68 3.52L18.75 3.45"
        },
        // Each wave goes and comes back the same way, so that it has no inside.
        "tuner": {
            line: "M9 2.6V11Q9 14 12 14Q15 14 15 11V2.6M12 14V21.4",
            lit: "M5.4 4.4Q3 7.4 5.4 10.4Q3 7.4 5.4 4.4ZM18.6 4.4Q21 7.4 18.6 10.4Q21 7.4 18.6 4.4Z"
        },
        "chat": {
            line: "M17 7.6V5.8Q17 3.8 15 3.8H5Q3 3.8 3 5.8V11.6Q3 13.6 5 13.6V17L8 13.9",
            lit: "M13 11.2H19Q21 11.2 21 13.2V15.8Q21 17.8 19 17.8V20.6L15.8 17.8H13Q11 17.8 11 15.8V13.2Q11 11.2 13 11.2Z"
        },
        "tracks": {
            line: "M4.2 3.6H11.2Q12.4 3.6 12.4 4.8V6.4Q12.4 7.6 11.2 7.6H4.2Q3 7.6 3 6.4V4.8Q3 3.6 4.2 3.6ZM4.2 16.4H7.4Q8.6 16.4 8.6 17.6V19.2Q8.6 20.4 7.4 20.4H4.2Q3 20.4 3 19.2V17.6Q3 16.4 4.2 16.4ZM13.8 16.4H19.8Q21 16.4 21 17.6V19.2Q21 20.4 19.8 20.4H13.8Q12.6 20.4 12.6 19.2V17.6Q12.6 16.4 13.8 16.4Z",
            lit: "M7.6 10H19.8Q21 10 21 11.2V12.8Q21 14 19.8 14H7.6Q6.4 14 6.4 12.8V11.2Q6.4 10 7.6 10Z"
        },
        "piano-roll": {
            line: "M4.4 3.4H9.6Q11 3.4 11 4.8V19.2Q11 20.6 9.6 20.6H4.4Q3 20.6 3 19.2V4.8Q3 3.4 4.4 3.4Z",
            lit: "M15.2 4H20Q21 4 21 5V6.4Q21 7.4 20 7.4H15.2Q14.2 7.4 14.2 6.4V5Q14.2 4 15.2 4ZM15.2 10.3H16.8Q17.8 10.3 17.8 11.3V12.7Q17.8 13.7 16.8 13.7H15.2Q14.2 13.7 14.2 12.7V11.3Q14.2 10.3 15.2 10.3ZM18.2 16.6H20Q21 16.6 21 17.6V19Q21 20 20 20H18.2Q17.2 20 17.2 19V17.6Q17.2 16.6 18.2 16.6Z",
            solid: "M3 6.9H8V10.3H3ZM3 13.7H8V17.1H3Z"
        },
        "fretboard": {
            line: "M4 6H21M4 12H21M4 18H21M12.6 6V18",
            lit: "M5.5 12A2.7 2.7 0 1 1 10.9 12A2.7 2.7 0 1 1 5.5 12ZM14.3 6A2.7 2.7 0 1 1 19.7 6A2.7 2.7 0 1 1 14.3 6Z",
            bold: "M3.8 4.6V19.4"
        },
        "keyboard": {
            line: "M4.6 4.6H19.4Q21 4.6 21 6.2V17.8Q21 19.4 19.4 19.4H4.6Q3 19.4 3 17.8V6.2Q3 4.6 4.6 4.6ZM9 13V19.4M15 13V19.4",
            lit: "M7.2 4.6H10.8V12.6H7.2ZM13.2 4.6H16.8V12.6H13.2Z"
        },
        "bars": {
            line: "M7 5.2H10M14 5.2H17M3 7H7V20H3ZM17 7H21V15H17Z",
            lit: "M10 7H14V17.4H10Z"
        },
        "flute": {
            line: "M3 18L18 3L21 6L6 21ZM5.6 15.4L8.6 18.4M15.4 5.6L18.4 8.6",
            lit: "M8.8 13.6L10.4 12L12 13.6L10.4 15.2ZM12 10.4L13.6 8.8L15.2 10.4L13.6 12Z"
        },
        "saxophone": {
            line: "M2.6 5.4Q6 1.6 8.4 5L13 15.6Q14.4 18.6 16 15.8L18 11M4.6 5.2L10.4 18.6Q14.4 25 18.6 17.4L20.8 12M16 8.4L22 11.2",
            lit: "M7.6 10.6L10.6 9.4L11.6 11.8L8.6 13Z"
        },
        "clarinet": {
            line: "M4 18L8 12L17 3L21 7L12 16L6 20ZM3 21L6 18M10 10.4L13.6 14",
            lit: "M12.6 9L14.2 7.4L16.6 9.8L15 11.4Z"
        },
        "trumpet": {
            line: "M2 11H12Q17 11 21 6V18Q17 13 12 13H4M4 13Q2 18 7 18H13Q17 18 16 14M2 9.6V12.4",
            lit: "M5.4 6.4H7V11H5.4ZM9.2 6.4H10.8V11H9.2ZM13 6.4H14.6V10.6H13Z"
        },
        "voice": {
            line: "M5 10V11A7 7 0 0 0 19 11V10M12 18V22M8 22H16",
            lit: "M8.4 5A3.6 3.6 0 0 1 15.6 5V11A3.6 3.6 0 0 1 8.4 11Z"
        },
        "percussion": {
            line: "M3.6 10.4V16.2C3.6 21 20.4 21 20.4 16.2V10.4M13.6 8.4L20.6 2.8M10.4 8.4L5.4 3.2",
            lit: "M3.6 10.4A8.4 3.1 0 1 1 20.4 10.4A8.4 3.1 0 1 1 3.6 10.4Z"
        },
        "rig": {
            line: "M5 3H19Q20.4 3 20.4 4.4V7.2Q20.4 8.6 19 8.6H5Q3.6 8.6 3.6 7.2V4.4Q3.6 3 5 3ZM4.6 11H19.4Q21 11 21 12.6V19.4Q21 21 19.4 21H4.6Q3 21 3 19.4V12.6Q3 11 4.6 11ZM8 5.8h.1M12 5.8h.1M16 5.8h.1",
            lit: "M9.3 16A2.7 2.7 0 1 1 14.7 16A2.7 2.7 0 1 1 9.3 16Z"
        },
        "effects": {
            line: "M5.4 3.6V20.4M12 3.6V20.4M18.6 3.6V20.4",
            lit: "M4 13.2H6.8Q7.9 13.2 7.9 14.3V16.1Q7.9 17.2 6.8 17.2H4Q2.9 17.2 2.9 16.1V14.3Q2.9 13.2 4 13.2ZM10.6 5.6H13.4Q14.5 5.6 14.5 6.7V8.5Q14.5 9.6 13.4 9.6H10.6Q9.5 9.6 9.5 8.5V6.7Q9.5 5.6 10.6 5.6ZM17.2 10.4H20Q21.1 10.4 21.1 11.5V13.3Q21.1 14.4 20 14.4H17.2Q16.1 14.4 16.1 13.3V11.5Q16.1 10.4 17.2 10.4Z"
        }
    })

    // Lower panel tabs and tools.
    readonly property string trackList: "M3 6H5M3 12H5M3 18H5M9 6H21M9 12H17M9 18H19"
    readonly property string keyboardKeys: "M3 5H21V19H3ZM9 13V19M15 13V19M8 5V13H10V5M14 5V13H16V5"
    readonly property string effectSliders: "M6 4V12M6 16V20M4 12H8V16H4ZM12 4V7M10 7H14V11H10ZM12 11V20M18 4V13M16 13H20V17H16ZM18 17V20"
    readonly property string foldNotes: "M12 2V9M8.5 5.5L12 9L15.5 5.5M4 12H20M12 22V15M8.5 18.5L12 15L15.5 18.5"
    readonly property string muteRecording: "M3 9H7L12 5V19L7 15H3ZM16 10L21 15M21 10L16 15"
    readonly property string attachRecording: "M12 15V3.5 M7 8.5L12 3.5L17 8.5 M4 14V18Q4 20 6 20H18Q20 20 20 18V14"
    readonly property string humanize: "M11.5 7.5a3.5 3.5 0 1 1-7 0a3.5 3.5 0 1 1 7 0 M2 20V19A6 6 0 0 1 12 14.47 M19 16V4L22 6.5 M19 16A2.5 2 0 1 1 14 16A2.5 2 0 1 1 19 16"
    readonly property string quantize: "M4.4 3V21M21.4 12H15.6M18 9.2L15.2 12L18 14.8M5.6 9H10.4Q11.6 9 11.6 10.2V13.8Q11.6 15 10.4 15H5.6Q4.4 15 4.4 13.8V10.2Q4.4 9 5.6 9Z"

    // The piano roll of a fretted instrument (ADR-0487).
    readonly property string pick: "M12 21.5C9.6 21.5 2.8 10.6 2.8 6.7C2.8 3.9 7.2 2.8 12 2.8S21.2 3.9 21.2 6.7C21.2 10.6 14.4 21.5 12 21.5Z"
    // A thin string, one that sounds and a thick one.
    readonly property string strings: "M2.5 4.5H21.5M2.5 11.5Q12 5 21.5 11.5Q12 18 2.5 11.5ZM2.5 18.6H21.5M2.5 20H21.5"
    readonly property string drumPieces: "M4 11V17A8 3.4 0 0 0 20 17V11M20 11A8 3.4 0 1 1 4 11A8 3.4 0 1 1 20 11M8 13.8V20M16 13.8V20M13 9.5L21 2.5M10.5 9.5L4 3.5"
    readonly property string handPosition: "M7.6 13.2V6.6A1.45 1.45 0 0 1 10.5 6.6V11.4M10.5 11V4.4A1.45 1.45 0 0 1 13.4 4.4V11M13.4 11.2V5.4A1.45 1.45 0 0 1 16.3 5.4V12M16.3 12V8A1.45 1.45 0 0 1 19.2 8V14.4A7 7 0 0 1 12.2 21.4C9 21.4 7.6 19.8 6.2 17.4L3.7 13.2A1.45 1.45 0 0 1 6.2 11.7L7.6 13.8"
    // The signs of a down and an up stroke of the pick.
    readonly property string strokes: "M3 17V7H10.5V17M3 8.2H10.5M14 7L17.5 17L21 7"
    readonly property string pickDown: "M5.5 19V6H18.5V19M5.5 7.4H18.5"
    readonly property string pickUp: "M6 5L12 19L18 5"
    readonly property string songMap: "M8 4.5H16V19.5H8ZM2 9.5H4.8M3 15H5.4M10.7 10H13.3M11 14.5H13M18.8 8.5H21.5M19 14H22"
    readonly property string fitRows: "M4 3.5H20M4 20.5H20M12 7V17M8.5 10L12 6.5L15.5 10M8.5 14L12 17.5L15.5 14"
    readonly property string foldSide: "M12 7L7 12L12 17M18 7L13 12L18 17"
    readonly property string unfoldSide: "M6 7L11 12L6 17M12 7L17 12L12 17"
    // The lanes: the f of forte, left and right, a clipped wave, a recording.
    readonly property string dynamics: "M17.6 5.4C16.6 3.4 13.8 3.8 13.1 6.8L10.2 18C9.5 20.7 7 21.2 5.9 19.2M8.3 10H15.6"
    readonly property string pan: "M7.5 7L2.5 12L7.5 17ZM16.5 7L21.5 12L16.5 17ZM12 5V19"
    readonly property string drive: "M2 12L4 6.5H9L13.5 17.5H18.5L21 11M2.5 3.2H21.5M2.5 20.8H21.5"
    readonly property string recording: "M2.5 12H4M6 9V15M9 5.5V18.5M12 9V15M15 3.5V20.5M18 8V16M20.5 12H21.5"
    // The mouse, with the button in use filled.
    readonly property string mouseClick: "M6 9A6 6 0 0 1 18 9V15A6 6 0 0 1 6 15ZM6 10H18M12 3V10M7.6 8.6V7.6M9.1 8.6V5.8M10.5 8.6V4.8"
    readonly property string mouseRight: "M6 9A6 6 0 0 1 18 9V15A6 6 0 0 1 6 15ZM6 10H18M12 3V10M16.4 8.6V7.6M14.9 8.6V5.8M13.5 8.6V4.8"
    readonly property string mouseDrag: "M8 9.5A4 4 0 0 1 16 9.5V14.5A4 4 0 0 1 8 14.5ZM8 10.5H16M12 5.5V10.5M10 9.4V7.8M4.5 9L2 12L4.5 15M19.5 9L22 12L19.5 15"
    readonly property string mouseWheel: "M6 9A6 6 0 0 1 18 9V15A6 6 0 0 1 6 15ZM11.6 7V11M12.4 7V11"

    readonly property string tupletBracket: "M1 15 V9 H6 M18 9 H23 V15"

    // Files and history.
    readonly property string newSong: "M6.5 3.5 L13.5 3.5 L18.5 8.5 L18.5 19 Q18.5 20.5 17 20.5 L7 20.5 Q5.5 20.5 5.5 19 L5.5 4.5 Q5.5 3.5 6.5 3.5 Z M13.5 3.5 L13.5 8.5 L18.5 8.5 M12 11.5 L12 17 M9.25 14.25 L14.75 14.25"
    readonly property string open: "M3.5 7.5 Q3.5 6 5 6 L9.2 6 L11.2 8 L19 8 Q20.5 8 20.5 9.5 L20.5 17 Q20.5 18.5 19 18.5 L5 18.5 Q3.5 18.5 3.5 17 Z"
    readonly property string save: "M5.5 4.5 L15.5 4.5 L19.5 8.5 L19.5 18 Q19.5 19.5 18 19.5 L6 19.5 Q4.5 19.5 4.5 18 L4.5 5.5 Q4.5 4.5 5.5 4.5 Z M8 4.5 L8 9 L14.5 9 L14.5 4.5 M8 19.5 L8 14 L16 14 L16 19.5"
    readonly property string sun: "M12 7.4a4.6 4.6 0 1 0 .01 0M12 2.4v1.8M12 19.8v1.8M2.4 12h1.8M19.8 12h1.8M5.2 5.2l1.3 1.3M17.5 17.5l1.3 1.3M5.2 18.8l1.3-1.3M17.5 6.5l1.3-1.3"
    readonly property string moon: "M19.6 14.4A8 8 0 1 1 9.8 4.2 6.4 6.4 0 0 0 19.6 14.4Z"
    /// The lines of a page where the measures fall by themselves.
    readonly property string breakAuto: "M4 7H20M4 12H20M4 17H12"
    readonly property string undo: "M8.5 13.5 L4 9 L8.5 4.5 M4 9 L14 9 Q20 9 20 14.5 Q20 19.5 14.5 19.5 L11 19.5"
    readonly property string redo: "M15.5 13.5 L20 9 L15.5 4.5 M20 9 L10 9 Q4 9 4 14.5 Q4 19.5 9.5 19.5 L13 19.5"

    // The transport and practice.
    readonly property string toStart: "M6.5 6 L6.5 18 M18 6.5 L9.5 12 L18 17.5 Z"
    readonly property string play: "M8.5 5.5 L18.5 12 L8.5 18.5 Z"
    readonly property string pause: "M7.5 6 L10 6 L10 18 L7.5 18 Z M14 6 L16.5 6 L16.5 18 L14 18 Z"
    readonly property string stop: "M7 7 L17 7 L17 17 L7 17 Z"
    readonly property string loop: "M4.5 12 A5.5 5.5 0 0 1 10 6.5 L17.5 6.5 M15 4 L17.5 6.5 L15 9 M19.5 12 A5.5 5.5 0 0 1 14 17.5 L6.5 17.5 M9 15 L6.5 17.5 L9 20"
    readonly property string metronome: "M4 20 H20 M5.5 20 L9.5 4 H14.5 L15.6 8 M17 14 L18.5 20 M10.5 16 L19 5 M13 10 L16 12"
    /// The ring the number of clicks goes in, and with a four for where there
    /// is no measure to count.
    readonly property string countInRing: "M12 2.8A9.2 9.2 0 1 1 4 7.4"
    readonly property string countIn: countInRing + "M13.6 16V7.6L8.6 13.4H15.6"
    readonly property string tuning: "M6 4 V8 M12 4 V8 M18 4 V8 M6 12 V20 M12 12 V20 M18 12 V20 M4 8 H20 V12 H4 Z"
    readonly property string sound: "M4.5 9.5 L8 9.5 L12.5 5.5 L12.5 18.5 L8 14.5 L4.5 14.5 Z M15.5 9 Q17 12 15.5 15 M18 6.5 Q21 12 18 17.5"
    readonly property string tuner: tabs["tuner"].line + tabs["tuner"].lit

    // Panels and views.
    readonly property string chat: tabs["chat"].line + tabs["chat"].lit
    readonly property string panelLeft: "M4 6 Q4 4.5 5.5 4.5 L18.5 4.5 Q20 4.5 20 6 L20 18 Q20 19.5 18.5 19.5 L5.5 19.5 Q4 19.5 4 18 Z M9.5 4.5 L9.5 19.5 M6.25 8 L7.25 8 M6.25 11 L7.25 11"
    readonly property string panelRight: "M4 6 Q4 4.5 5.5 4.5 L18.5 4.5 Q20 4.5 20 6 L20 18 Q20 19.5 18.5 19.5 L5.5 19.5 Q4 19.5 4 18 Z M14.5 4.5 L14.5 19.5 M16.75 8 L17.75 8 M16.75 11 L17.75 11"
    readonly property string panelBottom: "M4 6 Q4 4.5 5.5 4.5 L18.5 4.5 Q20 4.5 20 6 L20 18 Q20 19.5 18.5 19.5 L5.5 19.5 Q4 19.5 4 18 Z M4 13.5 L20 13.5 M7 16.5 L11 16.5"
    /// The panels' own (ADR-0421): the piano roll (keys and notes), the
    /// instrument (a fretboard) and the chain of effects (a knob).
    readonly property string pianoRoll: "M4 4 H20 V20 H4 Z M9 4 V20 M4 9 H7 M4 15 H7 M12 15 H15 M14 11 H18 M12 7 H14"
    readonly property string fretboard: "M3 6 H21 V18 H3 Z M7 6 V18 M15 6 V18 M3 12 H21 M11 9 h.1"
    readonly property string knob: "M4.5 12 A7.5 7.5 0 1 1 19.5 12 A7.5 7.5 0 1 1 4.5 12 M12 12 L15.5 8.5"
    /// The guitar rig: an amp, with its row of knobs above a speaker.
    readonly property string rig: "M4 5.5 L20 5.5 L20 18.5 L4 18.5 Z M4 9 L20 9 M7.5 7.25 L7.5 7.25 M11 7.25 L11 7.25 M14.5 7.25 L14.5 7.25 M8.5 13.75 A3.5 3.5 0 1 1 15.5 13.75 A3.5 3.5 0 1 1 8.5 13.75"
    /// The board of a rig: blocks joined by a cable, and the strip it goes back to.
    readonly property string board: "M3.5 6.5 L9.5 6.5 L9.5 11.5 L3.5 11.5 Z M14.5 12.5 L20.5 12.5 L20.5 17.5 L14.5 17.5 Z M9.5 9 L12 9 L12 15 L14.5 15"
    /// The groups of a rig's blocks, in the order of BoardCategory: drive, dynamics,
    /// filter and wah, pitch, modulation, delay, reverb, amp, cabinet, utility; and
    /// the rig's input and output.
    readonly property var categories: [
        "M13 3.5 L6 13.5 L11.5 13.5 L10.5 20.5 L18 10 L12.5 10 Z",
        "M7 6 L12 10 L17 6 M7 18 L12 14 L17 18 M12 3 V9 M12 21 V15 M3 12 H6 M18 12 H21",
        "M4 4 V20 H20 M7 8 H11 C15 8 14 15 20 15",
        "M8 20 L8 5 M4.5 8.5 L8 5 L11.5 8.5 M16 4 L16 19 M12.5 15.5 L16 19 L19.5 15.5",
        "M3 12 C5 3 8 3 10 12 S15 21 17 12 Q19 5 21 8",
        "M5 18 L5 6 M10 18 L10 9 M15 18 L15 12 M20 18 L20 15",
        "M12 7.5 L12 16.5 M8.5 9.5 Q6.5 12 8.5 14.5 M15.5 9.5 Q17.5 12 15.5 14.5 M5.5 7 Q2.5 12 5.5 17 M18.5 7 Q21.5 12 18.5 17",
        "M4.5 6.5 L19.5 6.5 L19.5 17.5 L4.5 17.5 Z M8 10 L8 10 M12 10 L12 10 M16 10 L16 10 M8 14 L16 14",
        "M6 4.5 L18 4.5 L18 19.5 L6 19.5 Z M8.2 14.5 A3.8 3.8 0 1 1 15.8 14.5 A3.8 3.8 0 1 1 8.2 14.5 M12 8 L12 8",
        "M4 8 L20 8 M4 16 L20 16 M9 5.5 L9 10.5 M15 13.5 L15 18.5"
    ]
    readonly property string rigOutput: "M6 5.5 L6 18.5 M9.5 12 L20.5 12 M17 8 L21 12 L17 16"
    /// A panel taken into a window of its own, and put back in the main one.
    readonly property string popOut: "M13.5 4.5 L19.5 4.5 L19.5 10.5 M19.5 4.5 L11.5 12.5 M17.5 14 L17.5 18 Q17.5 19.5 16 19.5 L6 19.5 Q4.5 19.5 4.5 18 L4.5 8 Q4.5 6.5 6 6.5 L10 6.5"
    readonly property string popIn: "M19.5 4.5 L11.5 12.5 M11.5 7.5 L11.5 12.5 L16.5 12.5 M17.5 15 L17.5 18 Q17.5 19.5 16 19.5 L6 19.5 Q4.5 19.5 4.5 18 L4.5 8 Q4.5 6.5 6 6.5 L9 6.5"
    /// The whole song in view: two bar lines and arrows reaching them.
    readonly property string wholeSong: "M3 5 V19 M21 5 V19 M6 12 H18 M9 9 L6 12 L9 15 M15 9 L18 12 L15 15"
    /// Automation points between lane boundaries.
    readonly property string lanes: "M3 5H21V10H3ZM3 14H21V19H3ZM6 8L10 7L14 8.5L18 6.5M6 17.5H11V16H18"
    // The four ways to see the score: in pages or as one strip, down or across.
    readonly property string pageView: "M6.4 2.8H17.6Q19 2.8 19 4.2V13.4Q19 14.8 17.6 14.8H6.4Q5 14.8 5 13.4V4.2Q5 2.8 6.4 2.8ZM8.4 6.8H15.6M8.4 10.8H15.6M5 21.4V19.8Q5 18.4 6.4 18.4H17.6Q19 18.4 19 19.8V21.4"
    readonly property string pagesAcross: "M4.2 5H13.4Q14.8 5 14.8 6.4V17.6Q14.8 19 13.4 19H4.2Q2.8 19 2.8 17.6V6.4Q2.8 5 4.2 5ZM6.2 9.4H11.4M6.2 14.6H11.4M21.4 5H19.8Q18.4 5 18.4 6.4V17.6Q18.4 19 19.8 19H21.4"
    readonly property string continuousView: "M5 2.8V21.2M19 2.8V21.2M8.6 6.4H15.4M8.6 12H15.4M8.6 17.6H15.4"
    readonly property string continuousAcross: "M2.8 5H21.2M2.8 19H21.2M5.6 10H18.4M5.6 14H18.4M12 10V14"
    readonly property string zoomOut: "M15.5 10 A5.5 5.5 0 1 1 4.5 10 A5.5 5.5 0 1 1 15.5 10 M14 14 L20 20 M7.5 10 L12.5 10"
    readonly property string zoomIn: "M15.5 10 A5.5 5.5 0 1 1 4.5 10 A5.5 5.5 0 1 1 15.5 10 M14 14 L20 20 M7.5 10 L12.5 10 M10 7.5 L10 12.5"
    readonly property string allTracks: "M3.5 6 H5 M3.5 12 H5 M3.5 18 H5 M9 6 H20 M9 12 H16 M9 18 H19"
    readonly property string eye: "M3.5 12 C6 7.8 9 6.2 12 6.2 C15 6.2 18 7.8 20.5 12 C18 16.2 15 17.8 12 17.8 C9 17.8 6 16.2 3.5 12 Z M9.3 12 A2.7 2.7 0 1 0 14.7 12 A2.7 2.7 0 1 0 9.3 12"
    /// A track shown as notation: a note on a staff, its line broken where
    /// the head sits, as `tablature` breaks it for its number.
    readonly property string notation: "M3.5 5 L20.5 5 M3.5 12 L5.8 12 M14.6 12 L20.5 12 M3.5 19 L20.5 19 M7.09 13.06 A3.1 2.3 -20 1 1 12.91 10.94 A3.1 2.3 -20 1 1 7.09 13.06 Z M13 11.5 L13 2.5"
    /// A track shown as tablature: a fret number on a string.
    readonly property string tablature: "M3.5 5 L20.5 5 M3.5 19 L20.5 19 M3.5 12 L7 12 M17 12 L20.5 12 M14.5 8 L10.3 8 L9.9 11.7 C10.6 11.1 11.3 10.9 12.1 10.9 C13.6 10.9 14.6 12 14.6 13.4 C14.6 15 13.4 16 11.9 16 C10.9 16 10.1 15.6 9.6 14.9"
    /// Both: the note over the tablature's strings.
    readonly property string both: "M3.5 5.5 L8 5.5 M15 5.5 L20.5 5.5 M8.4 8.6 A2.6 1.9 -20 1 1 13.3 6.8 A2.6 1.9 -20 1 1 8.4 8.6 Z M13.4 7.3 L13.4 1.8 M3.5 13 L20.5 13 M3.5 17 L20.5 17 M3.5 21 L20.5 21"
    /// Three tablature strings with beamed stems below.
    readonly property string eyeOff: "M3.5 12 C6 7.8 9 6.2 12 6.2 C15 6.2 18 7.8 20.5 12 C18 16.2 15 17.8 12 17.8 C9 17.8 6 16.2 3.5 12 Z M9.3 12 A2.7 2.7 0 1 0 14.7 12 A2.7 2.7 0 1 0 9.3 12 M5 19 L19 5"

    // Entry.
    readonly property string trash: "M4.5 6.5 H19.5 M9 6.5 V4 H15 V6.5 M6 6.5 L7 18 Q7 20 9 20 H15 Q17 20 17 18 L18 6.5 M10 10 V16 M14 10 V16"
    readonly property string chord: "M12 8.5 C9 4.5 3.5 6.5 3.5 13 C3.5 19.5 9 21.5 12 17.5 M14.5 4.5 H20.5 L16.5 12"
    readonly property string text: "M6 7 L6 5.5 L18 5.5 L18 7 M12 5.5 L12 18.5 M9.5 18.5 L14.5 18.5"
    readonly property string lyrics: "M3 6H11.6M3 12H9.4M3 18H9.4M12.96 17.88A2.6 2 -20 1 1 17.84 16.12A2.6 2 -20 1 1 12.96 17.88ZM17.9 16V5L21.2 7.2"
    readonly property string measure: "M6.5 5 H3.5 V19 H6.5 M17.5 5 H20.5 V19 H17.5 M14.5 6 V15 C14.5 18.5 8.5 19.5 8.5 16 C8.5 13.5 12 12 14.5 13.5"
    readonly property string repeatStart: "M5.5 5 V19 M6.6 5 V19 M10.5 5 V19 M16 9.5 h.6 M16 14.5 h.6"
    readonly property string repeatEnd: "M18.5 5 V19 M17.4 5 V19 M13.5 5 V19 M7.4 9.5 h.6 M7.4 14.5 h.6"
    readonly property string doubleBar: "M9.5 5 L9.5 19 M14.5 5 L14.5 19"
    /// Two heads apart: what it is on goes left and right.
    readonly property string sideways: "M9 8 L5 12 L9 16 M15 8 L19 12 L15 16"
    readonly property string notesByClick: "M3.5 20.5 L4.5 16 L16 4.5 Q17.5 3 19.5 5 Q21 6.5 19.5 8 L8 19.5 Z M13.5 7 L17 10.5 M13 20 H20"

    // Note effects, each drawn as the score draws it.
    readonly property string tie: "M4.5 9.5 A2.3 1.8 0 1 0 9.1 9.5 A2.3 1.8 0 1 0 4.5 9.5 M14.9 9.5 A2.3 1.8 0 1 0 19.5 9.5 A2.3 1.8 0 1 0 14.9 9.5 M6.5 14.5 Q12 19.5 17.5 14.5"
    readonly property string deadNote: "M5 13 L12 20 M5 20 L12 13 V4"
    readonly property string letRing: "M9 14 V5 M9 14 C9 17 3 19 3 15.5 C3 13 7 12 9 13.5 M12 14 H14 M17 14 H21 V17"
    readonly property string harmonic: "M12 5.5 L18.5 12 L12 18.5 L5.5 12 Z"
    readonly property string ghostNote: "M8 5.5 Q4.5 12 8 18.5 M16 5.5 Q19.5 12 16 18.5 M9.8 12 A2.2 1.8 0 1 0 14.2 12 A2.2 1.8 0 1 0 9.8 12"

    // Bends and the whammy bar.
    readonly property string bend: "M3 19 L7 19 C11 19 12 15 12 6 M9 9 L12 6 L15 9"
    readonly property string bendRelease: "M2 19 L4 19 C7 19 8 14 8 6 M5.5 8.5 L8 6 L10.5 8.5 M8 6 L12 6 C15 6 16 12 16 19 M13.5 16.5 L16 19 L18.5 16.5"
    readonly property string prebend: "M12 20 L12 5 M8.5 8.5 L12 5 L15.5 8.5"
    readonly property string prebendRelease: "M7 20 L7 5 M4 8 L7 5 L10 8 M7 5 L10 5 C13 5 15 11 15 19 M12.5 16.5 L15 19 L17.5 16.5"
    readonly property string whammyDive: "M3 7 L8 7 L13 17 L21 17"
    readonly property string whammyDip: "M3 7 L8 7 L12 17 L16 7 L21 7"
    readonly property string whammyPredive: "M5 5 L5 17 L21 17"
    readonly property string whammyPrediveRelease: "M5 5 L5 17 L10 17 L16 7 L21 7"

    // Slides: into the note, to the next one, and out of it.
    readonly property string slideInBelow: "M3 19 L11 12 M13 12 A2.5 2.5 0 1 0 18 12 A2.5 2.5 0 1 0 13 12"
    readonly property string slideInAbove: "M3 5 L11 12 M13 12 A2.5 2.5 0 1 0 18 12 A2.5 2.5 0 1 0 13 12"
    readonly property string slide: "M2 16 A2.5 2.5 0 1 0 7 16 A2.5 2.5 0 1 0 2 16 M8.5 14.5 L15.5 9.5 M17 8 A2.5 2.5 0 1 0 22 8 A2.5 2.5 0 1 0 17 8"
    readonly property string slideLegato: "M2 18 A2.5 2.5 0 1 0 7 18 A2.5 2.5 0 1 0 2 18 M8.5 16.5 L15.5 11.5 M17 10 A2.5 2.5 0 1 0 22 10 A2.5 2.5 0 1 0 17 10 M4.5 13 Q11 3 19.5 5.5"
    readonly property string slideOutDown: "M6 12 A2.5 2.5 0 1 0 11 12 A2.5 2.5 0 1 0 6 12 M13 12 L21 19"
    readonly property string slideOutUp: "M6 12 A2.5 2.5 0 1 0 11 12 A2.5 2.5 0 1 0 6 12 M13 12 L21 5"

    // Vibrato and ornaments.
    readonly property string vibrato: "M3 12 C5 9 7 9 9 12 C11 15 13 15 15 12 C17 9 19 9 21 12"
    readonly property string vibratoWide: "M3 12 C5 5 7 5 9 12 C11 19 13 19 15 12 C17 5 19 5 21 12"

    // Dynamics, phrasing and lines.
    readonly property string crescendo: "M19 7 L5 12 L19 17"
    readonly property string diminuendo: "M5 7 L19 12 L5 17"
    readonly property string slur: "M4 13 Q12 4 20 13 M5 18 A1.6 1.2 0 1 0 8.2 18 A1.6 1.2 0 1 0 5 18 M15.8 18 A1.6 1.2 0 1 0 19 18 A1.6 1.2 0 1 0 15.8 18"

    // The beat: strums and tremolo picking.
    readonly property string strumDown: "M5 6 H13 M5 12 H13 M5 18 H13 M18 4 V20 M15 17 L18 20 L21 17"
    readonly property string strumUp: "M5 6 H13 M5 12 H13 M5 18 H13 M18 20 V4 M15 7 L18 4 L21 7"
    readonly property string tremolo8: "M5 15 L19 9"
    readonly property string tremolo16: "M5 12 L19 6 M5 18 L19 12"
    readonly property string tremolo32: "M5 10 L19 4 M5 15 L19 9 M5 20 L19 14"

    // Layout adjustments (ADR-0152), marked over the pages: room before a
    // beat added or taken (arrows from or to the beat), a measure looser or
    // tighter (arrows from or to its barlines), a system or page started, a
    // measure kept with the one before (two measures linked below).
    readonly property string roomMore: "M12 5 L12 19 M3 12 L9.5 12 M6 9 L3 12 L6 15 M14.5 12 L21 12 M18 9 L21 12 L18 15"
    readonly property string roomLess: "M12 5 L12 19 M3 12 L9.5 12 M6.5 9 L9.5 12 L6.5 15 M14.5 12 L21 12 M17.5 9 L14.5 12 L17.5 15"
    readonly property string looser: "M4 5 V19 M20 5 V19 M11 8 L7 12 L11 16 M13 8 L17 12 L13 16"
    readonly property string tighter: "M3 5 V19 M21 5 V19 M7 8 L10.5 12 L7 16 M17 8 L13.5 12 L17 16"
    readonly property string systemBreak: "M19 5 L19 11 Q19 14.5 15.5 14.5 L5 14.5 M9 10.5 L5 14.5 L9 18.5"
    readonly property string pageBreak: "M6 9 L6 3.5 L18 3.5 L18 9 M6 15 L6 20.5 L18 20.5 L18 15 M3.5 12 L5.5 12 M8.5 12 L10.5 12 M13.5 12 L15.5 12 M18.5 12 L20.5 12"
    readonly property string keepWith: "M10 7.4H7.4A4.6 4.6 0 0 0 7.4 16.6H10M14 7.4H16.6A4.6 4.6 0 0 1 16.6 16.6H14M8.4 12H15.6"

    // Small signs.
    readonly property string star: "M12 4 L14.4 9.2 L20 9.9 L15.9 13.7 L17 19.3 L12 16.5 L7 19.3 L8.1 13.7 L4 9.9 L9.6 9.2 Z"
    readonly property string warning: "M12 5 L20 19 L4 19 Z M12 10.5 L12 14.5 M12 16.6 L12 16.7"
    /// A MIDI plug: every General MIDI sound.
    readonly property string midi: "M12 3 A9 9 0 1 0 12 21 A9 9 0 1 0 12 3 Z M7.6 12.6 L7.6 12.7 M9.1 9 L9.1 9.1 M12 7.5 L12 7.6 M14.9 9 L14.9 9.1 M16.4 12.6 L16.4 12.7 M10 20.6 L10 18 L14 18 L14 20.6"
    readonly property string close: "M7 7 L17 17 M17 7 L7 17"
    /// Another line under those there are.
    readonly property string addTrack: "M4.2 3.8H15.2Q16.4 3.8 16.4 5V7.4Q16.4 8.6 15.2 8.6H4.2Q3 8.6 3 7.4V5Q3 3.8 4.2 3.8ZM4.2 12H8.6Q9.8 12 9.8 13.2V15.6Q9.8 16.8 8.6 16.8H4.2Q3 16.8 3 15.6V13.2Q3 12 4.2 12ZM17 12.4V20.4M13 16.4H21"
    readonly property string plus: "M12 6 L12 18 M6 12 L18 12"
    readonly property string minus: "M6 12 L18 12"
    readonly property string help: "M12 3.5 a8.5 8.5 0 1 0 0 17 a8.5 8.5 0 1 0 0 -17 M9.4 9.6 a2.6 2.6 0 1 1 3.9 2.3 c-0.9 0.5 -1.3 1 -1.3 1.9 M12 16.6 v0.2"
    readonly property string check: "M5.5 12.5 L10 17 L18.5 7.5"
    readonly property string search: "M10.5 4 A6.5 6.5 0 1 0 10.5 17 A6.5 6.5 0 1 0 10.5 4 Z M15.25 15.25 L20 20"
    readonly property string chevronDown: "M7 10 L12 15 L17 10"
    readonly property string chevronUp: "M7 14 L12 9 L17 14"
    /// A double-headed arrow across: the panel as wide as the window.
    /// The panel takes the whole height, and gives it back.
    /// What a panel's View button shows: what is over what.
    readonly property string layers: "M12 3.2L21 8.2L12 13.2L3 8.2ZM3.4 12.4L12 17.1L20.6 12.4M3.4 16.4L12 21.1L20.6 16.4"
    /// How tall the rows of a list are: shared out, low, medium and tall.
    readonly property var rowHeights: ["M3 5.4H12M3 12H12M3 18.6H12M18 4V20M15 7L18 4L21 7M15 17L18 20L21 17",
                                       "M3 4.4H21M3 9.4H21M3 14.6H21M3 19.6H21",
                                       "M3 3H21V7H3ZM3 10H21V14H3ZM3 17H21V21H3Z", "M3 3H21V10.4H3ZM3 13.6H21V21H3Z"]
    /// A value that goes in steps over the song.
    readonly property string changes: "M3 17H9V8H15V13H21"
    readonly property string fullHeight: "M12 4V20M8.5 7.5L12 4L15.5 7.5M8.5 16.5L12 20L15.5 16.5"
    readonly property string restore: "M4 4V10H10M5 9A8 8 0 1 1 5 16"
    /// The window, and the foot of it a panel fills.
    readonly property string window: "M5.2 3.4H18.8Q21 3.4 21 5.6V18.4Q21 20.6 18.8 20.6H5.2Q3 20.6 3 18.4V5.6Q3 3.4 5.2 3.4Z"
    function windowFoot(tall: real): string {
        return "M3 " + (20.6 - tall) + "H21V18.4Q21 20.6 18.8 20.6H5.2Q3 20.6 3 18.4Z";
    }
    readonly property string written: "M4 19.5L5 15.5L15.5 5Q17 3.8 18.8 5.4Q20.3 7 19 8.5L8.5 19ZM13.5 7L17 10.5"
    readonly property string played: "M3 12H5.5L8 6L11 18.5L14 3.5L16.5 15.5L18 12H21"
    readonly property string timeline: "M3 5V19M7 7.5H15M10 12H20M7 16.5H12"
    readonly property string table: "M3.5 5H20.5V19H3.5ZM3.5 9.7H20.5M3.5 14.3H20.5M9.5 5V19"
    readonly property string expandWidth: "M4 12 L20 12 M7.5 8.5 L4 12 L7.5 15.5 M16.5 8.5 L20 12 L16.5 15.5"
    readonly property string trackMarker: "M2 6 H22 L12 18 Z"
    /// The staves of several tracks under their bracket, in three strokes: with
    /// one track shown at a time the lower one fades.
    readonly property string stavesBracket: "M5.6 2.6 Q3.4 2.6 3.4 4.6 V19.4 Q3.4 21.4 5.6 21.4"
    readonly property string stavesUpper: "M7.8 4.2 H21 M7.8 6.8 H21 M7.8 9.4 H21"
    readonly property string stavesLower: "M7.8 14.6 H21 M7.8 17.2 H21 M7.8 19.8 H21"
    readonly property string trackDensity: "M3 5 H13 M3 12 H13 M3 19 H13 M16 3 L19 7 L22 3 M16 21 L19 17 L22 21"
    readonly property string chevronLeft: "M14 7 L9 12 L14 17"
    readonly property string chevronRight: "M10 7 L15 12 L10 17"
    /// On and off: an effect heard, or passed by (ADR-0413).
    readonly property string power: "M12 3.5 L12 11 M7.05 8.05 A7 7 0 1 0 16.95 8.05"
    /// What else an item does, in a menu: three dots.
    // Circles as small as the line is thick, so that they have no hole.
    readonly property string more: "M4.7 12A0.9 0.9 0 1 1 6.5 12A0.9 0.9 0 1 1 4.7 12ZM11.1 12A0.9 0.9 0 1 1 12.9 12A0.9 0.9 0 1 1 11.1 12ZM17.5 12A0.9 0.9 0 1 1 19.3 12A0.9 0.9 0 1 1 17.5 12Z"

    /// The tuner's arrow, filled: the way the note has to go.
    readonly property string towards: "M8 5.5 L17.5 12 L8 18.5 Z"

    /// Hearing the song without its effects (ADR-0484).
    readonly property string listen: "M7.2 9.6a4.8 4.8 0 0 1 9.6 0c0 3.6 -3.6 3.6 -3.6 7.2a2.4 2.4 0 0 1 -4.8 0M10.2 10.2a1.8 1.8 0 0 1 3.6 0"
    /// Where a bus takes what is sent to it.
    readonly property string route: "M4.8 5.4v13.2M8.4 12h11.4M16.2 7.8 20.4 12l-4.2 4.2"
    /// How a band of an equaliser bends the sound, by its shape's name.
    readonly property var bandShapes: ({
        "bell": "M2 16C8 16 8.7 7.3 12 7.3S16 16 22 16",
        "low-shelf": "M2 8H6C10.7 8 10.7 14.7 15.3 14.7H22",
        "high-shelf": "M2 14.7H8.7C13.3 14.7 13.3 8 18 8H22",
        "low-cut": "M2 18.7C6 18.7 6.7 9.3 11.3 9.3H22",
        "high-cut": "M2 9.3H12.7C17.3 9.3 18 18.7 22 18.7",
        "notch": "M2 8H7.3C10.7 8 10.7 18 12 18S13.3 8 16.7 8H22"
    })
    function bandShape(name: string): string {
        return bandShapes[name] ?? "";
    }
    /// The kinds of effect a chain holds, each by the shape of what it does.
    readonly property var effects: ({
        "eq": "M2.4 15.6h4.8l3 -8.4 3.6 10.8 2.4 -4.8H21.6",
        "compressor": "M3.6 20.4 12 10.8l8.4 -3M3.6 10.8h4.8",
        "limiter": "M3.6 6h16.8M3.6 19.2l4.8 -8.4 3.6 4.8 3.6 -9.6 4.8 9.6",
        "multiband": "M4.8 19.2V10.8M12 19.2V6M19.2 19.2v-6M8.4 3.6v16.8M15.6 3.6v16.8",
        "transient-shaper": "M3.6 19.2h2.4L8.4 4.8l3.6 9.6 3.6 2.4h4.8",
        "saturation": "M3.6 16.8c3.6 0 3.6 -9.6 8.4 -9.6s4.8 9.6 8.4 9.6",
        "overdrive": "M3.6 16.8c2.4 0 2.4 -9.6 6 -9.6h4.8c3.6 0 3.6 9.6 6 9.6",
        "distortion": "M3.6 16.8 7.2 7.2h4.8v9.6h4.8l3.6 -9.6",
        "fuzz": "M2.4 16.8l3.6 -9.6v9.6l3.6 -9.6v9.6l3.6 -9.6v9.6l3.6 -9.6v9.6l3.6 -9.6",
        "amp": "M3.6 4.8h16.8v14.4H3.6zM3.6 9h16.8M12 16.8a2.64 2.64 0 1 0 0 -5.28 2.64 2.64 0 0 0 0 5.28",
        "chorus": "M2.4 9.6c3.6 -4.8 6 4.8 9.6 0s6 4.8 9.6 0M2.4 15.6c3.6 -4.8 6 4.8 9.6 0s6 4.8 9.6 0",
        "flanger": "M2.4 12c2.4 -7.2 4.8 -7.2 7.2 0s4.8 7.2 7.2 0 3.6 -4.8 4.8 -2.4",
        "phaser": "M12 12a2.4 2.4 0 1 1 2.4 -2.4 6 6 0 1 1 -6 6 8.4 8.4 0 0 0 13.2 -6",
        "tremolo": "M3.6 9.6v4.8M7.2 6v12M10.8 9.6v4.8M14.4 6v12M18 9.6v4.8M21.6 10.8v2.4",
        "rotary": "M12 3.6a8.4 8.4 0 1 0 8.4 8.4M12 3.6l3.6 -1.8M12 3.6l2.4 3.6",
        "wah": "M3.6 16.8 18 7.2l2.4 3.6L7.2 19.2z",
        "reverb": "M3.6 19.2V4.8M7.8 19.2V8.4M12 19.2V11.4M16.2 19.2v-4.8M20.4 19.2v-2.4",
        "delay": "M3.6 4.8v14.4M9.6 8.4v7.2M15.6 10.2v3.6M21.6 11.4v1.2",
        "utility": "M12 18 4.8 6M12 18l7.2 -12M12 18V4.8",
        "volume": "M3.6 18 20.4 10.8v7.2z"
    })

    /// The icon of the effects of `kind` (EffectEditor's names).
    function effect(kind: string): string {
        return effects[kind] ?? knob;
    }

    // The paths are long and asked for every track at each edit: each is brought
    // over from C++ once.
    readonly property var instruments: ({})
    function instrument(name: string): string {
        return instruments[name] ?? (instruments[name] = TrackIcons.path(name));
    }
}
