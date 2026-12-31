// SPDX-License-Identifier: AGPL-3.0-or-later
#include "technique_rows.hpp"

#include <ghostnote/notation/display_geometry.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace ghostnote::notation::detail {

namespace {

// In staff spaces.
constexpr double kRowGap = 0.5;     // between the staff's ink and the first row
constexpr double kMarkClear = 0.5;  // marks closer than this side by side do not share a height
constexpr double kBaseline = 0.2;   // of a text over the bottom of its row
constexpr double kLabelClear = 0.2; // between two labels of a row; the second is left out if less
constexpr double kLabelSize = 1.55; // "let ring", "T", "S", "P"
constexpr double kRunLift = 0.35;   // a wave ends this much before its note's end

constexpr double kPalmMuteSize = 1.5;
constexpr double kPalmMuteBaseline = 0.3;
constexpr double kPalmMuteLabelGap = 0.45;
constexpr double kPalmMuteReach = 0.85; // a bar goes past the centres of its columns
constexpr double kPalmMuteMiddle = 0.82;
constexpr double kPalmMuteBar = 0.5;
constexpr double kPalmMuteDash = 0.5;
constexpr double kPalmMuteDashWidth = 0.2;
constexpr double kRunHeight = 1.7; // of palm mutes and let ring

constexpr double kLetRingBefore = 0.3; // the words start before their first note
constexpr double kLetRingGap = 0.4;
constexpr double kLetRingLine = 0.17;
constexpr double kLetRingY = 0.6;
constexpr double kLetRingTail = 1.0;
constexpr double kLetRingRise = 0.7;
constexpr double kLetRingLeast = 0.8; // a shorter line is left out

constexpr double kWaveBefore = 0.2;
constexpr double kWaveLeast = 1.1;
constexpr double kWaveMiddle = 0.82;
constexpr double kWaveSlight = 1.45; // the room a wave takes over the bottom of its row
constexpr double kWaveWide = 1.75;

constexpr double kOrnamentScale = 0.8;
constexpr double kFretSize = 1.25; // the frets over a sign
constexpr double kFretGap = 0.35;  // between a sign and them
constexpr double kOtherFretSize = 1.3;
constexpr double kTrillGap = 0.1;    // between "tr" and its wave
constexpr double kTrillClear = 0.4;  // and between the wave and the next sign
constexpr double kTrillLeast = 1.2;  // a shorter wave is left out
constexpr double kTrillMiddle = 0.7; // of the wave over the bottom of the row

constexpr double kHarmonicSize = 1.25;
constexpr double kNodeBaseline = 1.45;

constexpr double kWhammyHeight = 2.75;
constexpr double kWhammyWritten = 1.5; // the written pitch over the bottom of the row
constexpr double kWhammyLowest = 0.25;
constexpr double kWhammyLabel = 1.75;
constexpr double kWhammySize = 1.35;
constexpr double kWhammyNameSize = 1.25; // "w/bar"
constexpr double kWhammyNameY = 0.95;
constexpr double kWhammyNameGap = 0.4;
constexpr double kWhammyStroke = 0.21;
constexpr double kWhammyLeast = 1.0;

constexpr double kStrokeScale = 0.85; // of an arrow for the pick
constexpr double kPickBesideFingers = 0.3;
constexpr double kTremoloScale = 0.85;
constexpr double kTremoloStem = 2.5;
constexpr double kHandScale = 0.9;   // of a tap with the fretting hand, a golpe and a fade
constexpr double kWordsBefore = 0.6; // "pizz." starts this much before its column's centre

template <class Item>
Item& tagged(Item& item, const MarkPlace& place, Role role) {
    item.role = role;
    item.voice = place.voice;
    item.measure = static_cast<std::uint32_t>(place.measure);
    return item;
}

LineItem lineOf(Point from, Point to, double thickness, const MarkPlace& place, Role role) {
    LineItem item;
    item.from = from;
    item.to = to;
    item.thickness = thickness;
    return tagged(item, place, role);
}

// What the words of a row are part of.
Role roleOf(Row row) {
    switch (row) {
    case Row::Bend:
        return Role::Bend;
    case Row::Whammy:
        return Role::Whammy;
    case Row::Ornament:
        return Role::Ornament;
    case Row::PalmMute:
        return Role::PalmMute;
    case Row::LetRing:
        return Role::LetRing;
    case Row::Harmonic:
        return Role::Harmonic;
    default:
        return Role::Technique; // "T", "S", "P" and the wah pedal's marks
    }
}

// Whether a label from `left` to `to` is clear of the one before it in its row,
// which ended at `right`; it is then the one the next has to be clear of.
bool fits(double& right, double left, double to) {
    if (left < right + kLabelClear) {
        return false;
    }
    right = to;
    return true;
}

// Where to centre a label `half` its width either side, as near `centre` as the
// one before leaves room for, which ended at `right`; nullopt to leave it out,
// when it has no room there and only says the same.
std::optional<double> labelCentre(double& right, double centre, double half, bool same) {
    const double clear = std::max(centre, right + kLabelClear + half);
    if (clear > centre + kEpsilon && same) {
        return std::nullopt;
    }
    right = clear + half;
    return clear;
}

} // namespace

std::string toneText(int cents) {
    static constexpr std::array<const char*, 4> kQuarters{"", "\u00BC", "\u00BD", "\u00BE"};
    const long quarters = std::lround(std::abs(cents) / 50.0);
    std::string text = quarters >= 4 ? std::to_string(quarters / 4) : std::string();
    return text + kQuarters.at(static_cast<std::size_t>(quarters % 4));
}

void waveLine(DisplayList& list, Point from, Point to, double amplitude, double period,
              CurveItem pen) {
    // A cubic whose control points are both c high is 3/4 c high in its middle,
    // and leaves its ends as steeply as a sine does.
    constexpr double kSineControl = 0.3642;
    const double length = to.x - from.x;
    const int halves = std::max(2, static_cast<int>(std::lround(length / period * 2)));
    const double half = length / halves;
    double height = -amplitude / 0.75;
    list.curves.reserve(list.curves.size() + static_cast<std::size_t>(halves));
    for (int i = 0; i < halves; ++i) {
        const double left = from.x + half * i;
        pen.from = {left, from.y};
        pen.control1 = {left + half * kSineControl, from.y + height};
        pen.control2 = {left + half * (1 - kSineControl), from.y + height};
        pen.to = {left + half, from.y};
        list.curves.push_back(pen);
        height = -height;
    }
}

void TechniqueRows::reserve(Row row, double left, double right, double height, double bottom) {
    spans_[static_cast<std::size_t>(row)].push_back(
        Span{.left = left, .right = right, .height = height, .bottom = bottom});
}

double TechniqueRows::stepOver(Row row, double left, double right, double height) const {
    const std::vector<Span>& spans = spans_[static_cast<std::size_t>(row)];
    if (spans.empty() || spans.back().right <= left || right <= spans.back().left ||
        height <= spans.back().bottom) {
        return 0.0;
    }
    return spans.back().height;
}

bool TechniqueRows::empty() const noexcept {
    return !palmMute_.open && !letRing_.open &&
           std::ranges::all_of(spans_, [](const std::vector<Span>& row) { return row.empty(); });
}

void TechniqueRows::text(Row row, std::string content, Point origin, double size,
                         const MarkPlace& place, TextAlign align, TextFace face) {
    TextItem item;
    item.text = std::move(content);
    item.origin = origin;
    item.size = size;
    item.align = align;
    item.face = face;
    ink(row).texts.push_back(std::move(tagged(item, place, roleOf(row))));
}

void TechniqueRows::sign(Row row, Glyph glyph, double centre, const MarkPlace& place, Role role,
                         double scale, double lift) {
    const BoundingBox& box = font_.metrics(glyph).box;
    const double half = box.width() * scale / 2;
    const double height = lift + box.height() * scale;
    // A strum moves aside for the pick stroke it goes with, an articulation is
    // over the others of its note, and a trill's frets are over its sign.
    const bool alone = row != Row::Stroke && row != Row::Articulation && row != Row::Ornament;
    const double over = alone ? stepOver(row, centre - half, centre + half, height) : 0.0;
    GlyphItem item;
    item.origin = {centre - (box.southWest.x + box.northEast.x) * scale / 2,
                   -over - lift + box.southWest.y * scale};
    item.scale = scale;
    item.glyph = glyph;
    ink(row).glyphs.push_back(tagged(item, place, role));
    reserve(row, centre - half, centre + half, over + height, over);
}

void TechniqueRows::styled(const ColumnTechniques& marks, const MarkPlace& place) {
    const bool picked = marks.styledPick != core::PickStroke::None;
    const double letters = textWidth(marks.styledFingers, kLabelSize, TextFace::Italic);
    double left = place.centre - letters / 2;
    if (picked) {
        const bool down = marks.styledPick == core::PickStroke::Down;
        const bool arrows = drawings_.stroke == StrokeDrawing::Arrows;
        const Glyph glyph = arrows ? (down ? Glyph::ArrowBlackDown : Glyph::ArrowBlackUp)
                                   : (down ? Glyph::StringsDownBow : Glyph::StringsUpBow);
        const double width = font_.metrics(glyph).box.width() * kStrokeScale;
        // The pick and the fingers of a chord side by side.
        const double beside = letters > 0.0 ? letters + kPickBesideFingers : 0.0;
        sign(Row::Stroke, glyph, place.centre - beside / 2, place, Role::PlayedStroke, kStrokeScale,
             arrows ? 0.1 : 0.2);
        left = place.centre + (width + kPickBesideFingers - letters) / 2;
    }
    if (letters > 0.0) {
        text(Row::Stroke, marks.styledFingers, {left, -kBaseline}, kLabelSize, place,
             TextAlign::Left, TextFace::Italic);
        ink(Row::Stroke).texts.back().role = Role::PlayedStroke;
        reserve(Row::Stroke, left, left + letters, kRunHeight);
    }
}

void TechniqueRows::extend(Run& run, const MarkPlace& place) {
    if (!run.open) {
        run =
            Run{.open = true, .from = place.centre, .measure = place.measure, .voice = place.voice};
    } else if (run.voice != place.voice) {
        run.voice = 0;
    }
    run.last = place.centre;
    run.to = place.end;
    run.lastMeasure = place.measure;
}

void TechniqueRows::column(const ColumnTechniques& marks, const MarkPlace& place) {
    const MarkVoices& voices = marks.voices;
    if (marks.palmMute) {
        extend(palmMute_, place.of(voices.palmMute));
        palmMute_.palm = palmMute_.palm ? palmMute_.palm : marks.palmMute;
        palmMute_.lastPalm = marks.palmMute;
        palmMute_.partial = palmMute_.partial || marks.palmMute.partial();
    } else {
        closePalmMute(false, place.end);
    }
    if (marks.letRing) {
        extend(letRing_, place.of(voices.letRing));
    } else {
        closeLetRing(false, place.end);
    }
    if (marks.vibrato != core::Vibrato::None) {
        vibrato(marks.vibrato, place.of(voices.vibrato));
    }
    if (marks.whammy.isEmpty()) {
        whammyRun_ = whammyRun_ && marks.barVibrato != core::Vibrato::None;
    } else {
        whammy(marks.whammy, place.of(voices.whammy));
    }
    if (marks.harmonic != core::HarmonicKind::None) {
        harmonic(marks.harmonic, {}, place.of(voices.harmonic));
    }
    if (marks.barVibrato != core::Vibrato::None) {
        barVibrato(marks.barVibrato, place.of(voices.barVibrato));
    }
    if (marks.fade != core::Fade::None) {
        sign(Row::Fade,
             marks.fade == core::Fade::In    ? Glyph::GuitarFadeIn
             : marks.fade == core::Fade::Out ? Glyph::GuitarFadeOut
                                             : Glyph::GuitarVolumeSwell,
             place.centre, place.of(voices.fade), Role::Technique, kHandScale);
    }
    if (marks.golpe) {
        sign(Row::Golpe, Glyph::GuitarGolpe, place.centre, place.of(voices.golpe), Role::Technique,
             kHandScale);
    }
    if (marks.pizzicato != core::Pizzicato::None) {
        words(Row::Bow, marks.pizzicato == core::Pizzicato::Arco ? "arco" : "pizz.",
              place.of(voices.pizzicato));
    }
    if (marks.pickScrape != core::PickScrape::None) { // where no string of its own shows it
        words(Row::Scrape, "p.s.", place.of(voices.pickScrape));
    }
    if (marks.bass == core::BassTechnique::LeftTap) {
        sign(Row::Bass, Glyph::LeftHandTapping, place.centre, place.of(voices.bass),
             Role::Technique, kHandScale);
    } else if (marks.bass != core::BassTechnique::None) {
        static constexpr std::array<const char*, 4> kLetters{"", "T", "S", "P"};
        std::string letter = kLetters.at(static_cast<std::size_t>(marks.bass));
        const double half = textWidth(letter, kLabelSize) / 2;
        text(Row::Bass, std::move(letter), {place.centre, -kBaseline}, kLabelSize,
             place.of(voices.bass), TextAlign::Centre, TextFace::Regular);
        reserve(Row::Bass, place.centre - half, place.centre + half, 1.5);
    }
    // A strum is an arrow the way the pick goes, as strumming patterns write
    // it; a pick stroke beside it moves aside.
    const bool picked = marks.pickStroke != core::PickStroke::None;
    const bool strummed =
        marks.strum != core::Strum::None && marks.strumStyle != core::StrumStyle::Rasgueado;
    if (marks.strum != core::Strum::None && !strummed) {
        std::string word = "rasg.";
        const double half = textWidth(word, kLabelSize, TextFace::Italic) / 2;
        const double over =
            stepOver(Row::Rasgueado, place.centre - half, place.centre + half, kRunHeight);
        text(Row::Rasgueado, std::move(word), {place.centre, -over - kBaseline}, kLabelSize,
             place.of(voices.strum), TextAlign::Centre, TextFace::Italic);
        reserve(Row::Rasgueado, place.centre - half, place.centre + half, over + kRunHeight, over);
    }
    const double aside = picked && strummed ? 0.75 : 0.0;
    if (picked) {
        const bool down = marks.pickStroke == core::PickStroke::Down;
        if (drawings_.stroke == StrokeDrawing::Arrows) {
            sign(Row::Stroke, down ? Glyph::ArrowBlackDown : Glyph::ArrowBlackUp,
                 place.centre - aside, place.of(voices.pickStroke), Role::Stroke, kStrokeScale,
                 0.1);
        } else {
            sign(Row::Stroke, down ? Glyph::StringsDownBow : Glyph::StringsUpBow,
                 place.centre - aside, place.of(voices.pickStroke), Role::Stroke);
        }
    }
    if (strummed) {
        sign(Row::Stroke,
             marks.strum == core::Strum::Down ? Glyph::ArrowBlackDown : Glyph::ArrowBlackUp,
             place.centre + aside, place.of(voices.strum), Role::Stroke, 1.0, 0.1);
    }
    if (!picked && marks.strum == core::Strum::None) {
        styled(marks, place.of(voices.styled));
    }
    // The wah pedal: "o" for open, "+" for closed, as Guitar Pro writes it.
    if (marks.wah != core::Wah::None) {
        text(Row::Wah, marks.wah == core::Wah::Open ? "o" : "+", {place.centre, -kBaseline},
             kLabelSize, place.of(voices.wah), TextAlign::Centre, TextFace::Regular);
        reserve(Row::Wah, place.centre - 0.45, place.centre + 0.45, 1.5);
    }
    if (marks.tremoloStrokes > 0) {
        tremolo(marks.tremoloStrokes, place.of(voices.tremolo));
    }
}

void TechniqueRows::bend(int cents, const MarkPlace& place) {
    std::string figure = toneText(cents);
    const double half = textWidth(figure, kLabelSize, TextFace::Bold) / 2;
    text(Row::Bend, std::move(figure), {place.centre, -kBaseline}, kLabelSize, place,
         TextAlign::Centre, TextFace::Bold);
    reserve(Row::Bend, place.centre - half, place.centre + half, kRunHeight);
}

void TechniqueRows::words(Row row, std::string content, const MarkPlace& place) {
    const double left = std::max(0.0, place.centre - kWordsBefore);
    const double width = textWidth(content, kLabelSize, TextFace::Italic);
    const double over = stepOver(row, left, left + width, kRunHeight);
    text(row, std::move(content), {left, -over - kBaseline}, kLabelSize, place, TextAlign::Left,
         TextFace::Italic);
    reserve(row, left, left + width, over + kRunHeight, over);
}

// The wave of a vibrato made with the bar, in the bar's row: its depth is not
// written, as no file says it (ADR-0478). The first of a run says "w/bar" before
// it; a curve on the same beat, or on one too near, is under it.
void TechniqueRows::barVibrato(core::Vibrato vibrato, const MarkPlace& place) {
    double start = place.centre + kWaveBefore;
    if (!std::exchange(whammyRun_, true)) {
        start += barName(place, kBaseline);
    }
    const double height = vibrato == core::Vibrato::Wide ? kWaveWide : kWaveSlight;
    wave(Row::Whammy, vibrato, start, Role::Whammy, place,
         stepOver(Row::Whammy, start - kWaveBefore, waveEnd(start, place), height));
}

// "w/bar" before what the bar does at `place`, `baseline` over the bottom of its
// row or over what is there. Returns how far it pushes that to the right.
double TechniqueRows::barName(const MarkPlace& place, double baseline) {
    const double width = textWidth("w/bar", kWhammyNameSize, TextFace::Bold);
    const double left = std::max(0.0, place.centre - width - kWhammyNameGap);
    const double height = baseline + kWhammyNameSize * kTextAscent;
    const double over = stepOver(Row::Whammy, left, left + width, height);
    text(Row::Whammy, "w/bar", {left, -over - baseline}, kWhammyNameSize, place, TextAlign::Left,
         TextFace::Bold);
    reserve(Row::Whammy, left, left + width, over + height, over);
    return std::max(0.0, left + width + kWhammyNameGap - place.centre);
}

double TechniqueRows::waveEnd(double start, const MarkPlace& place) {
    return std::max(place.end - kRunLift, start - kWaveBefore + kWaveLeast);
}

void TechniqueRows::wave(Row row, core::Vibrato vibrato, double start, Role role,
                         const MarkPlace& place, double over) {
    const bool wide = vibrato == core::Vibrato::Wide;
    const double from = start - kWaveBefore;
    const double to = waveEnd(start, place);
    const double middle = -over - kWaveMiddle;
    CurveItem pen;
    pen.thickness = pen.endThickness = wide ? 0.27 : 0.23;
    waveLine(ink(row), {from, middle}, {to, middle}, wide ? 0.6 : 0.33, wide ? 1.75 : 1.25,
             tagged(pen, place, role));
    reserve(row, from, to, over + (wide ? kWaveWide : kWaveSlight), over);
}

void TechniqueRows::ornament(Glyph glyph, std::string frets, const MarkPlace& place) {
    const BoundingBox& box = font_.metrics(glyph).box;
    const double half = box.width() * kOrnamentScale / 2;
    sign(Row::Ornament, glyph, place.centre, place, Role::Ornament, kOrnamentScale);
    settleTrill(place.centre - half - kTrillClear);
    if (glyph == Glyph::OrnamentTrill) {
        trill_ = PendingTrill{.from = place.centre + half + kTrillGap, .place = place};
    }
    const double width = textWidth(frets, kFretSize, TextFace::Bold) / 2;
    if (!frets.empty() && fits(fretsRight_, place.centre - width, place.centre + width)) {
        const double y = kBaseline + box.height() * kOrnamentScale + kFretGap;
        text(Row::Ornament, std::move(frets), {place.centre, -y}, kFretSize, place);
        reserve(Row::Ornament, place.centre - width, place.centre + width,
                y + capHeight(kFretSize) + kBaseline);
    }
}

// The wave of the last trill, now that where the next sign starts is known.
void TechniqueRows::settleTrill(double limit) {
    if (!trill_) {
        return;
    }
    const PendingTrill trill = *std::exchange(trill_, std::nullopt);
    const double to = std::min(trill.place.end - kRunLift, limit);
    if (to - trill.from < kTrillLeast) {
        return;
    }
    CurveItem pen;
    pen.thickness = pen.endThickness = 0.2;
    waveLine(ink(Row::Ornament), {trill.from, -kTrillMiddle}, {to, -kTrillMiddle}, 0.24, 0.8,
             tagged(pen, trill.place, Role::Ornament));
    reserve(Row::Ornament, trill.from, to, 1.1);
}

void TechniqueRows::otherFrets(const std::string& frets, const MarkPlace& place) {
    std::string label = "(" + frets + ")";
    const double half = textWidth(label, kOtherFretSize, TextFace::Bold) / 2;
    if (!fits(fretsRight_, place.centre - half, place.centre + half)) {
        return;
    }
    text(Row::Ornament, std::move(label), {place.centre, -kBaseline}, kOtherFretSize, place);
    reserve(Row::Ornament, place.centre - half, place.centre + half, 1.35);
}

void TechniqueRows::harmonic(core::HarmonicKind kind, std::string node, const MarkPlace& place) {
    const char* label = nullptr;
    switch (kind) {
    case core::HarmonicKind::Artificial:
        label = "A.H.";
        break;
    case core::HarmonicKind::Pinch:
        label = "P.H.";
        break;
    case core::HarmonicKind::Tapped:
        label = "T.H.";
        break;
    case core::HarmonicKind::Semi:
        label = "S.H.";
        break;
    case core::HarmonicKind::None:
    case core::HarmonicKind::Natural:
        return; // a natural one is written on its number
    }
    const double half = textWidth(label, kHarmonicSize, TextFace::Bold) / 2;
    const bool same = std::exchange(harmonic_, kind) == kind;
    if (const auto centre = labelCentre(harmonicRight_, place.centre, half, same)) {
        text(Row::Harmonic, label, {*centre, -kBaseline}, kHarmonicSize, place);
        reserve(Row::Harmonic, *centre - half, *centre + half, 1.25);
    }
    const double wide = textWidth(node, kHarmonicSize, TextFace::Bold) / 2;
    if (!node.empty() && fits(nodeRight_, place.centre - wide, place.centre + wide)) {
        text(Row::Harmonic, std::move(node), {place.centre, -kNodeBaseline}, kHarmonicSize, place);
        reserve(Row::Harmonic, place.centre - wide, place.centre + wide, 2.5);
    }
}

// Tremolo picking: the slashes across a short stem, the picture a note's stem
// gives them (ADR-0101), so that they do not read as dashes (ADR-0190).
void TechniqueRows::tremolo(int strokes, const MarkPlace& place) {
    const Glyph slashes = tremoloGlyph(strokes); // or a buzz roll's "z"
    const BoundingBox& box = font_.metrics(slashes).box;
    const double middle = -kBaseline - kTremoloStem / 2;
    GlyphItem item;
    item.origin = {place.centre - (box.southWest.x + box.northEast.x) * kTremoloScale / 2,
                   middle + (box.southWest.y + box.northEast.y) * kTremoloScale / 2};
    item.scale = kTremoloScale;
    item.glyph = slashes;
    ink(Row::Tremolo).glyphs.push_back(tagged(item, place, Role::Technique));
    ink(Row::Tremolo)
        .lines.push_back(lineOf({place.centre, -kBaseline},
                                {place.centre, -kBaseline - kTremoloStem},
                                font_.defaults().stemThickness, place, Role::Technique));
    const double half = box.width() * kTremoloScale / 2;
    reserve(Row::Tremolo, place.centre - half, place.centre + half, kBaseline + kTremoloStem);
}

// A whammy bar: its curve from the column's centre towards the next column, the
// deeper the farther the bar goes, and how far over its middle, so that no label
// reaches the next note. The first of a run says "w/bar" before it.
void TechniqueRows::whammy(const core::BendCurve& curve, const MarkPlace& place) {
    const std::vector<core::BendPoint>& points = curve.points();
    int lowest = 0;
    int highest = 0;
    for (const core::BendPoint& point : points) {
        lowest = std::min(lowest, point.cents);
        highest = std::max(highest, point.cents);
    }
    const int farthest = std::max(-lowest, highest);
    const bool both = lowest < 0 && highest > 0;
    const double reach =
        std::min(both ? 0.62 : kWhammyWritten - kWhammyLowest, 0.45 + farthest / 200.0 * 0.6);
    const double written = lowest == 0 ? kWhammyLowest
                           : both      ? (kWhammyWritten + kWhammyLowest) / 2
                                       : kWhammyWritten;
    const double width = std::max(kWhammyLeast, place.end - place.centre);
    const auto at = [&](int position, int cents) {
        return Point{place.centre + width * position / 100.0,
                     -written - (farthest == 0 ? 0.0 : reach * cents / farthest)};
    };
    DisplayList& out = ink(Row::Whammy);
    const auto segment = [&](Point from, Point to) {
        out.lines.push_back(lineOf(from, to, kWhammyStroke, place, Role::Whammy));
    };
    // Pushed or pulled before the attack: upright from the written pitch.
    if (points.front().cents != 0) {
        segment(at(points.front().position, 0), at(points.front().position, points.front().cents));
    }
    for (std::size_t i = 1; i < points.size(); ++i) {
        segment(at(points[i - 1].position, points[i - 1].cents),
                at(points[i].position, points[i].cents));
    }
    if (points.size() == 1) {
        segment(at(0, points.front().cents), at(100, points.front().cents));
    }
    double right = place.centre + width;
    if (!std::exchange(whammyRun_, true)) {
        barName(place, kWhammyNameY);
    }
    const int depth = core::whammyCents(curve);
    if (std::string label = toneText(depth); !label.empty()) {
        label.insert(0, depth > 0 ? "+" : "");
        const double half = textWidth(label, kWhammySize, TextFace::Bold) / 2;
        const bool same = std::exchange(whammyDepth_, depth) == depth;
        if (const auto centre = labelCentre(whammyRight_, place.centre + width / 2, half, same)) {
            text(Row::Whammy, std::move(label), {*centre, -kWhammyLabel}, kWhammySize, place,
                 TextAlign::Centre, TextFace::Bold);
            right = std::max(right, whammyRight_);
        }
    }
    reserve(Row::Whammy, place.centre, right, kWhammyHeight);
}

// "P.M." once along the line, before the first muted note, and again after a
// measure without any; then a bar, or dashes, over the muted notes. A sleeve
// needs nothing over them: its "P.M." is right over the first one. Notes that have less
// than all of the palm on say how much, or from how much to how much (ADR-0523).
void TechniqueRows::closePalmMute(bool cut, double end) {
    if (!palmMute_.open) {
        return;
    }
    const Run run = palmMute_;
    palmMute_.open = false;
    const MarkPlace place{
        .centre = run.from, .end = run.to, .measure = run.measure, .voice = run.voice};
    double from = run.from - kPalmMuteReach;
    const double to = cut ? std::max(run.last, end) : run.last + kPalmMuteReach;
    const bool sleeve = drawings_.palmMute == PalmMuteDrawing::Sleeve;
    double left = from;
    if (!named_ || run.partial || run.measure > namedUntil_ + 1) {
        const std::string label =
            !run.partial ? std::string("P.M.")
            : run.palm == run.lastPalm
                ? std::format("P.M. {} %", run.palm.percent)
                : std::format("P.M. {}\u2013{} %", run.palm.percent, run.lastPalm.percent);
        const double width = textWidth(label, kPalmMuteSize, TextFace::Bold);
        if (sleeve) { // which is on the string: the label is over its first note
            left = std::max(0.0, std::min(from, end - width));
            from = left + width;
        } else {
            left = std::max(0.0, from - width - kPalmMuteLabelGap);
            from = std::max(from, left + width + kPalmMuteLabelGap);
        }
        text(Row::PalmMute, label, {left, -kPalmMuteBaseline}, kPalmMuteSize, place,
             TextAlign::Left);
    }
    named_ = !run.partial; // the next says how much it has, if only all of it
    namedUntil_ = run.lastMeasure;
    if (sleeve) {
        if (left < from) {
            reserve(Row::PalmMute, left, from, kRunHeight); // the tablature draws the sleeve
        }
        return;
    }
    DisplayList& out = ink(Row::PalmMute);
    LineItem line =
        lineOf({from, -kPalmMuteMiddle}, {std::max(to, from + kPalmMuteDash), -kPalmMuteMiddle},
               kPalmMuteBar, place, Role::PalmMute);
    if (drawings_.palmMute == PalmMuteDrawing::Dashes) {
        line.thickness = kPalmMuteDashWidth;
        line.dash = kPalmMuteDash;
        if (!cut) {
            out.lines.push_back(lineOf(line.to, {line.to.x, -kBaseline}, kPalmMuteDashWidth, place,
                                       Role::PalmMute));
        }
    }
    reserve(Row::PalmMute, left, line.to.x, kRunHeight);
    out.lines.push_back(line);
}

// "let ring" and a thin line as long as the notes ring, which opens upwards at
// its end: nothing a palm mute's bar can be taken for.
void TechniqueRows::closeLetRing(bool cut, double end) {
    if (!letRing_.open) {
        return;
    }
    const Run run = letRing_;
    letRing_.open = false;
    const MarkPlace place{
        .centre = run.from, .end = run.to, .measure = run.measure, .voice = run.voice};
    const double width = textWidth("let ring", kLabelSize, TextFace::Italic);
    const double left = std::max(0.0, std::min(run.from - kLetRingBefore, end - width));
    // Words that would run into the ones before are left out, which say it
    // already: the line alone goes on from where they end.
    const bool named = fits(letRingRight_, left, left + width);
    const double from = named ? left + width + kLetRingGap
                              : std::max(run.from - kLetRingBefore, letRingRight_ + kLetRingGap);
    const double to = cut ? std::max(run.to, end) : run.to;
    const bool lined = to - from >= kLetRingLeast;
    if (named) {
        text(Row::LetRing, "let ring", {left, -kBaseline}, kLabelSize, place, TextAlign::Left,
             TextFace::Italic);
        reserve(Row::LetRing, left, std::max(to, left + width), kRunHeight);
    } else if (lined) {
        reserve(Row::LetRing, from, to, kRunHeight);
    }
    if (!lined) {
        return;
    }
    const double turn = cut ? to : std::max(from, to - kLetRingTail);
    DisplayList& out = ink(Row::LetRing);
    if (turn > from) {
        out.lines.push_back(
            lineOf({from, -kLetRingY}, {turn, -kLetRingY}, kLetRingLine, place, Role::LetRing));
    }
    if (!cut) {
        CurveItem tail;
        tail.from = {turn, -kLetRingY};
        tail.control1 = {turn + (to - turn) * 0.5, -kLetRingY};
        tail.control2 = {turn + (to - turn) * 0.85, -kLetRingY - kLetRingRise * 0.35};
        tail.to = {to, -kLetRingY - kLetRingRise};
        tail.thickness = tail.endThickness = kLetRingLine;
        out.curves.push_back(tagged(tail, place, Role::LetRing));
    }
}

double TechniqueRows::liftOver(std::span<const Span> spans) const {
    double lift = 0.0;
    auto under = skyline_.begin();
    for (const Span& span : spans) {
        while (under != skyline_.end() && under->right <= span.left - kMarkClear) {
            ++under;
        }
        for (auto it = under; it != skyline_.end() && it->left < span.right + kMarkClear; ++it) {
            lift = std::max(lift, it->height);
        }
    }
    return lift;
}

// `spans` apart and in order, over everything the skyline has under them.
void TechniqueRows::raise(std::span<const Span> spans, double lift) {
    std::vector<Span> next;
    next.reserve(skyline_.size() + 2 * spans.size());
    auto old = skyline_.begin();
    for (const Span& span : spans) {
        for (; old != skyline_.end() && old->right <= span.left; ++old) {
            next.push_back(*old);
        }
        if (old != skyline_.end() && old->left < span.left) {
            next.push_back(Span{.left = old->left, .right = span.left, .height = old->height});
        }
        next.push_back(Span{.left = span.left, .right = span.right, .height = lift + span.height});
        while (old != skyline_.end() && old->right <= span.right) {
            ++old;
        }
        if (old != skyline_.end()) {
            old->left = std::max(old->left, span.right);
        }
    }
    next.insert(next.end(), old, skyline_.end());
    skyline_ = std::move(next);
}

void TechniqueRows::place(DisplayList& list, double top, double end, const ColumnTechniques& next) {
    closePalmMute(next.palmMute, end);
    closeLetRing(next.letRing, end);
    settleTrill(end);
    const double base = std::min(top, 0.0) - kRowGap;
    skyline_.clear();
    for (std::size_t row = 0; row < kRowCount; ++row) {
        std::vector<Span>& spans = spans_[row];
        if (spans.empty()) {
            continue;
        }
        std::ranges::stable_sort(spans, {}, &Span::left);
        // Marks of one row that meet become one, as high as the higher.
        std::size_t kept = 0;
        for (std::size_t i = 1; i < spans.size(); ++i) {
            if (spans[i].left <= spans[kept].right) {
                spans[kept].right = std::max(spans[kept].right, spans[i].right);
                spans[kept].height = std::max(spans[kept].height, spans[i].height);
            } else {
                spans[++kept] = spans[i];
            }
        }
        spans.resize(kept + 1);
        const double lift = liftOver(spans);
        raise(spans, lift);
        bottom_[row] = base - lift;
        shift(items_[row], 0.0, bottom_[row]);
        append(list, std::move(items_[row]));
        items_[row] = DisplayList{};
        spans.clear();
    }
    named_ = whammyRun_ = false;
    letRingRight_ = whammyRight_ = fretsRight_ = harmonicRight_ = nodeRight_ = kNowhere;
    whammyDepth_ = 0;
    harmonic_ = core::HarmonicKind::None;
}

} // namespace ghostnote::notation::detail
