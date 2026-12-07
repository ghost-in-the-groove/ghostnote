// SPDX-License-Identifier: AGPL-3.0-or-later
// The interface's icons: one family of line drawings on a 24 x 24 grid, drawn
// by Icon with round ends at one width. Each is an SVG path; `play`, `pause`
// and `towards` are filled.
pragma Singleton
import QtQuick

QtObject {
    // Files and history.
    readonly property string newSong: "M6.5 3.5 L13.5 3.5 L18.5 8.5 L18.5 19 Q18.5 20.5 17 20.5 L7 20.5 Q5.5 20.5 5.5 19 L5.5 4.5 Q5.5 3.5 6.5 3.5 Z M13.5 3.5 L13.5 8.5 L18.5 8.5 M12 11.5 L12 17 M9.25 14.25 L14.75 14.25"
    readonly property string open: "M3.5 7.5 Q3.5 6 5 6 L9.2 6 L11.2 8 L19 8 Q20.5 8 20.5 9.5 L20.5 17 Q20.5 18.5 19 18.5 L5 18.5 Q3.5 18.5 3.5 17 Z"
    readonly property string save: "M5.5 4.5 L15.5 4.5 L19.5 8.5 L19.5 18 Q19.5 19.5 18 19.5 L6 19.5 Q4.5 19.5 4.5 18 L4.5 5.5 Q4.5 4.5 5.5 4.5 Z M8 4.5 L8 9 L14.5 9 L14.5 4.5 M8 19.5 L8 14 L16 14 L16 19.5"
    readonly property string undo: "M8.5 13.5 L4 9 L8.5 4.5 M4 9 L14 9 Q20 9 20 14.5 Q20 19.5 14.5 19.5 L11 19.5"
    readonly property string redo: "M15.5 13.5 L20 9 L15.5 4.5 M20 9 L10 9 Q4 9 4 14.5 Q4 19.5 9.5 19.5 L13 19.5"

    // The transport and practice.
    readonly property string toStart: "M6.5 6 L6.5 18 M18 6.5 L9.5 12 L18 17.5 Z"
    readonly property string play: "M8.5 5.5 L18.5 12 L8.5 18.5 Z"
    readonly property string pause: "M7.5 6 L10 6 L10 18 L7.5 18 Z M14 6 L16.5 6 L16.5 18 L14 18 Z"
    readonly property string loop: "M4.5 12 A5.5 5.5 0 0 1 10 6.5 L17.5 6.5 M15 4 L17.5 6.5 L15 9 M19.5 12 A5.5 5.5 0 0 1 14 17.5 L6.5 17.5 M9 15 L6.5 17.5 L9 20"
    readonly property string metronome: "M8.5 20 L10.8 4 L13.2 4 L15.5 20 Z M6.5 20 L17.5 20 M12 16 L16.5 8"
    readonly property string countIn: "M12 21 A7.5 7.5 0 1 0 12 6 A7.5 7.5 0 1 0 12 21 Z M12 9.5 L12 13.5 L14.5 15 M9.5 3 L14.5 3 M12 3 L12 6 M18.5 6.5 L19.8 5.2"
    readonly property string tuning: "M7 4 L7 20 M12 4 L12 20 M17 4 L17 20 M4.5 9 L19.5 9"
    readonly property string sound: "M4.5 9.5 L8 9.5 L12.5 5.5 L12.5 18.5 L8 14.5 L4.5 14.5 Z M15.5 9 Q17 12 15.5 15 M18 6.5 Q21 12 18 17.5"
    readonly property string tuner:"M9 3 L9 10 Q9 14 12 14 Q15 14 15 10 L15 3 M12 14 L12 21"

    // Panels and views.
    readonly property string panelLeft: "M4 6 Q4 4.5 5.5 4.5 L18.5 4.5 Q20 4.5 20 6 L20 18 Q20 19.5 18.5 19.5 L5.5 19.5 Q4 19.5 4 18 Z M9.5 4.5 L9.5 19.5 M6.25 8 L7.25 8 M6.25 11 L7.25 11"
    readonly property string panelRight: "M4 6 Q4 4.5 5.5 4.5 L18.5 4.5 Q20 4.5 20 6 L20 18 Q20 19.5 18.5 19.5 L5.5 19.5 Q4 19.5 4 18 Z M14.5 4.5 L14.5 19.5 M16.75 8 L17.75 8 M16.75 11 L17.75 11"
    readonly property string panelBottom: "M4 6 Q4 4.5 5.5 4.5 L18.5 4.5 Q20 4.5 20 6 L20 18 Q20 19.5 18.5 19.5 L5.5 19.5 Q4 19.5 4 18 Z M4 13.5 L20 13.5 M7 16.5 L11 16.5"
    /// The whole song in view: two bar lines and arrows reaching them.
    readonly property string wholeSong: "M4 6 L4 18 M20 6 L20 18 M7 12 L17 12 M9.5 9.5 L7 12 L9.5 14.5 M14.5 9.5 L17 12 L14.5 14.5"
    /// Lanes stacked under one another.
    readonly property string lanes: "M4 6.5 L20 6.5 M4 12 L20 12 M4 17.5 L20 17.5 M7 4.5 L7 8.5 M13 10 L13 14 M10 15.5 L10 19.5"
    readonly property string pageView: "M7 3.5 L17 3.5 L17 10.5 L7 10.5 Z M7 13.5 L17 13.5 L17 20.5 L7 20.5 Z"
    readonly property string continuousView: "M7 3.5 L17 3.5 L17 20.5 L7 20.5 Z M10 8 L14 8 M10 12 L14 12 M10 16 L14 16"
    readonly property string zoomOut: "M15.5 10 A5.5 5.5 0 1 1 4.5 10 A5.5 5.5 0 1 1 15.5 10 M14 14 L20 20 M7.5 10 L12.5 10"
    readonly property string zoomIn: "M15.5 10 A5.5 5.5 0 1 1 4.5 10 A5.5 5.5 0 1 1 15.5 10 M14 14 L20 20 M7.5 10 L12.5 10 M10 7.5 L10 12.5"

    // Entry.
    readonly property string trash: "M5 7 L19 7 M10 7 L10 4.5 L14 4.5 L14 7 M7 7 L8 19.5 L16 19.5 L17 7 M10.5 10.5 L10.5 16 M13.5 10.5 L13.5 16"
    readonly property string chord: "M7 6 L7 20 M12 6 L12 20 M17 6 L17 20 M5 6 L19 6 M5 11 L19 11 M5 16 L19 16 M5 4 L19 4"
    readonly property string text: "M6 7 L6 5.5 L18 5.5 L18 7 M12 5.5 L12 18.5 M9.5 18.5 L14.5 18.5"
    readonly property string lyrics: "M9.5 6.5 A2.5 2.5 0 0 1 14.5 6.5 L14.5 11 A2.5 2.5 0 0 1 9.5 11 Z M6.5 11 A5.5 5.5 0 0 0 17.5 11 M12 16.5 L12 20 M9 20 L15 20"
    readonly property string measure: "M4 7 L4 17 M20 7 L20 17 M4 9.5 L20 9.5 M4 12 L20 12 M4 14.5 L20 14.5 M12 7 L12 17"
    readonly property string notesByClick: "M4.5 19.5 L5.5 15.5 L15.5 5.5 Q17 4 18.5 5.5 Q20 7 18.5 8.5 L8.5 18.5 Z M13.5 7.5 L16.5 10.5 M5.5 15.5 L8.5 18.5"

    // Note effects, each drawn as the score draws it.
    readonly property string tie: "M4.5 9.5 A2.3 1.8 0 1 0 9.1 9.5 A2.3 1.8 0 1 0 4.5 9.5 M14.9 9.5 A2.3 1.8 0 1 0 19.5 9.5 A2.3 1.8 0 1 0 14.9 9.5 M6.5 14.5 Q12 19.5 17.5 14.5"
    readonly property string deadNote: "M7.5 7.5 L16.5 16.5 M16.5 7.5 L7.5 16.5"
    readonly property string letRing: "M3.5 12 A2.6 2 0 1 0 8.7 12 A2.6 2 0 1 0 3.5 12 M11.5 12 L13.5 12 M15.5 12 L17.5 12 M19.5 12 L20.5 12 L20.5 15.5"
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
    readonly property string graceNote: "M8 18 A2.5 2 0 1 0 13 18 A2.5 2 0 1 0 8 18 M13 18 L13 5 Q16 7 17 10 M9 12 L17 7"

    // The beat: strums and tremolo picking.
    readonly property string strumDown: "M12 4 L12 20 M7 15 L12 20 L17 15"
    readonly property string strumUp: "M12 20 L12 4 M7 9 L12 4 L17 9"
    readonly property string tremolo8: "M7 14 L17 10"
    readonly property string tremolo16: "M7 11 L17 7 M7 17 L17 13"
    readonly property string tremolo32: "M7 8 L17 4 M7 13 L17 9 M7 18 L17 14"

    // Layout adjustments (ADR-0152), marked over the pages: room before a
    // beat added or taken (arrows from or to the beat), a measure looser or
    // tighter (arrows from or to its barlines), a system or page started, a
    // measure kept with the one before (a tie over its barline).
    readonly property string roomMore: "M12 5 L12 19 M3 12 L9.5 12 M6 9 L3 12 L6 15 M14.5 12 L21 12 M18 9 L21 12 L18 15"
    readonly property string roomLess: "M12 5 L12 19 M3 12 L9.5 12 M6.5 9 L9.5 12 L6.5 15 M14.5 12 L21 12 M17.5 9 L14.5 12 L17.5 15"
    readonly property string looser: "M4 5 L4 19 M20 5 L20 19 M8 12 L16 12 M10.5 9.5 L8 12 L10.5 14.5 M13.5 9.5 L16 12 L13.5 14.5"
    readonly property string tighter: "M4 5 L4 19 M20 5 L20 19 M7 12 L11 12 M8.5 9.5 L11 12 L8.5 14.5 M17 12 L13 12 M15.5 9.5 L13 12 L15.5 14.5"
    readonly property string systemBreak: "M19 5 L19 11 Q19 14.5 15.5 14.5 L5 14.5 M9 10.5 L5 14.5 L9 18.5"
    readonly property string pageBreak: "M6 9 L6 3.5 L18 3.5 L18 9 M6 15 L6 20.5 L18 20.5 L18 15 M3.5 12 L5.5 12 M8.5 12 L10.5 12 M13.5 12 L15.5 12 M18.5 12 L20.5 12"
    readonly property string keepWith: "M12 4 L12 20 M4 10 Q12 18 20 10"

    // Small signs.
    readonly property string close: "M7 7 L17 17 M17 7 L7 17"
    readonly property string plus: "M12 6 L12 18 M6 12 L18 12"
    readonly property string minus: "M6 12 L18 12"
    readonly property string check: "M5.5 12.5 L10 17 L18.5 7.5"
    readonly property string search: "M10.5 4 A6.5 6.5 0 1 0 10.5 17 A6.5 6.5 0 1 0 10.5 4 Z M15.25 15.25 L20 20"
    readonly property string chevronDown: "M7 10 L12 15 L17 10"
    readonly property string chevronRight: "M10 7 L15 12 L10 17"

    /// A microphone struck through: no audio input.
    readonly property string noInput: "M9.5 6.5 A2.5 2.5 0 0 1 14.5 6.5 L14.5 11 A2.5 2.5 0 0 1 9.5 11 Z M6.5 11 A5.5 5.5 0 0 0 17.5 11 M12 16.5 L12 20 M9 20 L15 20 M4.5 4 L19.5 19"
    /// The tuner's arrow, filled: the way the note has to go.
    readonly property string towards: "M8 5.5 L17.5 12 L8 18.5 Z"

    // Instruments, one 24 x 24 line silhouette per family.
    readonly property string instrumentElectricGuitar: "M3.8 20 L7.9 14.7 Q7.7 13.5 8.1 12.7 L16 5.8 C17.9 3.5 21.4 6.6 18.9 9 Q17.5 10.1 16.2 9.5 L15.4 15.6 Q12.8 14.8 10.7 16.9 L6.6 22.2 M7.9 14.7 L10.7 16.9 M5.8 17.3 L8.7 19.5 M5.9 10.6 L6 10.5 M7.5 9.2 L7.6 9.1 M9.1 7.8 L9.1 7.7 M10.6 6.4 L10.7 6.3 M12.2 5 L12.3 4.9 M13.8 3.6 L13.9 3.6"
    readonly property string instrumentAcousticGuitar: "M12 12 Q9.5 9.8 7.6 11.6 Q6.2 13 5 14 Q3.5 16 5.2 18.2 L5.8 18.8 Q8 20.5 10 19 Q11 18 12.4 16.4 Q14.2 14.5 12 12 Z M12 12 L18 6 M17 4.5 L19.5 7 M8.4 13.8 A1.7 1.7 0 1 0 10.2 15.6 A1.7 1.7 0 1 0 8.4 13.8 M6.2 16.6 L7.4 17.8"
    readonly property string instrumentBass: "M3.8 20 L8.5 14 Q8.2 12.8 8.9 11.8 L15.6 6 C17.8 3.4 21.4 6.6 18.9 9 Q17.5 10.1 16.2 9.5 L15.4 15.6 Q12.8 14.8 11.3 16.2 L6.6 22.2 M8.5 14 L11.3 16.2 M6.1 17 L9 19.2 M7.2 9.3 L7.7 8.9 M9.1 7.6 L9.7 7.2 M11.1 5.9 L11.6 5.5 M13.1 4.2 L13.6 3.8"
    readonly property string instrumentUkulele: "M12 4.5 L12 10.5 M10.2 5 L13.8 5 M12 10.5 Q8.4 10.5 8.4 12.8 Q8.4 14 9.2 14.8 Q7.4 16.4 8.2 18.5 Q9 20.5 12 20.5 Q15 20.5 15.8 18.5 Q16.6 16.4 14.8 14.8 Q15.6 14 15.6 12.8 Q15.6 10.5 12 10.5 Z M10.5 14.2 A1.5 1.5 0 1 0 13.5 14.2 A1.5 1.5 0 1 0 10.5 14.2 M10.2 17.6 L13.8 17.6"
    readonly property string instrumentBanjo: "M5.1 11.1 A5.5 5.5 0 1 0 12.9 18.9 A5.5 5.5 0 1 0 5.1 11.1 M12.9 11.1 L19.5 4.5 M18 3.5 L20.5 6 M14.2 9.8 L12.7 8.3 M6.8 15.2 L8.8 17.2"
    readonly property string instrumentDrums: "M4.5 12 A7.5 2.5 0 1 0 19.5 12 A7.5 2.5 0 1 0 4.5 12 M4.5 12 L4.5 17.5 A7.5 2.5 0 0 0 19.5 17.5 L19.5 12 M9 14.3 L9 19.7 M15 14.3 L15 19.7 M5.5 4.5 L14.5 10.2 M18.5 4.5 L9.5 10.2"
    readonly property string instrumentPiano: "M4 7 Q4 5.5 5.5 5.5 L18.5 5.5 Q20 5.5 20 7 L20 17 Q20 18.5 18.5 18.5 L5.5 18.5 Q4 18.5 4 17 Z M9 12.5 L9 18.5 M15 12.5 L15 18.5 M8 5.5 L8 12.5 L10 12.5 L10 5.5 M14 5.5 L14 12.5 L16 12.5 L16 5.5"
    readonly property string instrumentOrgan: "M4.5 16 L19.5 16 L19.5 19.5 L4.5 19.5 Z M6 16 L6 9 L12 4 L18 9 L18 16 M9 16 L9 6.5 M12 16 L12 4 M15 16 L15 6.5"
    readonly property string instrumentChromaticPercussion: "M5 5.5 L19 9 L19 15 L5 18.5 Z M8.5 6.4 L8.5 17.6 M12 7.2 L12 16.8 M15.5 8.1 L15.5 15.9"
    readonly property string instrumentVoice: "M9.5 6.5 A2.5 2.5 0 0 1 14.5 6.5 L14.5 11 A2.5 2.5 0 0 1 9.5 11 Z M6.5 11 A5.5 5.5 0 0 0 17.5 11 M12 16.5 L12 20 M9 20 L15 20"
    readonly property string instrumentViolin: "M12 4 L12 9.5 M10.8 4.5 L13.2 4.5 M12 9.5 Q8.5 9.5 8.5 12 Q8.5 13 9.8 14 Q8 15.2 8 17.5 Q8 20.2 12 20.2 Q16 20.2 16 17.5 Q16 15.2 14.2 14 Q15.5 13 15.5 12 Q15.5 9.5 12 9.5 Z M4.5 17.5 L19.5 7"
    readonly property string instrumentFlute: "M4.5 19.5 L19.5 4.5 M15.5 6 L17.5 8 M12.5 9.5 L14 11 M10.5 11.5 L12 13 M8.5 13.5 L10 15"
    readonly property string instrumentTrumpet: "M3.5 11.5 L15.5 11.5 Q18 11.5 20.5 8 L20.5 16 Q18 12.5 15.5 12.5 M7.5 11.5 L7.5 15 Q7.5 16.5 9 16.5 L13.5 16.5 Q15 16.5 15 15 L15 11.5 M10 8.5 L10 14 M12.5 8.5 L12.5 14 M3.5 10 L3.5 13"
    readonly property string instrumentSaxophone: "M4.5 5.5 L7.5 4.5 Q9.5 4 10 6.5 L12 16 Q12.5 19.5 15.5 19.5 Q18.5 19.5 18.5 15.5 L18.5 12 M16.5 12 L20.5 12 M9 10 L7.5 10.5 M9.8 13 L8.3 13.5"
    readonly property string instrumentSynth: "M4 7.5 Q4 5.5 6 5.5 L18 5.5 Q20 5.5 20 7.5 L20 16.5 Q20 18.5 18 18.5 L6 18.5 Q4 18.5 4 16.5 Z M6.5 12 L9.5 8.5 L9.5 15.5 L14.5 8.5 L14.5 15.5 L17.5 12"

    readonly property var instrumentMap: ({
        "electric-guitar": instrumentElectricGuitar,
        "acoustic-guitar": instrumentAcousticGuitar,
        "bass": instrumentBass,
        "ukulele": instrumentUkulele,
        "banjo": instrumentBanjo,
        "drums": instrumentDrums,
        "piano": instrumentPiano,
        "organ": instrumentOrgan,
        "chromatic-percussion": instrumentChromaticPercussion,
        "voice": instrumentVoice,
        "violin": instrumentViolin,
        "flute": instrumentFlute,
        "trumpet": instrumentTrumpet,
        "saxophone": instrumentSaxophone,
        "synth": instrumentSynth
    })

    function instrument(name: string): string {
        return instrumentMap[name] ?? instrumentElectricGuitar;
    }
}
