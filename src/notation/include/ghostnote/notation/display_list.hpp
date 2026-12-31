// SPDX-License-Identifier: AGPL-3.0-or-later
// What layout produces and renderers draw: glyphs, lines, beams, text and
// curves at positions (ADR-0012).
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/notation/smufl.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::notation {

/// What an item shows, so renderers can style it and editors can pick it.
enum class Role : std::uint8_t {
    StaffLine,
    LedgerLine,
    Barline,
    Clef,
    KeySignature,
    TimeSignature,
    Notehead,
    Accidental,
    Dot,
    Stem,
    Flag,
    Beam,
    Rest,
    FretNumber, ///< a fret (or "X", "(5)", "<12>") on a tablature line
    Tie,
    Slur,      ///< slurs (ADR-0086); on tablature, the arcs and letters of hammer-ons and pull-offs
    Technique, ///< technique marks without a role of their own: tremolo picking, tapping, wah
    Bend,      ///< a bend: its arrows and figures, or the small notes it goes to
    Slide,
    Vibrato,
    Articulation,  ///< staccato, accent and marcato
    MeasureNumber, ///< the number of the first measure of a system
    Credit,        ///< title, subtitle, artist, words, music, copyright and page numbers
    TrackName,     ///< the name of a track left of its staves in the first system
    Repeat,        ///< the dots of repeat barlines, the play count ("x3") above them and
                   ///< measure repeat signs (ADR-0102)
    Volta,         ///< the bracket and numbers of an alternate ending
    Tuplet,        ///< the number of a tuplet and its bracket
    Tempo,         ///< a tempo mark: its note and "= 120"; a triplet feel mark
    Dynamic,       ///< a dynamics mark under a staff: "p", "mf", "ff"
    Navigation,    ///< segno and coda signs, "Fine", "To Coda" and jumps ("D.S. al Coda")
    Section,       ///< the name of a section of the song ("Chorus") and its box
    Brace,         ///< the brace joining the staves of a piano (a grand staff)
    Arpeggio,      ///< the line left of a chord spread over its strings, wavy or straight, and
                   ///< its arrowhead (ADR-0076, ADR-0478)
    Hairpin,       ///< a crescendo or diminuendo wedge under a staff (ADR-0078)
    Chord,         ///< a chord symbol above a staff: its name and diagram (ADR-0080)
    BeatText,      ///< a beat's text above a staff: "let it ring", "ad lib." (ADR-0081)
    Lyric,         ///< a syllable under a staff, the hyphens and extender lines (ADR-0084)
    Fermata,       ///< a fermata over (or under) a beat (ADR-0085)
    OctaveLine,    ///< an octave line: "8va" or "15mb" and its dashed line (ADR-0089)
    Ornament,      ///< a trill's "tr" and wavy line, a mordent or a turn over its note (ADR-0090,
                   ///< ADR-0091)
    Pedal,         ///< the sustain pedal under a staff: "Ped.", its line and hook (ADR-0092)
    Fingering,     ///< the fingers that play or pluck the notes (ADR-0093)
    Parenthesis,   ///< the parentheses round the notehead of a ghost note (ADR-0099)
    Tuning,        ///< a tuning change above a staff: each retuned string's circled number
                   ///< and new note, "(6) = D" (ADR-0201)
    Sound,         ///< a sound change above a track's first staff: the General MIDI name of
                   ///< the program it plays from there, "Overdriven Guitar" (ADR-0208)
    Rig,           ///< a rig change above a track's first staff, where a sound change is
                   ///< named: the name of the rig it plays from there, and of its snapshot
                   ///< when it has one (ADR-0410, section 5)
    Snapshot,      ///< a change of snapshot within the rig in force, above a track's first
                   ///< staff: the snapshot's name, lighter than a rig change (ADR-0434)
    PalmMute,      ///< "P.M." and its bar, dashed line or sleeve
    LetRing,       ///< "let ring" and its line, or the open arcs of the notes
    Harmonic,      ///< "A.H." and the like, and the fret the other hand touches
    Stroke,        ///< the way the pick goes, on one note or across a chord
    Whammy,        ///< the whammy bar's line and figures (ADR-0061)
    PlayedStroke,  ///< what strikes a note where nothing is written, as its track's
                   ///< playing style gives it (ADR-0495): seen on request, never edited
};

inline constexpr std::size_t kRoleCount = static_cast<std::size_t>(Role::PlayedStroke) + 1;

/// The role's name in JSON and SVG output ("staffLine", "fretNumber").
[[nodiscard]] std::string_view roleName(Role role) noexcept;

/// Which symbol of its role and measure an item is part of, when layout draws
/// several there that are edited one by one (ADR-0130): the items of one
/// chord symbol, or of one beat's text, share a number from 1 up, in the order
/// of their beats; the lines of a credit have the number of its core::Credit
/// plus one. 0 for the roles drawn once per measure and staff. It sits
/// in the items' padding, so it costs no memory.
using SymbolNumber = std::uint16_t;

/// A glyph drawn with its SMuFL origin at `origin`.
struct GlyphItem {
    Point origin;
    double scale = 1.0;        ///< of the glyph's size: 1 at the staff's size
    std::uint32_t measure = 0; ///< index of the measure it belongs to in the song
    SymbolNumber symbol = 0;
    Glyph glyph{};
    Role role{};
    std::uint8_t voice = 0; ///< 1..4 for voice-owned notation, 0 when shared
    friend bool operator==(const GlyphItem&, const GlyphItem&) = default;
};

/// A straight line with square-cut ends, `thickness` wide across its length;
/// dashed with dashes and gaps `dash` long when dash > 0.
struct LineItem {
    Point from;
    Point to;
    double thickness = 0.0;
    double dash = 0.0;
    Role role{};
    std::uint8_t voice = 0; ///< 1..4 for voice-owned notation, 0 when shared
    SymbolNumber symbol = 0;
    std::uint32_t measure = 0;
    friend bool operator==(const LineItem&, const LineItem&) = default;
};

/// A beam: a parallelogram with vertical ends at left.x and right.x, `thickness`
/// high, centred on the line from `left` to `right`.
struct BeamItem {
    Point left;
    Point right;
    double thickness = 0.0;
    std::uint8_t voice = 0; ///< 1..4 for voice-owned notation, 0 when shared
    std::uint32_t measure = 0;
    friend bool operator==(const BeamItem&, const BeamItem&) = default;
};

enum class TextAlign : std::uint8_t { Left, Centre, Right };

/// The face of the sans-serif font a text is set in (ADR-0133): bold for the
/// tempo and the names of sections, italic for words such as "let ring".
enum class TextFace : std::uint8_t { Regular, Italic, Bold };

/// Text in the renderer's sans-serif font. `origin` is on the baseline, at the
/// left, centre or right of the text as `align` says; `size` is the font size
/// (an em) in staff spaces. A knocked-out text clears what is under it, as fret
/// numbers interrupt their tablature line.
struct TextItem {
    std::string text;
    Point origin;
    double size = 1.0;
    TextAlign align = TextAlign::Centre;
    TextFace face = TextFace::Regular;
    bool knockout = false;
    Role role{};
    std::uint8_t voice = 0; ///< 1..4 for voice-owned notation, 0 when shared
    SymbolNumber symbol = 0;
    std::uint32_t measure = 0;
    friend bool operator==(const TextItem&, const TextItem&) = default;
};

/// A cubic Bézier curve from `from` to `to`, `thickness` thick in its middle and
/// `endThickness` at its ends: a lens for ties and slurs, a plain stroke when
/// both are equal.
struct CurveItem {
    Point from;
    Point control1;
    Point control2;
    Point to;
    double thickness = 0.0;
    double endThickness = 0.0;
    Role role{};
    std::uint8_t voice = 0; ///< 1..4 for voice-owned notation, 0 when shared
    std::uint32_t measure = 0;
    friend bool operator==(const CurveItem&, const CurveItem&) = default;
};

/// A filled polygon, such as an arrowhead.
struct PolygonItem {
    std::vector<Point> points;
    Role role{};
    std::uint8_t voice = 0; ///< 1..4 for voice-owned notation, 0 when shared
    std::uint32_t measure = 0;
    friend bool operator==(const PolygonItem&, const PolygonItem&) = default;
};

/// Where a column of notes (or rests) starts in a measure: `at` is the time
/// it starts, as a fraction of the measure's length, and `x` where it stands.
struct MeasureOnset {
    double at = 0.0;
    double x = 0.0;
    friend bool operator==(const MeasureOnset&, const MeasureOnset&) = default;
};

/// Where a measure sits: from the end of the barline before it to the start
/// of the barline after it, and from the top line of its system's first staff
/// (`y`) down to the bottom line of the last one. `onsets` are its columns in
/// time order, for the playback cursor.
struct MeasureBox {
    std::size_t index = 0;
    double x = 0.0;
    double width = 0.0;
    double y = 0.0;
    double height = 0.0;
    std::vector<MeasureOnset> onsets{};
    friend bool operator==(const MeasureBox&, const MeasureBox&) = default;
};

/// Where the notes of a measure starting `start` whole notes into it are placed
/// (the left of an unshifted notehead), shared by every staff of the system:
/// how an editor finds a beat on the score.
struct ColumnBox {
    std::size_t measure = 0;
    core::Fraction start;
    double x = 0.0;
    friend bool operator==(const ColumnBox&, const ColumnBox&) = default;
};

/// How a staff is shown: standard notation or tablature (ADR-0004: tablature is
/// a view of a fretted staff).
enum class StaffView : std::uint8_t { Standard, Tablature };

/// Where one staff of a system sits: its lines run from `x` over `width`, the
/// top one at `y`, `lines` lines over `height` staff spaces.
struct StaffBox {
    std::size_t track = 0;
    std::size_t staff = 0;
    StaffView view = StaffView::Standard;
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 4.0;
    std::size_t lines = 5;
    friend bool operator==(const StaffBox&, const StaffBox&) = default;
};

/// Where a system sits: measures [firstMeasure, firstMeasure + measureCount)
/// from `x` over `width`, from the top line of its first staff (`y`) down
/// `height` to the bottom line of its last; its ink from `top` to `bottom`.
struct SystemBox {
    std::size_t firstMeasure = 0;
    std::size_t measureCount = 0;
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    double top = 0.0;
    double bottom = 0.0;
    friend bool operator==(const SystemBox&, const SystemBox&) = default;
};

/// Positioned glyphs, lines, beams, text and curves. Lengths are in staff
/// spaces and y grows downwards. In a single system the top line of the first
/// staff is at y = 0; on a page (0, 0) is the page's top-left corner.
struct DisplayList {
    double width = 0.0;         ///< from x = 0 to the end of the last barline, or of the page
    double top = 0.0;           ///< highest ink, negative above the first staff; 0 on a page
    double bottom = 4.0;        ///< lowest ink, or the bottom of the page
    std::uint8_t voiceMask = 0; ///< 4-bit mask of voices 1..4 present in this list
    std::vector<SystemBox> systems;
    std::vector<StaffBox> staves;
    std::vector<MeasureBox> measures;
    std::vector<ColumnBox> columns; ///< in measure order, then time order
    std::vector<GlyphItem> glyphs;
    std::vector<LineItem> lines;
    std::vector<BeamItem> beams;
    std::vector<TextItem> texts;
    std::vector<CurveItem> curves;
    std::vector<PolygonItem> polygons;
    friend bool operator==(const DisplayList&, const DisplayList&) = default;
};

/// The bytes `list` holds: the object, its vectors by capacity and what their
/// items hold besides (a measure's onsets, a text longer than the string's own
/// room, a polygon's points). The allocator's own bytes are not counted.
[[nodiscard]] std::size_t heldBytes(const DisplayList& list) noexcept;

/// The bytes `lists` hold, each counted as above.
[[nodiscard]] std::size_t heldBytes(std::span<const DisplayList> lists) noexcept;

/// Pages laid out once and shared by whatever keeps or shows them (ADR-0244):
/// a layout that leaves a page as it was hands back the same page, so a page
/// that did not change is told apart by its address.
using SharedPages = std::vector<std::shared_ptr<const DisplayList>>;

/// The bytes `pages` hold, each counted as above.
[[nodiscard]] std::size_t
heldBytes(std::span<const std::shared_ptr<const DisplayList>> pages) noexcept;

/// The width layout assumes for `text` at `size` in `face`: the advance widths
/// of a Helvetica-like sans-serif font, its bold for TextFace::Bold. Renderers
/// use it to size knockouts.
[[nodiscard]] double textWidth(std::string_view text, double size,
                               TextFace face = TextFace::Regular) noexcept;

/// The width layout assumes for `text`, in its size and face.
[[nodiscard]] double textWidth(const TextItem& text) noexcept;

/// The name of a face: "regular", "italic" or "bold".
[[nodiscard]] std::string_view faceName(TextFace face) noexcept;

/// The height of digits and capitals at `size` (Arimo's, 0.688 em), for centring
/// text on a line.
[[nodiscard]] constexpr double capHeight(double size) noexcept {
    return 0.688 * size;
}

} // namespace ghostnote::notation
