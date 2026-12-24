// SPDX-License-Identifier: AGPL-3.0-or-later
// The colours, sizes and timings the interface shares (docs/interface.md).
// The colours are the theme's in use (Themes, ADR-0288): each theme gives
// its own, and what is worked out from them is worked out here, the same way
// for every theme.
pragma Singleton
import QtQuick
import QtCore as Core
import Ghostnote.App

QtObject {
    id: theme
    property bool compactSettings: false
    /// Nothing of the interface slides or fades (WindowState::reduceMotion).
    property bool reduceMotion: false

    // Use the same transient mode as the mixer during checks and screenshots.
    readonly property Loader appearanceStore: Loader {
        active: MixerStyle.remember
        sourceComponent: Core.Settings {
            category: "Preferences"
            property bool compact: false
            property var palettes: ({})
        }
        onLoaded: {
            theme.compactSettings = item.compact;
            Themes.paletteChoices = item.palettes;
            item.compact = Qt.binding(() => theme.compactSettings);
            item.palettes = Qt.binding(() => Themes.paletteChoices);
        }
    }

    readonly property var colours: Themes.colours
    /// The theme in use is dark: light on dark.
    readonly property bool dark: Themes.dark

    // The command bar, dark in every theme: the night of the app icon in the
    // first theme, with pearl for what is written on it and lilac for the
    // song string and what is lit on it.
    readonly property color graphite: "#303649"
    readonly property color graphiteLight: "#474e63"
    readonly property color night: colours.night
    readonly property color pearl: colours.pearl
    readonly property color pearlSoft: Qt.alpha(pearl, 0.62)
    readonly property color lilac: colours.lilac
    readonly property color nightHover: Qt.alpha(pearl, 0.1)
    readonly property color nightPressed: Qt.alpha(pearl, 0.18)
    readonly property color nightLine: Qt.alpha(pearl, 0.14)
    /// The well the transport's readouts sit in.
    readonly property color nightWell: Qt.rgba(0, 0, 0, 0.26)

    // Surfaces, from the furthest back to the nearest.
    /// The desk the pages lie on.
    readonly property color desk: colours.desk
    /// The tool row, the panels and the status bar.
    readonly property color bar: colours.bar
    /// Fields, cards and whatever floats over the score: a step under the
    /// paper, which stays the brightest surface in every theme.
    readonly property color surface: colours.surface
    /// Hairlines between and around surfaces.
    readonly property color line: colours.line

    /// The page of the score in the window (ADR-0289): the theme's own, or
    /// the one chosen for the themes of its kind. Its paper, the ink on it
    /// (ADR-0114) and the lines of its staves (ADR-0174). What leaves the
    /// program stays black on white.
    readonly property var pageColours: Themes.page
    /// The page is dark: light ink on it.
    readonly property bool pageDark: Themes.pageDark
    readonly property color page: pageColours.paper
    readonly property color pageInk: pageColours.ink
    readonly property color pageStaff: pageColours.staff
    /// What is drawn over the page, in the page's colours whatever the
    /// theme: the accent as a wash, as a line or a word, and what is written
    /// on its fill; the gaps of the short voices.
    readonly property color pageAccent: pageColours.accent
    readonly property color pageAccentInk: pageColours.accentInk
    readonly property color pageAccentText: pageColours.accentText
    readonly property color gapWash: Qt.alpha(pageDark ? "#F4DFC0" : "#806641", pageDark ? 0.11 : 0.08)
    readonly property color gapHatch: Qt.alpha(pageInk, pageDark ? 0.15 : 0.12)
    readonly property color pageWarning: pageColours.warning
    /// The marks over the score (ADR-0491): the measure one is in, the caret,
    /// what is selected and playback, each a MarkLook, from what the reader
    /// chose; and how the caret shows, "soft", "filled" or "dim". The window
    /// writes both from its state.
    property string markChoices: ""
    property string caretLook: "soft"
    readonly property var marks: ScoreMarks.looks(markChoices, pageDark, pageColours, caretLook !== "dim")
    /// A light page in a dark theme lies under a veil, so that it does not
    /// glare on the dark desk; and that page seen through it, where the veil
    /// cannot lie over it.
    readonly property bool pageVeiled: dark && !pageDark
    readonly property color pageVeil: Qt.rgba(0.07, 0.06, 0.03, 0.16)
    readonly property color veiledPage: Qt.tint(page, pageVeil)
    /// The shadow under a page.
    readonly property color pageShadow: Qt.rgba(0, 0, 0, dark ? 0.55 : 0.2)

    /// Text and icons.
    readonly property color ink: colours.ink
    /// Text that explains or counts: captions, units, hints.
    readonly property color inkSoft: colours.inkSoft
    /// Tracks, ticks and outlines that only hint.
    readonly property color faint: colours.faint
    /// The scale of a reading, which has to be seen: the tuner's arc, its
    /// ticks and the outlines of its strings, at least three to one against
    /// the panels in every theme.
    readonly property color gauge: Qt.alpha(inkSoft, 0.7)
    /// What a control shows under the pointer, and pressed.
    readonly property color hover: Qt.alpha(ink, 0.07)
    readonly property color pressed: Qt.alpha(ink, 0.14)

    /// The accent as a fill: what plays, what is chosen, the one main action.
    readonly property color accent: colours.accent
    /// The accent as text or an icon: lighter on dark surfaces, where the
    /// fill would be hard to read.
    readonly property color accentInk: colours.accentInk
    /// A wash of the accent behind what is chosen.
    readonly property color accentWash: Qt.alpha(accentInk, dark ? 0.22 : 0.13)
    /// Text and icons on the accent.
    readonly property color accentText: colours.accentText

    readonly property color danger: colours.danger
    readonly property color dangerInk: colours.dangerInk
    readonly property color dangerSurface: colours.dangerSurface
    readonly property color success: colours.success
    /// Success as text, four and a half to one where the fill may read only
    /// three; and a wash of it behind what is in tune.
    readonly property color successInk: colours.successInk
    readonly property color successWash: Qt.alpha(success, dark ? 0.22 : 0.16)
    readonly property color warning: colours.warning
    readonly property color solo: colours.solo
    readonly property color panInk: dark ? "#58edf6" : "#00788b"
    /// Text on a fill of a state's or a track's colour: mute, solo, a track.
    readonly property color tintText: colours.tintText

    /// The shadow under what floats, and the dimming behind a dialog.
    readonly property color shadow: Qt.rgba(0, 0, 0, dark ? 0.5 : 0.18)
    readonly property color scrim: Qt.rgba(0, 0, 0, dark ? 0.5 : 0.3)

    /// Each track's colour, the same wherever the track shows: the one the
    /// song keeps for it, brought to what reads in this theme (ADR-0419).
    readonly property list<color> trackHues: Themes.trackColours

    function trackHue(index: int): color {
        return index >= 0 && index < trackHues.length ? trackHues[index] : accent;
    }

    /// Semantic hue for voices 1 to 4: voice 1 keeps the page's accent, or the
    /// command bar's, while voices 2 to 4 use distinct, legible hues for active
    /// carets and pills. The bar is dark in every theme.
    function voiceHue(voice: int, onPage: bool): color {
        const isLight = onPage && !pageDark;
        switch (voice) {
        case 2:
            return isLight ? "#1B7D54" : onPage ? "#2E9E6E" : "#66D1A4";
        case 3:
            return isLight ? "#94540A" : onPage ? "#D48A29" : "#EFB464";
        case 4:
            return isLight ? "#6F42A6" : onPage ? "#9B6BCC" : "#CBAEF0";
        default:
            return onPage ? pageAccentInk : lilac;
        }
    }

    function voiceBadgeText(voice: int): color {
        return voice === 1 ? pageAccentText : (pageDark ? "#111318" : "#FFFFFF");
    }

    // Chrome metrics are independent of score units and the page zoom.
    property int interfaceScale: 100

    function scaled(pixels: int): int {
        return Math.round(pixels * interfaceScale / 100);
    }

    readonly property color playbackInk: pageDark ? "#58dec9" : "#007368"
    /// The same outside the page: where the beat falls.
    readonly property color beatInk: dark ? "#58dec9" : "#007368"
    /// The strings of a fretted instrument, from string 1; more strings begin
    /// again.
    readonly property list<color> stringHues: dark
        ? ["#ff7d86", "#ffb04f", "#f0e169", "#86e08f", "#6cc4ff", "#e09bf5"]
        : ["#c22a40", "#c04d00", "#857200", "#1c7a3a", "#1565b0", "#8e36b3"]
    function stringHue(string: int): color {
        return stringHues[Math.max(0, string - 1) % stringHues.length];
    }

    /// Corners: controls, cards and panels, sheets that float.
    readonly property real radiusSmall: 6
    readonly property real radiusCard: 8
    readonly property real radiusSheet: 10

    /// A tool button and the icon in it; a field or a button with a label.
    readonly property int tool: scaled(32)
    readonly property int icon: scaled(20)
    readonly property int control: scaled(30)
    /// A tool button in a sheet, a popup or a row of a list, beside a field.
    readonly property int toolSmall: scaled(28)

    /// The board of a rig (ADR-0441, section 6): a card, the cell it stands in
    /// (the gap between two cards is where the cables bend), the room round the
    /// board, and how near a point must be to a pin to be on it.
    readonly property int boardCardWidth: scaled(136)
    readonly property int boardCardHeight: scaled(56)
    readonly property int boardColumnPitch: scaled(172)
    readonly property int boardRowPitch: scaled(72)
    /// A board with a full view open needs this much height to keep the bar of
    /// blocks open; under it the bar folds by itself.
    readonly property int boardTallEnough: scaled(440)
    readonly property int boardMargin: scaled(16)
    readonly property int boardPinRadius: scaled(8)
    /// The cables: a line's core and its feather, the gap between the two lines of
    /// a stereo cable and the length over which they become one, as pixels.
    readonly property real cableThickness: 2
    readonly property real cableFeather: 1
    readonly property real cableGap: 4
    readonly property real cableTaper: 14
    /// What the cables are drawn in: a mono one, a stereo one, and the one a
    /// block dragged in would be dropped into.
    readonly property color cableMono: Qt.alpha(inkSoft, 0.8)
    readonly property color cableStereo: inkSoft
    readonly property color cableLit: accentInk

    /// The colour of a category of blocks (BoardCategory: drive, dynamics, filter and
    /// wah, pitch, modulation, delay, reverb, amp, cabinet, utility): the stripe
    /// and the icon of a card, at least three to one against the panels.
    readonly property var categoryHues: dark
        ? ["#e8844a", "#6fa8e8", "#b58be8", "#4fd1c5", "#5fcb8d", "#e0b050", "#5cc0de", "#e8707e",
           "#b8a595", "#9aa5b1"]
        : ["#b4501e", "#2b6cb0", "#7a4eb0", "#0f7f7a", "#1f7f4f", "#a0701a", "#1d7c9c", "#b03a48",
           "#6b5b4e", "#5b6672"]

    function categoryHue(category: int): color {
        return category >= 0 && category < categoryHues.length ? categoryHues[category] : inkSoft;
    }

    /// The lower panel (ADR-0265): its tool row and ruler, the width of its
    /// lanes' names at the left, and the room the score keeps over it.
    readonly property int panelRow: scaled(40)
    /// Behind the tabs that look like folders (ADR-0488).
    readonly property color tabWell: dark ? Qt.tint(bar, Qt.alpha(desk, 0.65)) : desk
    readonly property int ruler: scaled(34)
    readonly property int laneHeader: scaled(112)
    readonly property int scoreRoom: 200

    /// The tuner, read from a metre: the note and its octave, the cents, the
    /// word that says which way, ♭ and ♯ at the ends of its arc (a size of the
    /// music font) and the arrows beside the note.
    readonly property int tunerNote: 84
    readonly property int tunerOctave: 28
    readonly property int tunerCents: 40
    readonly property int tunerWord: 24
    readonly property int tunerSign: 44
    readonly property int tunerArrow: 36

    readonly property int fontCaption: scaled(11)
    readonly property int fontSmall: scaled(12)
    readonly property int fontBody: scaled(13)
    readonly property int fontTitle: scaled(15)
    /// Fonts whose figures are all one width (OpenType "tnum"), for a value
    /// read while it changes, as a knob turned: the digits do not jump. One
    /// font shared, rather than its features set on each text.
    readonly property font figuresCaption: figures(fontCaption)
    readonly property font figuresSmall: figures(fontSmall)

    function figures(pixelSize: int): font {
        const shown = Qt.font({
            pixelSize: pixelSize
        });
        shown.features = {
            "tnum": 1
        };
        return shown;
    }

    /// State changes: under the pointer, and what slides or opens.
    readonly property int quick: motion(120)
    readonly property int calm: motion(180)
    /// How long a move of `milliseconds` takes: nothing when the person asked
    /// for less motion.
    function motion(milliseconds: int): int {
        return reduceMotion ? 0 : milliseconds;
    }
    /// The wait before a tool tip shows, in ms: the same for every control
    /// (`ToolTip.delay: Theme.tipDelay`), and 0 while the pointer moves along a
    /// row of controls whose tips show. ToolTipStyle.qml writes it.
    property int tipDelay: 500
}
