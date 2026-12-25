// SPDX-License-Identifier: AGPL-3.0-or-later
#include "layout_common.hpp"

#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuplet_group.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::notation::detail {

namespace {

// Dynamics marks, in staff spaces (ADR-0044).
constexpr double kDynamicBaseline = 2.8;  // the baseline at least this far under the staff
constexpr double kDynamicInkGap = 0.5;    // at least between the ink above and the marks
constexpr double kDynamicGap = 0.4;       // at least between neighbouring marks
constexpr double kHairpinOpening = 1.0;   // between the lines at the open end of a wedge
constexpr double kHairpinContinued = 0.5; // where a wedge is cut by the end of a line
constexpr double kHairpinEndGap = 0.4;    // before the column or barline a wedge ends at
constexpr double kHairpinMinLength = 1.0;
constexpr double kHairpinOwnMark = 1.0; // a mark centred this near its first column is its own

// Chord symbols, in staff spaces (ADR-0080).
constexpr double kChordNameSize = 2.0;       // font size of a name
constexpr double kChordInkGap = 0.6;         // between the ink below and the row
constexpr double kChordNameGap = 0.4;        // between a name and its diagram
constexpr double kChordStringSpace = 1.0;    // between the strings of a diagram
constexpr double kChordFretSpace = 1.2;      // between its frets
constexpr int kChordMinFrets = 4;            // a diagram shows at least this many frets
constexpr double kChordMarkScale = 1.1;      // of the dots and the open and muted marks
constexpr double kChordMarkGap = 0.2;        // between the open and muted marks and the nut
constexpr double kChordLineThickness = 0.1;  // strings and frets
constexpr double kChordNutThickness = 0.35;  // the nut, at the first fret
constexpr double kChordFretNumberSize = 1.4; // font size of the first fret's number
constexpr double kChordFretNumberGap = 0.3;  // between that number and the strings
constexpr double kBeatTextSize = 1.8;        // font size of a beat's text
constexpr double kBeatTextInkGap = 0.6;      // between the ink below and the lowest row
constexpr double kBeatTextSpace = 1.0;       // between two texts on one row
constexpr double kBeatTextRowGap = 0.2;      // between rows
constexpr double kFermataGap = 0.5;          // between a fermata and the ink or staff by it

// The frets a diagram shows: from its first fret to its highest, at least
// kChordMinFrets.
int fretsShown(const core::ChordDiagram& diagram) {
    int highest = diagram.firstFret;
    for (const std::int8_t fret : diagram.frets) {
        highest = std::max<int>(highest, fret);
    }
    return std::max(kChordMinFrets, highest - diagram.firstFret + 1);
}

// The width of the strings of a diagram, from the lowest to the highest.
double stringsWidth(const core::ChordDiagram& diagram) {
    return static_cast<double>(diagram.frets.size() - 1) * kChordStringSpace;
}

} // namespace

double idealSpace(const core::Fraction& length) {
    return kQuarterSpace * std::sqrt(std::max(length.toDouble(), 1.0 / 128.0) * 4.0);
}

double columnX(std::span<const ColumnPosition> positions, const core::Fraction& start) {
    const auto it = std::ranges::lower_bound(positions, start, {}, &ColumnPosition::start);
    return it == positions.end() ? 0.0 : it->x;
}

double nextColumnX(std::span<const ColumnPosition> positions, const core::Fraction& start,
                   double barline) {
    const auto it = std::ranges::upper_bound(positions, start, {}, &ColumnPosition::start);
    return it == positions.end() ? barline : it->x;
}

Extents inkExtents(const DisplayList& list, const EngravingFont& font, double staffHeight) {
    const double half = font.defaults().staffLineThickness / 2;
    double top = -half;
    double bottom = staffHeight + half;
    const auto cover = [&](YRange range) {
        top = std::min(top, range.top);
        bottom = std::max(bottom, range.bottom);
    };
    for (const GlyphItem& item : list.glyphs) {
        cover(itemYRange(item, font));
    }
    for (const LineItem& item : list.lines) {
        // Keep historical centerline extents so vertical layout and snapshots stay unchanged.
        cover({std::min(item.from.y, item.to.y), std::max(item.from.y, item.to.y)});
    }
    for (const BeamItem& item : list.beams) {
        cover(itemYRange(item));
    }
    for (const TextItem& item : list.texts) {
        cover(itemYRange(item));
    }
    for (const CurveItem& item : list.curves) {
        // Keep historical control-point hull extents so layout spacing and snapshots stay
        // unchanged.
        const auto [minY, maxY] =
            std::minmax({item.from.y, item.control1.y, item.control2.y, item.to.y});
        cover({minY, maxY});
    }
    for (const PolygonItem& item : list.polygons) {
        if (const auto range = itemYRange(item)) {
            cover(*range);
        }
    }
    return {.top = top, .bottom = bottom};
}

Extents inkExtents(const DisplayList& list, const EngravingFont& font, double staffHeight,
                   double left, double right) {
    const double half = font.defaults().staffLineThickness / 2;
    double top = -half;
    double bottom = staffHeight + half;
    const auto cover = [&](double y) {
        top = std::min(top, y);
        bottom = std::max(bottom, y);
    };
    const auto coverRange = [&](YRange range) {
        top = std::min(top, range.top);
        bottom = std::max(bottom, range.bottom);
    };
    const auto overlapsX = [left, right](const Rect& box) {
        return box.x + box.width >= left && box.x <= right;
    };
    // A straight edge from `from` to `to`: where it lies over [left, right].
    const auto edge = [&](Point from, Point to, double reach) {
        if (from.x > to.x) {
            std::swap(from, to);
        }
        if (to.x < left || from.x > right) {
            return;
        }
        const double run = to.x - from.x;
        if (run <= 0.0) { // upright: all of it lies over the span
            for (const double y : {from.y, to.y}) {
                cover(y - reach);
                cover(y + reach);
            }
            return;
        }
        const auto at = [&](double x) {
            return from.y + (to.y - from.y) * (x - from.x) / run;
        };
        for (const double x : {std::max(from.x, left), std::min(to.x, right)}) {
            cover(at(x) - reach);
            cover(at(x) + reach);
        }
    };
    for (const GlyphItem& item : list.glyphs) {
        const Rect box = glyphInk(item, font);
        if (overlapsX(box)) {
            coverRange({box.y, box.y + box.height});
        }
    }
    for (const LineItem& item : list.lines) {
        edge(item.from, item.to, item.thickness / 2);
    }
    for (const BeamItem& item : list.beams) {
        edge(item.left, item.right, item.thickness / 2);
    }
    for (const TextItem& item : list.texts) {
        const double width = textWidth(item);
        const double from = textLeft(item.origin.x, width, item.align);
        if (from + width >= left && from <= right) {
            coverRange(itemYRange(item));
        }
    }
    for (const CurveItem& item : list.curves) {
        const auto [low, high] =
            std::minmax({item.from.x, item.control1.x, item.control2.x, item.to.x});
        if (high < left || low > right) {
            continue;
        }
        const auto [minY, maxY] =
            std::minmax({item.from.y, item.control1.y, item.control2.y, item.to.y});
        coverRange({minY, maxY});
    }
    for (const PolygonItem& item : list.polygons) {
        const auto box = itemInk(item);
        if (box && overlapsX(*box)) {
            coverRange({box->y, box->y + box->height});
        }
    }
    return {.top = top, .bottom = bottom};
}

void measureExtents(DisplayList& list, const EngravingFont& font, double staffHeight) {
    const Extents extents = inkExtents(list, font, staffHeight);
    list.top = extents.top;
    list.bottom = extents.bottom;
}

void append(DisplayList& to, DisplayList&& from) {
    const auto move = [](auto& into, auto& items) {
        if (into.empty()) {
            into = std::move(items); // the first staff: no copy
            return;
        }
        into.insert(into.end(), std::make_move_iterator(items.begin()),
                    std::make_move_iterator(items.end()));
    };
    move(to.systems, from.systems);
    move(to.staves, from.staves);
    move(to.measures, from.measures);
    move(to.columns, from.columns);
    move(to.glyphs, from.glyphs);
    move(to.lines, from.lines);
    move(to.beams, from.beams);
    move(to.texts, from.texts);
    move(to.curves, from.curves);
    move(to.polygons, from.polygons);
    to.voiceMask |= from.voiceMask;
}

void reserveFor(DisplayList& to, std::span<const DisplayList* const> from) {
    const auto room = [&](auto member) {
        std::size_t size = (to.*member).size();
        for (const DisplayList* list : from) {
            size += (list->*member).size();
        }
        (to.*member).reserve(size);
    };
    room(&DisplayList::systems);
    room(&DisplayList::staves);
    room(&DisplayList::measures);
    room(&DisplayList::columns);
    room(&DisplayList::glyphs);
    room(&DisplayList::lines);
    room(&DisplayList::beams);
    room(&DisplayList::texts);
    room(&DisplayList::curves);
    room(&DisplayList::polygons);
}

Glyph stressGlyph(core::Stress stress) noexcept {
    switch (stress) {
    case core::Stress::Sforzato:
        return Glyph::DynamicSforzato;
    case core::Stress::Fortepiano:
        return Glyph::DynamicFortePiano;
    case core::Stress::Sforzando:
    case core::Stress::None:
        break;
    }
    return Glyph::DynamicSforzando1;
}

Glyph dynamicGlyph(core::Dynamic dynamic) noexcept {
    switch (dynamic) {
    case core::Dynamic::PPP:
        return Glyph::DynamicPPP;
    case core::Dynamic::PP:
        return Glyph::DynamicPP;
    case core::Dynamic::P:
        return Glyph::DynamicPiano;
    case core::Dynamic::MP:
        return Glyph::DynamicMP;
    case core::Dynamic::MF:
        return Glyph::DynamicMF;
    case core::Dynamic::F:
        return Glyph::DynamicForte;
    case core::Dynamic::FF:
        return Glyph::DynamicFF;
    case core::Dynamic::FFF:
        return Glyph::DynamicFFF;
    }
    return Glyph::DynamicMF;
}

void addStruck(std::optional<core::Dynamic>& loudest, const core::Beat& beat) {
    for (const core::Note& note : beat.notes) {
        if (!note.effects.tiedFromPrevious && (!loudest || note.effects.dynamic > *loudest)) {
            loudest = note.effects.dynamic;
        }
    }
}

core::Dynamic dynamicBefore(const core::Staff& staff, std::size_t m) {
    while (m > 0) {
        --m;
        // The latest start in the measure with struck notes, over every voice.
        std::optional<core::Fraction> latest;
        std::optional<core::Dynamic> loudest;
        for (const core::Voice& voice : staff.measure(m).voices) {
            core::Fraction at;
            for (const core::Beat& beat : voice.beats) {
                std::optional<core::Dynamic> struck;
                addStruck(struck, beat);
                if (struck) {
                    if (!latest || *latest < at) {
                        latest = at;
                        loudest = struck;
                    } else if (*latest == at && *struck > *loudest) {
                        loudest = struck;
                    }
                }
                at += beat.duration.length();
            }
        }
        if (loudest) {
            return *loudest;
        }
    }
    return core::Dynamic::MF;
}

void DynamicMarks::strike(core::Dynamic dynamic, double centre, std::size_t measure) {
    if (!known_) {
        current_ = staff_ != nullptr ? dynamicBefore(*staff_, first_) : core::Dynamic::MF;
        known_ = true;
    }
    if (dynamic != current_) {
        marks_.push_back(
            Mark{.glyph = dynamicGlyph(dynamic), .centre = centre, .measure = measure});
        current_ = dynamic;
    }
}

namespace {

// Whether a voice of `measure` starts (ends) with a beat under `hairpin`.
bool startsWith(const core::Measure& measure, core::Hairpin hairpin) {
    return std::ranges::any_of(measure.voices, [hairpin](const core::Voice& voice) {
        return !voice.beats.empty() && voice.beats.front().effects.hairpin == hairpin;
    });
}

bool endsWith(const core::Measure& measure, core::Hairpin hairpin) {
    return std::ranges::any_of(measure.voices, [hairpin](const core::Voice& voice) {
        return !voice.beats.empty() && voice.beats.back().effects.hairpin == hairpin;
    });
}

} // namespace

void DynamicMarks::hairpins(const core::Measure& measure, std::size_t m,
                            std::span<const ColumnPosition> positions, double barline) {
    spans_.clear();
    for (const core::Voice& voice : measure.voices) {
        core::Fraction at;
        for (const core::Beat& beat : voice.beats) {
            const core::Fraction end = at + beat.duration.length();
            if (beat.effects.hairpin != core::Hairpin::None) {
                spans_.push_back({.start = at, .end = end, .hairpin = beat.effects.hairpin});
            }
            at = end;
        }
    }
    if (spans_.empty()) {
        return;
    }
    // One wedge per run of the same hairpin, whichever voices hold it.
    std::ranges::stable_sort(spans_, std::less<>{}, &Span::start);
    std::size_t kept = 0;
    for (std::size_t i = 1; i < spans_.size(); ++i) {
        Span& last = spans_[kept];
        if (spans_[i].hairpin == last.hairpin && spans_[i].start <= last.end) {
            last.end = std::max(last.end, spans_[i].end);
        } else {
            spans_[++kept] = spans_[i];
        }
    }
    spans_.resize(kept + 1);
    for (const Span& span : spans_) {
        const auto after =
            std::ranges::lower_bound(positions, span.end, std::less<>{}, &ColumnPosition::start);
        const bool toBarline = after == positions.end();
        const double right = (toBarline ? barline : after->x) - kHairpinEndGap;
        if (span.start.isZero() && !wedges_.empty()) {
            Wedge& last = wedges_.back();
            if (last.hairpin == span.hairpin && last.toBarline && last.last + 1 == m) {
                last.right = right; // over the barline
                last.last = m;
                last.toBarline = toBarline;
                continue;
            }
        }
        const bool continued = span.start.isZero() && m == first_ && m > 0 && staff_ != nullptr &&
                               endsWith(staff_->measure(m - 1), span.hairpin);
        wedges_.push_back(Wedge{.hairpin = span.hairpin,
                                .left = columnX(positions, span.start),
                                .right = right,
                                .measure = m,
                                .last = m,
                                .toBarline = toBarline,
                                .continued = continued});
    }
}

bool DynamicMarks::standsBefore(const Wedge& wedge, std::size_t i) const {
    return wedge.right < marks_[i].centre && wedge.left + kHairpinOwnMark < marks_[i].centre &&
           (i == 0 || marks_[i - 1].centre <= wedge.left + kHairpinOwnMark);
}

void DynamicMarks::placeWedges(DisplayList& list, double middle, double end) {
    const double thickness = font_.defaults().hairpinThickness;
    for (Wedge& wedge : wedges_) {
        // Between the mark of its first notes, or the one before, and the one
        // after it. Of the marks along it, one in the first half pushes the
        // start right, one in the second half pulls the end left.
        double from = -std::numeric_limits<double>::infinity();
        double to = end - kHairpinEndGap;
        const double own = wedge.left + kHairpinOwnMark;
        const double after = std::max(own, wedge.right);
        for (std::size_t i = 0; i < marks_.size(); ++i) {
            const BoundingBox& box = font_.metrics(marks_[i].glyph).box;
            const double markLeft = origins_[i] + box.southWest.x;
            const double markRight = origins_[i] + box.northEast.x;
            if (marks_[i].centre <= own) {
                from = markRight + kDynamicGap;
                continue;
            }
            if (marks_[i].centre > after) {
                to = std::min(to, markLeft - kDynamicGap);
                break;
            }
            if (markRight + kDynamicGap <= wedge.left || markLeft - kDynamicGap >= wedge.right) {
                continue;
            }
            if ((markLeft + markRight) / 2 < (wedge.left + wedge.right) / 2) {
                wedge.left = markRight + kDynamicGap;
            } else {
                wedge.right = markLeft - kDynamicGap;
            }
        }
        wedge.left = std::max(wedge.left, from);
        wedge.right = std::min(wedge.right, to);
        if (wedge.right - wedge.left < kHairpinMinLength) {
            // place() left it room there, when the line has any.
            wedge.right = std::max(wedge.right, std::min(wedge.left + kHairpinMinLength, to));
            wedge.left = std::min(wedge.left, std::max(wedge.right - kHairpinMinLength, from));
            if (wedge.right - wedge.left < kEpsilon) {
                wedge.right = wedge.left + kHairpinMinLength;
            }
        }
        const bool continues = wedge.toBarline && staff_ != nullptr &&
                               wedge.last + 1 < staff_->measureCount() &&
                               startsWith(staff_->measure(wedge.last + 1), wedge.hairpin);
        // A crescendo opens from its point, a diminuendo closes to it; a wedge
        // cut by the end of a line is half open there.
        const bool crescendo = wedge.hairpin == core::Hairpin::Crescendo;
        const double open = kHairpinOpening / 2;
        const double cut = kHairpinContinued / 2;
        const double atLeft = wedge.continued ? cut : (crescendo ? 0.0 : open);
        const double atRight = continues ? cut : (crescendo ? open : 0.0);
        for (const double side : {-1.0, 1.0}) {
            list.lines.push_back(LineItem{.from = {wedge.left, middle + side * atLeft},
                                          .to = {wedge.right, middle + side * atRight},
                                          .thickness = thickness,
                                          .role = Role::Hairpin,
                                          .measure = static_cast<std::uint32_t>(wedge.measure)});
        }
    }
}

void DynamicMarks::place(DisplayList& list, double bottom, double staffHeight, double end) {
    if (marks_.empty() && wedges_.empty()) {
        return;
    }
    double ascent = 0.0;
    for (const Mark& mark : marks_) {
        ascent = std::max(ascent, font_.metrics(mark.glyph).box.northEast.y);
    }
    // Wedges are centred on the middle of the letters of the marks.
    const double rise = font_.metrics(Glyph::DynamicMezzo).box.northEast.y / 2;
    if (!wedges_.empty()) {
        ascent = std::max(ascent, rise + kHairpinOpening / 2);
    }
    const double baseline =
        std::max(staffHeight + kDynamicBaseline, bottom + kDynamicInkGap + ascent);
    // Centred by eye under their notes, moved right off the mark before and
    // the shortest a wedge between the two can be...
    origins_.clear();
    double right = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < marks_.size(); ++i) {
        const Mark& mark = marks_[i];
        const BoundingBox& box = font_.metrics(mark.glyph).box;
        const double middle = font_.metrics(mark.glyph)
                                  .anchor(Anchor::OpticalCenter)
                                  .value_or(Point{.x = (box.southWest.x + box.northEast.x) / 2})
                                  .x;
        double free = right + kDynamicGap;
        for (const Wedge& wedge : wedges_) {
            if (standsBefore(wedge, i)) {
                free = std::max(free, wedge.left) + kHairpinMinLength + kDynamicGap;
            }
        }
        const double x = std::max(mark.centre - middle, free - box.southWest.x);
        origins_.push_back(x);
        right = x + box.northEast.x;
    }
    // ...and left, off the end of the line and the mark after; never off the
    // start of the line, overlapping when there is no room at all.
    double limit = end;
    for (std::size_t i = marks_.size(); i-- > 0;) {
        const BoundingBox& box = font_.metrics(marks_[i].glyph).box;
        origins_[i] = std::max(std::min(origins_[i], limit - box.northEast.x), -box.southWest.x);
        limit = origins_[i] + box.southWest.x - kDynamicGap;
        for (const Wedge& wedge : wedges_) {
            if (standsBefore(wedge, i)) {
                limit -= kHairpinMinLength + kDynamicGap;
            }
        }
    }
    for (std::size_t i = 0; i < marks_.size(); ++i) {
        list.glyphs.push_back(GlyphItem{.origin = {origins_[i], baseline},
                                        .measure = static_cast<std::uint32_t>(marks_[i].measure),
                                        .glyph = marks_[i].glyph,
                                        .role = Role::Dynamic});
    }
    placeWedges(list, baseline - rise, end);
    marks_.clear();
    wedges_.clear();
}

int tremoloStrokes(core::NoteValue speed) noexcept {
    if (speed >= core::NoteValue::ThirtySecond) {
        return 3;
    }
    return speed == core::NoteValue::Sixteenth ? 2 : 1;
}

Glyph tremoloGlyph(int strokes) noexcept {
    if (strokes >= kBuzzRoll) {
        return Glyph::BuzzRoll;
    }
    return strokes >= 3 ? Glyph::Tremolo3 : strokes == 2 ? Glyph::Tremolo2 : Glyph::Tremolo1;
}

void addTechniques(ColumnTechniques& marks, const core::Beat& beat, std::uint8_t voice) {
    MarkVoices& voices = marks.voices;
    // `owner` of a mark this voice has too; `had`: another beat had it before.
    const auto own = [voice](std::uint8_t& owner, bool had) {
        owner = !had || owner == voice ? voice : std::uint8_t{0};
    };
    if (beat.effects.wah != core::Wah::None) { // a rest's too, as the bow's
        own(voices.wah, marks.wah != core::Wah::None);
        if (!beat.notes.empty() || marks.wah == core::Wah::None) {
            marks.wah = beat.effects.wah;
        }
    }
    if (beat.effects.pizzicato != core::Pizzicato::None) {
        own(voices.pizzicato, marks.pizzicato != core::Pizzicato::None);
        if (!beat.notes.empty() || marks.pizzicato == core::Pizzicato::None) {
            marks.pizzicato = beat.effects.pizzicato;
        }
    }
    // The top of the guitar is tapped as well where no string sounds.
    if (beat.effects.golpe) {
        own(voices.golpe, marks.golpe);
        marks.golpe = true;
    }
    if (beat.notes.empty()) {
        return;
    }
    if (!beat.effects.whammyBar.isEmpty()) {
        own(voices.whammy, !marks.whammy.isEmpty());
        if (marks.whammy.isEmpty()) {
            marks.whammy = beat.effects.whammyBar;
        }
    }
    if (beat.effects.bassTechnique != core::BassTechnique::None) {
        own(voices.bass, marks.bass != core::BassTechnique::None);
        marks.bass = beat.effects.bassTechnique;
    }
    if (beat.effects.pickStroke != core::PickStroke::None) {
        own(voices.pickStroke, marks.pickStroke != core::PickStroke::None);
        marks.pickStroke = beat.effects.pickStroke;
    }
    if (beat.effects.strum != core::Strum::None) {
        own(voices.strum, marks.strum != core::Strum::None);
        marks.strum = beat.effects.strum;
        marks.strumStyle = beat.effects.strumStyle;
    }
    if (beat.effects.tremoloPicking || beat.effects.buzzRoll) {
        own(voices.tremolo, marks.tremoloStrokes > 0);
        marks.tremoloStrokes =
            beat.effects.buzzRoll
                ? kBuzzRoll
                : std::max(marks.tremoloStrokes, tremoloStrokes(*beat.effects.tremoloPicking));
    }
    if (beat.effects.fade != core::Fade::None) {
        own(voices.fade, marks.fade != core::Fade::None);
        marks.fade = beat.effects.fade;
    }
    if (beat.effects.pickScrape != core::PickScrape::None) {
        own(voices.pickScrape, marks.pickScrape != core::PickScrape::None);
        marks.pickScrape = beat.effects.pickScrape;
    }
    if (beat.effects.barVibrato != core::Vibrato::None) {
        own(voices.barVibrato, marks.barVibrato != core::Vibrato::None);
        marks.barVibrato = std::max(marks.barVibrato, beat.effects.barVibrato);
    }
    for (const core::Note& note : beat.notes) {
        const core::NoteEffects& effects = note.effects;
        if (effects.palmMute) {
            own(voices.palmMute, marks.palmMute);
            marks.palmMute = true;
        }
        if (effects.letRing) {
            own(voices.letRing, marks.letRing);
            marks.letRing = true;
        }
        if (effects.vibrato != core::Vibrato::None) {
            own(voices.vibrato, marks.vibrato != core::Vibrato::None);
            marks.vibrato = std::max(marks.vibrato, effects.vibrato);
        }
        if (effects.harmonic.kind != core::HarmonicKind::None) {
            own(voices.harmonic, marks.harmonic != core::HarmonicKind::None);
            if (marks.harmonic == core::HarmonicKind::None) {
                marks.harmonic = effects.harmonic.kind;
            }
        }
    }
}

void StyledStrokes::read(const core::Measure& measure) {
    if (style_ == core::PlayingStyle::Auto) {
        return;
    }
    measure_ = &measure;
    for (std::size_t v = 0; v < turns_.size(); ++v) {
        turns_[v].clear();
        core::addBeatTurns(style_, measure.voices[v], turns_[v]);
    }
}

void StyledStrokes::add(ColumnTechniques& marks, const core::Beat& beat, std::uint8_t voice) const {
    if (style_ == core::PlayingStyle::Auto || !core::isPlucked(beat) ||
        beat.effects.pickStroke != core::PickStroke::None ||
        beat.effects.strum != core::Strum::None) {
        return;
    }
    const std::size_t v = voice - 1U;
    const core::HandStroke turn =
        turns_[v][static_cast<std::size_t>(&beat - measure_->voices[v].beats.data())];
    const bool had = marks.styledPick != core::PickStroke::None || !marks.styledFingers.empty();
    for (int string = core::Tuning::kMaxStrings; string > 0; --string) {
        for (const core::Note& note : beat.notes) {
            if (!note.position || note.position->string != string ||
                note.effects.tiedFromPrevious || note.effects.legatoFromPrevious ||
                note.effects.pluck != core::Finger::None) {
                continue;
            }
            const core::HandStroke stroke = core::strokeOn(style_, turn, string);
            if (stroke == core::HandStroke::Down || stroke == core::HandStroke::Up) {
                marks.styledPick =
                    stroke == core::HandStroke::Up ? core::PickStroke::Up : core::PickStroke::Down;
                continue;
            }
            static constexpr std::string_view kLetters = "   pimaSP"; // by core::HandStroke
            const char letter = kLetters.at(static_cast<std::size_t>(stroke));
            if (letter != ' ' && !marks.styledFingers.contains(letter)) {
                marks.styledFingers += letter;
            }
        }
    }
    marks.voices.styled = !had || marks.voices.styled == voice ? voice : std::uint8_t{0};
}

ColumnTechniques openingTechniques(const core::Measure& measure) {
    ColumnTechniques marks;
    for (std::size_t v = 0; v < measure.voices.size(); ++v) {
        const std::vector<core::Beat>& beats = measure.voices[v].beats;
        if (!beats.empty()) {
            addTechniques(marks, beats.front(), static_cast<std::uint8_t>(v + 1));
        }
    }
    return marks;
}

// ---- ChordRow ---------------------------------------------------------------------------

void AboveRow::collect(const core::Staff& staff, std::size_t m, const MeasureContext& context,
                       std::vector<ColumnInk>& ink, double centre) {
    const core::Measure& measure = staff.measure(m);
    // The strings a tuning change tunes to other notes, lowest first (ADR-0201).
    retuned_.clear();
    if (const core::Tuning* before = context.tuningBefore; measure.tuning && before != nullptr) {
        const core::Tuning& tuning = *measure.tuning;
        for (int string = tuning.stringCount(); string >= 1; --string) {
            const core::Pitch open = tuning.openString(string);
            if (string <= before->stringCount() &&
                open.midiNumber() == before->openString(string).midiNumber()) {
                continue;
            }
            std::string note = open.toString(); // its octave left out
            note.resize(std::min(note.find_first_of("-0123456789"), note.size()));
            retuned_.push_back(Retuned{.string = string, .label = "= " + note});
        }
    }
    read_.clear();
    // The track's sound changes in the measure, each where it starts, where a
    // column may have no beat (ADR-0208).
    for (const core::MixChange& change :
         core::changesOf(core::changesIn(mix_, m), core::MixParameter::Program)) {
        auto found = std::ranges::find(read_, change.offset, &Read::start);
        if (found == read_.end()) {
            found =
                read_.insert(read_.end(), Read{.start = change.offset, .length = core::Fraction()});
        }
        found->program = static_cast<int>(change.value);
    }
    // Its rig changes the same way, by the rig's name (ADR-0410, section 5).
    for (const core::RigChange& change : core::placedIn(rigChanges_, m)) {
        const core::Rig* rig = core::findRig(rigs_, change.rig);
        if (rig == nullptr) {
            continue;
        }
        auto found = std::ranges::find(read_, change.offset, &Read::start);
        if (found == read_.end()) {
            found =
                read_.insert(read_.end(), Read{.start = change.offset, .length = core::Fraction()});
        }
        found->rig = &rig->name;
        if (change.snapshot) {
            if (const core::RigSnapshot* snapshot = rig->snapshot(*change.snapshot)) {
                found->snapshot = &snapshot->name;
            }
        }
        // The rig in force before it: the previous change's, or the track's
        // first rig from the start.
        const auto place = static_cast<std::size_t>(&change - rigChanges_.data());
        const core::RigId before = place > 0 ? rigChanges_[place - 1].rig : rigs_.front().id;
        found->sameRig = before == change.rig;
    }
    for (const core::Voice& voice : measure.voices) {
        core::Fraction at;
        for (const core::Beat& beat : voice.beats) {
            if (beat.chord || beat.text) {
                auto found = std::ranges::find(read_, at, &Read::start);
                if (found == read_.end()) {
                    found = read_.insert(read_.end(),
                                         Read{.start = at, .length = beat.duration.length()});
                }
                found->length = std::max(found->length, beat.duration.length());
                if (beat.chord && found->symbol == nullptr) {
                    found->symbol = &*beat.chord;
                }
                if (beat.text && found->text == nullptr) {
                    found->text = &*beat.text;
                }
            }
            at += beat.duration.length();
        }
    }
    if (read_.empty()) {
        return;
    }
    std::ranges::sort(read_, {}, &Read::start);
    for (const Read& item : read_) {
        auto column = std::ranges::lower_bound(ink, item.start, {}, &ColumnInk::start);
        if (column == ink.end() || column->start != item.start) {
            column = ink.insert(column, ColumnInk{.start = item.start,
                                                  .longest = item.length,
                                                  .left = centre,
                                                  .right = centre});
        }
        if (item.symbol != nullptr) {
            const auto [left, right] = reach(*item.symbol);
            column->aboveLeft = centre - left;
            column->aboveRight = centre + right;
            column->above = true;
        }
    }
}

void AboveRow::draw(std::span<const ColumnPosition> positions, double centre, double start,
                    std::size_t measure) {
    if (!retuned_.empty()) {
        tunings_.push_back(TuningMark{.strings = retuned_,
                                      .left = positions.empty() ? start : positions.front().x,
                                      .measure = measure});
    }
    // Numbered in the order of their beats, so that each is picked on its own.
    SymbolNumber chords = 0;
    SymbolNumber texts = 0;
    SymbolNumber sounds = 0;
    SymbolNumber rigs = 0;
    for (const Read& item : read_) {
        const double x = columnX(positions, item.start);
        if (item.symbol != nullptr) {
            marks_.push_back(Mark{.symbol = item.symbol,
                                  .centre = x + centre,
                                  .measure = measure,
                                  .number = ++chords});
        }
        if (item.text != nullptr) {
            texts_.push_back(
                TextMark{.text = item.text, .left = x, .measure = measure, .number = ++texts});
        }
        if (item.program >= 0) {
            sounds_.push_back(SoundMark{.name = std::string(core::generalMidiName(item.program)),
                                        .left = x,
                                        .measure = measure,
                                        .number = ++sounds});
        }
        if (item.rig != nullptr) {
            // The rig's name and its snapshot's; a change of snapshot within
            // the rig in force names only the snapshot, lighter.
            const bool light = item.sameRig && item.snapshot != nullptr;
            sounds_.push_back(SoundMark{.name = light ? *item.snapshot
                                                : item.snapshot != nullptr
                                                    ? *item.rig + ": " + *item.snapshot
                                                    : *item.rig,
                                        .left = x,
                                        .measure = measure,
                                        .number = ++rigs,
                                        .role = light ? Role::Snapshot : Role::Rig});
        }
    }
}

std::pair<double, double> AboveRow::reach(const core::ChordSymbol& symbol) const {
    const double name = textWidth(symbol.name, kChordNameSize) / 2;
    double left = name;
    double right = name;
    if (showsDiagram(symbol)) {
        const core::ChordDiagram& shape = *symbol.diagram;
        const double strings = stringsWidth(shape) / 2;
        const double half =
            strings + font_.metrics(Glyph::FretboardX).box.width() * kChordMarkScale / 2;
        right = std::max(right, half);
        left = std::max(left, half);
        if (shape.firstFret > 1) {
            left = std::max(left,
                            strings + kChordFretNumberGap +
                                textWidth(std::to_string(shape.firstFret), kChordFretNumberSize));
        }
    }
    return {left, right};
}

void AboveRow::place(DisplayList& list, double top, double width) {
    double ceiling = std::min(top, 0.0); // the highest ink placed so far
    if (marks_.empty()) {
        placeTexts(list, ceiling, width);
        return;
    }
    const double markHeight = font_.metrics(Glyph::FretboardO).box.height() * kChordMarkScale;
    double tallest = 0.0;
    for (const Mark& mark : marks_) {
        if (showsDiagram(*mark.symbol)) {
            tallest = std::max(tallest, markHeight + kChordMarkGap +
                                            fretsShown(*mark.symbol->diagram) * kChordFretSpace);
        }
    }
    // Diagrams hang from one line, the names on one baseline above them.
    const double diagramTop = std::min(top, 0.0) - kChordInkGap - tallest;
    const double baseline =
        diagramTop - (tallest > 0.0 ? kChordNameGap : 0.0) - kTextDescent * kChordNameSize;
    ceiling = diagramTop;
    for (const Mark& mark : marks_) {
        if (!mark.symbol->name.empty()) {
            ceiling = baseline - kTextAscent * kChordNameSize;
            list.texts.push_back(TextItem{.text = mark.symbol->name,
                                          .origin = {mark.centre, baseline},
                                          .size = kChordNameSize,
                                          .align = TextAlign::Centre,
                                          .knockout = false,
                                          .role = Role::Chord,
                                          .symbol = mark.number,
                                          .measure = static_cast<std::uint32_t>(mark.measure)});
        }
        if (showsDiagram(*mark.symbol)) {
            diagram(list, *mark.symbol->diagram, mark.centre, diagramTop, mark.measure,
                    mark.number);
        }
    }
    marks_.clear();
    placeTexts(list, ceiling, width);
}

void AboveRow::placeTexts(DisplayList& list, double top, double width) {
    if (texts_.empty() && tunings_.empty() && sounds_.empty()) {
        return;
    }
    struct Placed {
        double left = 0.0;
        double right = 0.0;
        const TextMark* text = nullptr;
        const TuningMark* tuning = nullptr;
        const SoundMark* sound = nullptr;
    };
    std::vector<Placed> placed;
    placed.reserve(texts_.size() + tunings_.size() + sounds_.size());
    // One that would run past the end of the line starts early enough to end
    // with it, as far back as the line's start allows.
    const auto add = [&](double left, double wide, Placed item) {
        item.left = std::max(0.0, std::min(left, width - wide));
        item.right = item.left + wide;
        placed.push_back(item);
    };
    // Tuning changes first, then sound changes, so that on a column with a
    // text they stay lower.
    for (const TuningMark& mark : tunings_) {
        add(mark.left, tuningWidth(mark), Placed{.tuning = &mark});
    }
    for (const SoundMark& mark : sounds_) {
        add(mark.left, textWidth(mark.name, kBeatTextSize), Placed{.sound = &mark});
    }
    for (const TextMark& mark : texts_) {
        add(mark.left, textWidth(*mark.text, kBeatTextSize), Placed{.text = &mark});
    }
    std::ranges::stable_sort(placed, {}, &Placed::left);
    const double rowHeight = ((kTextAscent + kTextDescent) * kBeatTextSize) + kBeatTextRowGap;
    const double lowest = top - kBeatTextInkGap - (kTextDescent * kBeatTextSize);
    std::vector<double> rowEnds; // where each row's last one ends
    for (const Placed& item : placed) {
        std::size_t row = 0;
        while (row < rowEnds.size() && rowEnds[row] + kBeatTextSpace > item.left) {
            ++row;
        }
        if (row == rowEnds.size()) {
            rowEnds.push_back(item.right);
        } else {
            rowEnds[row] = item.right;
        }
        const double baseline = lowest - (static_cast<double>(row) * rowHeight);
        if (item.tuning != nullptr) {
            drawTuning(list, *item.tuning, item.left, baseline);
            continue;
        }
        if (item.sound != nullptr) {
            list.texts.push_back(
                TextItem{.text = std::string(item.sound->name),
                         .origin = {item.left, baseline},
                         .size = kBeatTextSize,
                         .align = TextAlign::Left,
                         .knockout = false,
                         .role = item.sound->role,
                         .symbol = item.sound->number,
                         .measure = static_cast<std::uint32_t>(item.sound->measure)});
            continue;
        }
        list.texts.push_back(TextItem{.text = *item.text->text,
                                      .origin = {item.left, baseline},
                                      .size = kBeatTextSize,
                                      .align = TextAlign::Left,
                                      .face = TextFace::Italic,
                                      .knockout = false,
                                      .role = Role::BeatText,
                                      .symbol = item.text->number,
                                      .measure = static_cast<std::uint32_t>(item.text->measure)});
    }
    texts_.clear();
    tunings_.clear();
    sounds_.clear();
}

double AboveRow::tuningWidth(const TuningMark& mark) {
    double width = 0.0;
    for (const Retuned& string : mark.strings) {
        width += (2 * kTuningCircleRadius) + kTuningNoteGap +
                 textWidth(string.label, kBeatTextSize) + kTuningStringSpace;
    }
    return mark.strings.empty() ? 0.0 : width - kTuningStringSpace;
}

void AboveRow::drawTuning(DisplayList& list, const TuningMark& mark, double left, double baseline) {
    // The circles' middles at the middle of the capitals; each circle of four
    // quarters, cubic curves whose control points lie kappa * r along the
    // tangents.
    constexpr double kKappa = 0.5523;
    constexpr double r = kTuningCircleRadius;
    constexpr double k = kKappa * r;
    constexpr std::array<std::pair<double, double>, 5> kTurns{
        {{1.0, 0.0}, {0.0, 1.0}, {-1.0, 0.0}, {0.0, -1.0}, {1.0, 0.0}}}; // cos, sin
    const double cy = baseline - (capHeight(kBeatTextSize) / 2);
    double x = left;
    for (const Retuned& string : mark.strings) {
        const double cx = x + r;
        for (std::size_t i = 0; i + 1 < kTurns.size(); ++i) {
            const auto [c0, s0] = kTurns[i];
            const auto [c1, s1] = kTurns[i + 1];
            list.curves.push_back(
                CurveItem{.from = {cx + (r * c0), cy + (r * s0)},
                          .control1 = {cx + (r * c0) - (k * s0), cy + (r * s0) + (k * c0)},
                          .control2 = {cx + (r * c1) + (k * s1), cy + (r * s1) - (k * c1)},
                          .to = {cx + (r * c1), cy + (r * s1)},
                          .thickness = kTuningCircleThickness,
                          .endThickness = kTuningCircleThickness,
                          .role = Role::Tuning,
                          .measure = static_cast<std::uint32_t>(mark.measure)});
        }
        list.texts.push_back(TextItem{.text = std::to_string(string.string),
                                      .origin = {cx, cy + (capHeight(kTuningDigitSize) / 2)},
                                      .size = kTuningDigitSize,
                                      .align = TextAlign::Centre,
                                      .knockout = false,
                                      .role = Role::Tuning,
                                      .measure = static_cast<std::uint32_t>(mark.measure)});
        const double label = cx + r + kTuningNoteGap;
        list.texts.push_back(TextItem{.text = string.label,
                                      .origin = {label, baseline},
                                      .size = kBeatTextSize,
                                      .align = TextAlign::Left,
                                      .knockout = false,
                                      .role = Role::Tuning,
                                      .measure = static_cast<std::uint32_t>(mark.measure)});
        x = label + textWidth(string.label, kBeatTextSize) + kTuningStringSpace;
    }
}

void AboveRow::diagram(DisplayList& list, const core::ChordDiagram& shape, double centre,
                       double top, std::size_t measure, SymbolNumber number) const {
    const double markHeight = font_.metrics(Glyph::FretboardO).box.height() * kChordMarkScale;
    const double nut = top + markHeight + kChordMarkGap;
    const int frets = fretsShown(shape);
    const double half = stringsWidth(shape) / 2;
    const auto line = [&](Point from, Point to, double thickness) {
        list.lines.push_back(LineItem{.from = from,
                                      .to = to,
                                      .thickness = thickness,
                                      .dash = 0.0,
                                      .role = Role::Chord,
                                      .symbol = number,
                                      .measure = static_cast<std::uint32_t>(measure)});
    };
    // String 1, the highest, on the right.
    const auto stringX = [&](std::size_t i) {
        return centre + half - static_cast<double>(i) * kChordStringSpace;
    };
    const double bottom = nut + frets * kChordFretSpace;
    for (std::size_t i = 0; i < shape.frets.size(); ++i) {
        line({stringX(i), nut}, {stringX(i), bottom}, kChordLineThickness);
    }
    for (int fret = 0; fret <= frets; ++fret) {
        const double y = nut + fret * kChordFretSpace;
        const double ends = kChordLineThickness / 2;
        line({centre - half - ends, y}, {centre + half + ends, y},
             fret == 0 && shape.firstFret == 1 ? kChordNutThickness : kChordLineThickness);
    }
    if (shape.firstFret > 1) {
        list.texts.push_back(
            TextItem{.text = std::to_string(shape.firstFret),
                     .origin = {centre - half - kChordFretNumberGap,
                                nut + kChordFretSpace / 2 + capHeight(kChordFretNumberSize) / 2},
                     .size = kChordFretNumberSize,
                     .align = TextAlign::Right,
                     .knockout = false,
                     .role = Role::Chord,
                     .symbol = number,
                     .measure = static_cast<std::uint32_t>(measure)});
    }
    const auto mark = [&](Glyph glyph, double x, double y) {
        const BoundingBox& box = font_.metrics(glyph).box;
        list.glyphs.push_back(
            GlyphItem{.origin = {x - (box.southWest.x + box.northEast.x) / 2 * kChordMarkScale,
                                 y + (box.southWest.y + box.northEast.y) / 2 * kChordMarkScale},
                      .scale = kChordMarkScale,
                      .measure = static_cast<std::uint32_t>(measure),
                      .symbol = number,
                      .glyph = glyph,
                      .role = Role::Chord});
    };
    for (std::size_t i = 0; i < shape.frets.size(); ++i) {
        const int fret = shape.frets[i];
        if (fret == core::ChordDiagram::kMuted) {
            mark(Glyph::FretboardX, stringX(i), top + markHeight / 2);
        } else if (fret == 0) {
            mark(Glyph::FretboardO, stringX(i), top + markHeight / 2);
        } else if (fret >= shape.firstFret && fret < shape.firstFret + frets) {
            mark(Glyph::FretboardFilledCircle, stringX(i),
                 nut + (fret - shape.firstFret + 0.5) * kChordFretSpace);
        }
    }
}

// ---- Lyrics (ADR-0084) -----------------------------------------------------------------

namespace {

constexpr double kLyricSize = 1.9;           // font size of a syllable
constexpr double kLyricInkGap = 0.8;         // between the ink above and the first verse
constexpr double kLyricLineGap = 0.3;        // between the lines of two verses
constexpr double kHyphenLength = 0.5;        // a hyphen between two syllables
constexpr double kHyphenMinLength = 0.2;     // when there is little room
constexpr double kHyphenMinGap = 0.15;       // at least between a hyphen and a syllable
constexpr double kHyphenRoom = 1.0;          // kept after a syllable joined to the next
constexpr double kHyphenSpacing = 6.0;       // a hyphen for every this much room
constexpr double kHyphenRise = 0.27;         // of the font size, above the baseline
constexpr double kLyricLineThickness = 0.12; // hyphens and extender lines
constexpr double kExtenderGap = 0.2;         // between a held syllable and its line
constexpr double kMinExtender = 0.4;         // shorter lines are left out
constexpr std::size_t kHeldMeasures = 16;    // the most measures a syllable is held over

// Whether `beat` sings a syllable in `verse`.
bool sings(const core::Beat& beat, std::size_t verse) {
    return beat.lyrics && verse < beat.lyrics->size() && !(*beat.lyrics)[verse].text.empty();
}

// The last note a syllable on beat `beat` of `voice` in measure m of `staff`
// is held over, before the next syllable of `verse`, a rest or the end;
// nullopt when none follows it.
std::optional<HeldEnd> heldTo(const core::Staff& staff, std::size_t m, std::size_t voice,
                              std::size_t beat, std::size_t verse) {
    std::optional<HeldEnd> last;
    const std::size_t limit = std::min(staff.measureCount(), m + kHeldMeasures + 1);
    std::size_t next = beat + 1;
    for (std::size_t at = m; at < limit; ++at, next = 0) {
        const std::vector<core::Beat>& beats = staff.measure(at).voices[voice].beats;
        if (beats.empty()) {
            return last; // a measure rest
        }
        core::Fraction start;
        for (std::size_t b = 0; b < next && b < beats.size(); ++b) {
            start += beats[b].duration.length();
        }
        for (std::size_t b = next; b < beats.size(); ++b) {
            if (beats[b].isRest() || sings(beats[b], verse)) {
                return last;
            }
            last = HeldEnd{.measure = at, .start = start};
            start += beats[b].duration.length();
        }
    }
    return last;
}

} // namespace

std::vector<HeldSyllable> heldInto(const core::Staff& staff, std::size_t m) {
    std::vector<HeldSyllable> held;
    for (std::size_t before = m > kHeldMeasures ? m - kHeldMeasures : 0; before < m; ++before) {
        const core::Measure& measure = staff.measure(before);
        for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
            const std::vector<core::Beat>& beats = measure.voices[v].beats;
            for (std::size_t b = 0; b < beats.size(); ++b) {
                if (!beats[b].lyrics) {
                    continue;
                }
                const std::vector<core::Syllable>& verses = *beats[b].lyrics;
                for (std::size_t verse = 0; verse < verses.size(); ++verse) {
                    if (!verses[verse].extend || verses[verse].hyphen ||
                        verses[verse].text.empty()) {
                        continue;
                    }
                    if (const auto to = heldTo(staff, before, v, b, verse);
                        to && to->measure >= m) {
                        held.push_back(HeldSyllable{.verse = verse, .to = *to});
                    }
                }
            }
        }
    }
    return held;
}

void LyricsRow::start(std::size_t m) {
    syllables_.clear();
    held_.clear();
    drawn_.clear();
    first_ = m;
    heldKnown_ = false;
}

void LyricsRow::collect(std::size_t m, std::vector<ColumnInk>& ink, double centre) {
    read_.clear();
    readMeasure_ = m;
    const core::Measure& measure = staff_.measure(m);
    // Most measures sing nothing: find that before summing lengths.
    const auto sings = [](const core::Voice& voice) {
        return std::ranges::any_of(voice.beats,
                                   [](const core::Beat& beat) { return bool(beat.lyrics); });
    };
    if (std::ranges::none_of(measure.voices, sings)) {
        return;
    }
    for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
        const std::vector<core::Beat>& beats = measure.voices[v].beats;
        core::Fraction at;
        for (std::size_t b = 0; b < beats.size(); ++b) {
            const core::Beat& beat = beats[b];
            if (beat.lyrics) {
                const std::vector<core::Syllable>& verses = *beat.lyrics;
                for (std::size_t verse = 0; verse < verses.size(); ++verse) {
                    const bool taken = std::ranges::any_of(read_, [&](const Read& item) {
                        return item.start == at && item.verse == verse;
                    });
                    if (!verses[verse].text.empty() && !taken) {
                        read_.push_back(Read{.start = at,
                                             .length = beat.duration.length(),
                                             .verse = verse,
                                             .voice = v,
                                             .beat = b,
                                             .syllable = &verses[verse]});
                    }
                }
            }
            at += beat.duration.length();
        }
    }
    if (read_.empty()) {
        return;
    }
    std::ranges::sort(read_, [](const Read& a, const Read& b) {
        return a.start != b.start ? a.start < b.start : a.verse < b.verse;
    });
    for (const Read& item : read_) {
        auto column = std::ranges::lower_bound(ink, item.start, {}, &ColumnInk::start);
        if (column == ink.end() || column->start != item.start) {
            column = ink.insert(column, ColumnInk{.start = item.start,
                                                  .longest = item.length,
                                                  .left = centre,
                                                  .right = centre});
        }
        const core::Syllable& syllable = *item.syllable;
        const double width = textWidth(syllable.text, kLyricSize);
        const double left = syllable.extend ? 0.0 : centre - width / 2;
        const double right = left + width + (syllable.hyphen ? kHyphenRoom : 0.0);
        column->belowLeft = column->below ? std::min(column->belowLeft, left) : left;
        column->belowRight = column->below ? std::max(column->belowRight, right) : right;
        column->below = true;
    }
}

void LyricsRow::draw(std::span<const ColumnPosition> positions, double centre) {
    if (!heldKnown_) {
        held_ = heldInto(staff_, first_);
        heldKnown_ = true;
    }
    // Where the line's notes are matters from its first syllable on, or from
    // its start when a syllable from before is held into it.
    if (read_.empty() && syllables_.empty() && held_.empty()) {
        return;
    }
    headWidth_ = centre * 2;
    drawn_.push_back(
        Drawn{.measure = readMeasure_, .positions = {positions.begin(), positions.end()}});
    for (const Read& item : read_) {
        const core::Syllable& syllable = *item.syllable;
        const double x = columnX(positions, item.start);
        const double width = textWidth(syllable.text, kLyricSize);
        syllables_.push_back(
            Sung{.syllable = &syllable,
                 .verse = item.verse,
                 .left = syllable.extend ? x : x + centre - width / 2,
                 .width = width,
                 .measure = readMeasure_,
                 .heldTo = syllable.extend && !syllable.hyphen
                               ? heldTo(staff_, readMeasure_, item.voice, item.beat, item.verse)
                               : std::nullopt});
    }
}

double LyricsRow::noteEnd(const HeldEnd& spot, double end) const {
    for (const Drawn& measure : drawn_) {
        if (measure.measure == spot.measure) {
            return columnX(measure.positions, spot.start) + headWidth_;
        }
    }
    return end; // the notes go on into the next line
}

void LyricsRow::place(DisplayList& list, double bottom, double staffHeight, double end) {
    if (drawn_.empty()) {
        syllables_.clear();
        held_.clear();
        return;
    }
    const double first = std::max(bottom, staffHeight) + kLyricInkGap + kTextAscent * kLyricSize;
    const double step = (kTextAscent + kTextDescent) * kLyricSize + kLyricLineGap;
    const auto baseline = [&](std::size_t verse) {
        return first + static_cast<double>(verse) * step;
    };
    const auto line = [&](double from, double to, double y, std::size_t measure) {
        list.lines.push_back(LineItem{.from = {from, y},
                                      .to = {to, y},
                                      .thickness = kLyricLineThickness,
                                      .dash = 0.0,
                                      .role = Role::Lyric,
                                      .measure = static_cast<std::uint32_t>(measure)});
    };
    // Hyphens evenly over the room from `from` to `to`, one per kHyphenSpacing.
    const auto hyphens = [&](double from, double to, double y, std::size_t measure) {
        const double room = to - from;
        const double count = std::max(1.0, std::floor(room / kHyphenSpacing));
        const double length =
            std::min(kHyphenLength, std::max(room - 2 * kHyphenMinGap, kHyphenMinLength));
        for (double k = 0.0; k < count; k += 1.0) {
            const double middle = from + (k + 0.5) * room / count;
            line(middle - length / 2, middle + length / 2, y, measure);
        }
    };

    std::ranges::stable_sort(syllables_, [](const Sung& a, const Sung& b) {
        return a.verse != b.verse ? a.verse < b.verse : a.left < b.left;
    });
    for (std::size_t i = 0; i < syllables_.size(); ++i) {
        const Sung& sung = syllables_[i];
        const core::Syllable& syllable = *sung.syllable;
        const double y = baseline(sung.verse);
        const double right = sung.left + sung.width;
        list.texts.push_back(
            TextItem{.text = syllable.text,
                     .origin = {syllable.extend ? sung.left : sung.left + sung.width / 2, y},
                     .size = kLyricSize,
                     .align = syllable.extend ? TextAlign::Left : TextAlign::Centre,
                     .knockout = false,
                     .role = Role::Lyric,
                     .measure = static_cast<std::uint32_t>(sung.measure)});
        if (syllable.hyphen) {
            const double rise = y - kHyphenRise * kLyricSize;
            const bool joined = i + 1 < syllables_.size() && syllables_[i + 1].verse == sung.verse;
            // The word goes on in the next line: a hyphen after the syllable.
            hyphens(right, joined ? syllables_[i + 1].left : std::min(end, right + kHyphenRoom),
                    rise, sung.measure);
        } else if (sung.heldTo) {
            const double from = right + kExtenderGap;
            const double to = noteEnd(*sung.heldTo, end);
            if (to - from >= kMinExtender) {
                line(from, to, y, sung.measure);
            }
        }
    }
    // Held over from the line before: from the first note of the line.
    for (const HeldSyllable& held : held_) {
        const std::vector<ColumnPosition>& positions = drawn_.front().positions;
        if (positions.empty()) {
            continue;
        }
        const double from = positions.front().x;
        const double to = noteEnd(held.to, end);
        if (to - from >= kMinExtender) {
            line(from, to, baseline(held.verse), first_);
        }
    }
    syllables_.clear();
    held_.clear();
    drawn_.clear();
}

// ---- StaffWriter ------------------------------------------------------------------------

StaffWriter::StaffWriter(const EngravingFont& font, double height, std::size_t lines)
    : font_(font), defaults_(font.defaults()), height_(height), lines_(lines) {}

BarlineKind closingBarline(const core::Song& song, std::size_t m) {
    const core::MeasureHeader& header = song.measureHeader(m);
    if (header.repeatEnd()) {
        return BarlineKind::RepeatEnd;
    }
    if (m + 1 >= song.measureCount()) {
        return BarlineKind::Final;
    }
    return header.doubleBar && !song.measureHeader(m + 1).repeatStart ? BarlineKind::Double
                                                                      : BarlineKind::Single;
}

double StaffWriter::barline(std::size_t m, double x, BarlineKind kind) {
    measure_ = m;
    if (kind == BarlineKind::RepeatEnd) {
        x = repeatDots(x) + defaults_.repeatBarlineDotSeparation;
    }
    const double thin = defaults_.thinBarlineThickness;
    line({x + thin / 2, 0.0}, {x + thin / 2, height_}, thin, Role::Barline);
    x += thin;
    if (kind == BarlineKind::Double) {
        x += defaults_.barlineSeparation;
        line({x + thin / 2, 0.0}, {x + thin / 2, height_}, thin, Role::Barline);
        x += thin;
    }
    if (kind == BarlineKind::Final || kind == BarlineKind::RepeatEnd) {
        const double thick = defaults_.thickBarlineThickness;
        x += defaults_.thinThickBarlineSeparation;
        line({x + thick / 2, 0.0}, {x + thick / 2, height_}, thick, Role::Barline);
        x += thick;
    }
    return x;
}

double StaffWriter::opening(std::size_t m, double x) {
    measure_ = m;
    const double thick = defaults_.thickBarlineThickness;
    line({x + thick / 2, 0.0}, {x + thick / 2, height_}, thick, Role::Barline);
    x += thick + defaults_.thinThickBarlineSeparation;
    const double thin = defaults_.thinBarlineThickness;
    line({x + thin / 2, 0.0}, {x + thin / 2, height_}, thin, Role::Barline);
    return repeatDots(x + thin + defaults_.repeatBarlineDotSeparation);
}

double StaffWriter::repeatDots(double x) {
    // In the two spaces around the middle line, or either side of the middle
    // space when there are an odd number of them (tablature).
    const std::size_t spaces = lines_ > 1 ? lines_ - 1 : 0;
    const double spacing = spaces > 0 ? height_ / static_cast<double>(spaces) : 1.0;
    const double offset = spaces % 2 == 0 ? spacing / 2 : spacing;
    const double middle = height_ / 2;
    const double centre = x + widthOf(Glyph::RepeatDot) / 2;
    glyphCentred(Glyph::RepeatDot, centre, middle - offset, Role::Repeat);
    glyphCentred(Glyph::RepeatDot, centre, middle + offset, Role::Repeat);
    return x + widthOf(Glyph::RepeatDot);
}

double StaffWriter::repeatWidth(core::MeasureRepeat repeat) const {
    switch (repeat) {
    case core::MeasureRepeat::None:
        return 0.0;
    case core::MeasureRepeat::One:
        return widthOf(Glyph::Repeat1Bar);
    case core::MeasureRepeat::TwoFirst:
    case core::MeasureRepeat::TwoSecond:
        break;
    }
    // Over a barline the sign takes half of each measure, but a line can end
    // between them.
    return widthOf(Glyph::Repeat2Bars);
}

void StaffWriter::measureRepeat(core::MeasureRepeat repeat, double start, double barline) {
    const double middle = (start + barline) / 2;
    if (repeat == core::MeasureRepeat::TwoSecond && halfRepeat_) {
        glyphCentred(Glyph::Repeat2Bars, halfRepeat_->barline, height_ / 2, Role::Repeat);
        halfRepeat_.reset();
        return;
    }
    flushRepeat();
    switch (repeat) {
    case core::MeasureRepeat::None:
        break;
    case core::MeasureRepeat::One:
        glyphCentred(Glyph::Repeat1Bar, middle, height_ / 2, Role::Repeat);
        break;
    case core::MeasureRepeat::TwoFirst:
        halfRepeat_ = HalfRepeat{.barline = barline, .middle = middle, .measure = measure_};
        break;
    case core::MeasureRepeat::TwoSecond: // its first measure ended the line before
        glyphCentred(Glyph::Repeat2Bars, middle, height_ / 2, Role::Repeat);
        break;
    }
}

void StaffWriter::flushRepeat() {
    if (!halfRepeat_) {
        return;
    }
    const std::size_t drawing = std::exchange(measure_, halfRepeat_->measure);
    glyphCentred(Glyph::Repeat2Bars, halfRepeat_->middle, height_ / 2, Role::Repeat);
    measure_ = drawing;
    halfRepeat_.reset();
}

DisplayList StaffWriter::finish(double width) {
    list_.width = width;
    flushRepeat();
    close(width);
    std::vector<LineItem> staff;
    const double spacing = lines_ > 1 ? height_ / static_cast<double>(lines_ - 1) : 0.0;
    for (std::size_t i = 0; i < lines_; ++i) {
        const double y = spacing * static_cast<double>(i);
        staff.push_back(LineItem{.from = {0.0, y},
                                 .to = {width, y},
                                 .thickness = defaults_.staffLineThickness,
                                 .dash = 0.0,
                                 .role = Role::StaffLine,
                                 .measure = static_cast<std::uint32_t>(
                                     list_.measures.empty() ? 0 : list_.measures[0].index)});
    }
    list_.lines.insert(list_.lines.begin(), staff.begin(), staff.end());
    measureExtents(list_, font_, height_);
    return std::exchange(list_, DisplayList{});
}

void StaffWriter::clearItems() {
    halfRepeat_.reset();
    list_.voiceMask = 0;
    list_.glyphs.clear();
    list_.lines.clear();
    list_.beams.clear();
    list_.texts.clear();
    list_.curves.clear();
    list_.polygons.clear();
}

void StaffWriter::glyphCentred(Glyph which, double x, double y, Role role) {
    const BoundingBox& box = metrics(which).box;
    glyph(which, x - (box.southWest.x + box.northEast.x) / 2,
          y + (box.southWest.y + box.northEast.y) / 2, role);
}

void StaffWriter::text(std::string content, Point origin, double size, Role role, TextAlign align,
                       bool knockout) {
    TextItem item;
    item.text = std::move(content);
    item.origin = origin;
    item.size = size;
    item.align = align;
    item.knockout = knockout;
    item.role = role;
    item.voice = voice_;
    item.measure = static_cast<std::uint32_t>(measure_);
    markVoice(voice_);
    list_.texts.push_back(std::move(item));
}

void StaffWriter::curve(Point from, Point to, double height, double thickness, double endThickness,
                        Role role) {
    // Control points at a quarter and three quarters of the way, 4/3 of the
    // wanted height off the chord: the curve's middle then reaches `height`.
    const double lift = height * 4.0 / 3.0;
    const double dx = to.x - from.x;
    const double dy = to.y - from.y;
    CurveItem item;
    item.from = from;
    item.control1 = {from.x + dx / 4, from.y + dy / 4 + lift};
    item.control2 = {from.x + dx * 3 / 4, from.y + dy * 3 / 4 + lift};
    item.to = to;
    item.thickness = thickness;
    item.endThickness = endThickness;
    item.role = role;
    item.voice = voice_;
    item.measure = static_cast<std::uint32_t>(measure_);
    markVoice(voice_);
    list_.curves.push_back(item);
}

void StaffWriter::polygon(std::vector<Point> points, Role role) {
    PolygonItem item;
    item.points = std::move(points);
    item.role = role;
    item.voice = voice_;
    item.measure = static_cast<std::uint32_t>(measure_);
    markVoice(voice_);
    list_.polygons.push_back(std::move(item));
}

void StaffWriter::spread(double x, double top, double bottom, bool up, bool wavy, bool plainUp) {
    // Half waves kWave long whose control points stand kSwing off the line, so
    // that it swings about a fifth of a space either side.
    constexpr double kWave = 0.5;
    constexpr double kSwing = 0.27;
    constexpr double kWaveThickness = 0.12;
    constexpr double kLineThickness = 0.2;
    constexpr double kHead = 0.6;
    constexpr double kLongHead = 1.0; // of a straight line's
    const double tip = up ? top : bottom;
    const bool headed = !(up && wavy && plainUp);
    const double head = wavy ? kHead : kLongHead;
    const double join = tip + (up ? 1.0 : -1.0) * (headed ? head * 0.75 : 0.0);
    const double from = up ? join : top;
    const double to = up ? bottom : join;
    if (wavy) {
        const int halves = std::max(2, static_cast<int>(std::lround((to - from) / kWave)));
        const double length = (to - from) / halves;
        for (int i = 0; i < halves; ++i) {
            const double y = from + length * i;
            const double swing = i % 2 == 0 ? kSwing : -kSwing;
            list_.curves.push_back(CurveItem{.from = {x, y},
                                             .control1 = {x + swing, y + length / 3},
                                             .control2 = {x + swing, y + length * 2 / 3},
                                             .to = {x, y + length},
                                             .thickness = kWaveThickness,
                                             .endThickness = kWaveThickness,
                                             .role = Role::Arpeggio,
                                             .voice = currentVoice(),
                                             .measure = static_cast<std::uint32_t>(measure_)});
        }
        markVoice(currentVoice());
    } else {
        line({x, from}, {x, to}, kLineThickness, Role::Arpeggio);
    }
    if (headed) {
        const double half = kSpreadWidth / 2;
        const double base = tip + (up ? head : -head);
        polygon({{x - half, base}, {x + half, base}, {x, tip}}, Role::Arpeggio);
    }
}

double StaffWriter::timeSignature(const core::TimeSignature& time, double x, double middle) {
    const auto digitsWidth = [this](const std::string& digits) {
        double width = 0.0;
        for (const char digit : digits) {
            width += metrics(offsetGlyph(Glyph::TimeSig0, digit - '0')).advanceWidth;
        }
        return width;
    };
    const std::string numerator = std::to_string(time.numerator());
    const std::string denominator = std::to_string(time.denominator());
    const double width = std::max(digitsWidth(numerator), digitsWidth(denominator));
    const auto draw = [&](const std::string& digits, double y) {
        double cursor = x + (width - digitsWidth(digits)) / 2;
        for (const char digit : digits) {
            const Glyph which = offsetGlyph(Glyph::TimeSig0, digit - '0');
            glyph(which, cursor, y, Role::TimeSignature);
            cursor += metrics(which).advanceWidth;
        }
    };
    draw(numerator, middle - 1.0);
    draw(denominator, middle + 1.0);
    return x + width;
}

double StaffWriter::inkTop() const {
    return inkExtents(list_, font_, height_).top;
}

double StaffWriter::inkBottom() const {
    return inkExtents(list_, font_, height_).bottom;
}

Extents StaffWriter::inkBetween(double left, double right) const {
    return inkExtents(list_, font_, height_, left, right);
}

void StaffWriter::fermata(core::Fermata fermata, double centre, bool below) {
    using enum core::Fermata;
    if (fermata == None) {
        return;
    }
    const Glyph mark =
        fermata == Short  ? (below ? Glyph::FermataShortBelow : Glyph::FermataShortAbove)
        : fermata == Long ? (below ? Glyph::FermataLongBelow : Glyph::FermataLongAbove)
                          : (below ? Glyph::FermataBelow : Glyph::FermataAbove);
    const BoundingBox& box = metrics(mark).box;
    const double x = centre - (box.southWest.x + box.northEast.x) / 2;
    const Extents ink = inkBetween(x + box.southWest.x, x + box.northEast.x);
    // Its flat side towards the staff, kFermataGap from the ink.
    if (below) {
        glyph(mark, x, ink.bottom + kFermataGap + box.northEast.y, Role::Fermata);
    } else {
        glyph(mark, x, ink.top - kFermataGap + box.southWest.y, Role::Fermata);
    }
}

StaffWriter::TupletNumber StaffWriter::tupletNumber(int count) const {
    TupletNumber number{.digits = std::to_string(count),
                        .width = 0.0,
                        .top = std::numeric_limits<double>::lowest(),
                        .bottom = std::numeric_limits<double>::max()};
    for (const char digit : number.digits) {
        const BoundingBox& box = metrics(offsetGlyph(Glyph::Tuplet0, digit - '0')).box;
        number.width += box.width();
        number.top = std::max(number.top, box.northEast.y);
        number.bottom = std::min(number.bottom, box.southWest.y);
    }
    return number;
}

void StaffWriter::drawTupletNumber(const TupletNumber& number, double x, double origin) {
    double from = x - number.width / 2;
    for (const char digit : number.digits) {
        from = glyphFrom(offsetGlyph(Glyph::Tuplet0, digit - '0'), from, origin, Role::Tuplet);
    }
}

void StaffWriter::tupletBracket(const TupletNumber& number, double left, double right, double y,
                                bool above) {
    const double middle = (left + right) / 2;
    const double half =
        std::max((right - left) / 2, number.width / 2 + kTupletNumberGap + kTupletHook);
    left = middle - half;
    right = middle + half;
    const double hook = y + (above ? kTupletHook : -kTupletHook);
    const double thickness = defaults_.tupletBracketThickness;
    line({left, hook}, {left, y}, thickness, Role::Tuplet);
    line({left, y}, {middle - number.width / 2 - kTupletNumberGap, y}, thickness, Role::Tuplet);
    line({middle + number.width / 2 + kTupletNumberGap, y}, {right, y}, thickness, Role::Tuplet);
    line({right, y}, {right, hook}, thickness, Role::Tuplet);
    drawTupletNumber(number, middle, y + (number.top + number.bottom) / 2);
}

namespace {

// How the notes of a measure go into beams: beats of `length`, except one of
// three of `unit`, the note value the meter counts, after `before` beats when
// that is not negative.
struct BeamBeats {
    core::Fraction unit;
    core::Fraction length;
    std::int64_t before = -1;

    struct Beat {
        std::int64_t index = 0;
        core::Fraction end;
    };

    // The beat `when` is in.
    [[nodiscard]] Beat beatAt(const core::Fraction& when) const {
        const auto beatOf = [this](const core::Fraction& time) {
            const core::Fraction beats = time / length;
            return beats.numerator() / beats.denominator();
        };
        const std::int64_t index = beatOf(when);
        if (before < 0 || index < before) {
            return {.index = index, .end = length * core::Fraction(index + 1)};
        }
        const core::Fraction three = length * core::Fraction(before) + unit * core::Fraction(3);
        if (when < three) {
            return {.index = before, .end = three};
        }
        const std::int64_t later = beatOf(when - three);
        return {.index = before + 1 + later, .end = three + length * core::Fraction(later + 1)};
    }
};

// Calls `run(first, count)` for each run of notes with flags inside one of
// `beats`, those of a single note too.
void beamRuns(std::span<const RhythmItem> items, const BeamBeats& beats, const auto& run) {
    std::size_t first = 0;
    std::size_t count = 0;
    std::int64_t index = -1;
    const auto flush = [&] {
        if (count > 0) {
            run(first, count);
        }
        count = 0;
    };
    for (std::size_t i = 0; i < items.size(); ++i) {
        const RhythmItem& item = items[i];
        if (item.rest || beamCount(item.duration.value()) == 0) {
            flush();
            continue;
        }
        const BeamBeats::Beat beat = beats.beatAt(item.start);
        if (beat.end < item.start + item.duration.length()) {
            flush();
            continue;
        }
        if (beat.index != index) {
            flush();
            index = beat.index;
        }
        if (count == 0) {
            first = i;
        }
        ++count;
    }
    flush();
}

// The beats of `time` that beams keep to, for the notes of `items`.
BeamBeats beamBeats(std::span<const RhythmItem> items, const core::TimeSignature& time) {
    const core::Fraction unit = time.beatLength();
    const int count = time.numerator();
    const auto of = [&unit](int units) {
        return BeamBeats{.unit = unit, .length = unit * core::Fraction(units)};
    };
    if (time.denominator() < 8 || count == 1) {
        return of(1);
    }
    if (count % 3 == 0) {
        return of(3);
    }
    if (count % 2 == 0) { // 4/16 and 8/16 in quarters, as 4/4 has its sixteenths
        return of(count % 4 == 0 && time.denominator() > 8 ? 4 : 2);
    }
    BeamBeats best = of(2);
    best.before = 0;
    std::size_t most = 0;
    for (std::int64_t before = 0; before <= (count - 3) / 2; ++before) {
        BeamBeats tried = of(2);
        tried.before = before;
        std::size_t joined = 0;
        beamRuns(items, tried, [&joined](std::size_t /*first*/, std::size_t notes) {
            joined += notes > 1 ? notes : 0;
        });
        if (joined > most) {
            most = joined;
            best = tried;
        }
    }
    return best;
}

} // namespace

void beamGroups(std::span<const RhythmItem> items, const core::TimeSignature& time,
                std::vector<BeamGroup>& groups) {
    beamRuns(items, beamBeats(items, time), [&groups](std::size_t first, std::size_t count) {
        if (count > 1) {
            groups.push_back({.first = first, .last = first + count - 1});
        }
    });
}

std::vector<TupletSpan> tupletSpans(std::span<const RhythmItem> items) {
    std::vector<TupletSpan> spans;
    std::optional<TupletSpan> open;
    core::TupletGroupCloser closer;
    const auto close = [&] {
        if (open) {
            spans.push_back(*open);
            open.reset();
        }
        closer.reset();
    };
    for (std::size_t i = 0; i < items.size(); ++i) {
        const core::Duration& duration = items[i].duration;
        const core::Tuplet tuplet = duration.tuplet();
        if (open && open->tuplet != tuplet) {
            close();
        }
        if (tuplet.isNone()) {
            continue;
        }
        if (!open) {
            open = TupletSpan{.first = i, .last = i, .tuplet = tuplet};
        }
        open->last = i;
        if (closer.add(duration)) {
            close();
        }
    }
    close();
    return spans;
}

} // namespace ghostnote::notation::detail
