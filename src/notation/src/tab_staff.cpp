// SPDX-License-Identifier: AGPL-3.0-or-later
// Tablature of a fretted staff: fret numbers on string lines and guitar
// techniques (ADR-0012).
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "layout_common.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::notation::detail {

namespace {

using core::Fraction;

constexpr double kLineSpace = 1.5; // between string lines
constexpr double kFretSize = 1.8;  // font size of fret numbers
// A fret number in parentheses (a ghost note) is this much smaller, so that its
// parentheses, which reach below the baseline and above the digits, stay clear
// of the fret numbers on the strings next to it (ADR-0150). A tied note's, not
// struck again, is as small, without them (ADR-0476).
constexpr double kSoftScale = 0.8;
constexpr double kFretPadding = 0.12;   // around a fret number, in its column's ink
constexpr double kArcGap = 0.15;        // between a fret number and a hammer-on arc
constexpr double kArcHeight = 0.45;     // of hammer-on and pull-off arcs
constexpr double kArcInset = 0.25;      // arcs start this share of a number's width in
constexpr double kArcLabelSize = 1.3;   // "H" and "P"
constexpr double kArcLabelGap = 0.12;   // between an arc and its label
constexpr double kSlideGap = 0.15;      // between a slide line and its fret numbers
constexpr double kSlideRise = 0.3;      // half the height a slide line climbs
constexpr double kSlideOff = 1.0;       // slides into and out of a note
constexpr double kLineThickness = 0.12; // slides and bends
constexpr double kBendGap = 0.1;        // between a fret number and its bend
constexpr double kBendWidth = 0.9;      // horizontal run of a bend or release arrow
constexpr double kArrowLength = 0.5;
constexpr double kArrowWidth = 0.45;
constexpr double kBendLabelSize = 1.45;
constexpr double kBendLabelGap = 0.2;  // between an arrowhead and its label
constexpr double kReleaseDrop = 0.6;   // a release ends this far above its string
constexpr double kRunEndGap = 0.3;     // a technique run ends before the next column
constexpr double kRhythmGap = 0.8;     // between the last string and the rhythm stems
constexpr double kRhythmStem = 2.5;    // rhythm stems of quarters and shorter
constexpr double kRhythmDotGap = 0.3;  // between a rhythm stem and its dots
constexpr double kRhythmDotRise = 0.9; // dots this far above the end of their stem
constexpr double kDotSeparation = 0.25;
constexpr double kGraceGap = 0.4;          // between grace fret numbers, and before their column
constexpr double kTieStub = 0.9;           // a tie from the line before, left of its number
constexpr double kMarkGap = 0.3;           // under an accent or a staccato dot, and between two
constexpr double kPrebendGap = 0.25;       // between those marks and a prebend's line
constexpr double kCaesuraTop = 1.0;        // a caesura's foot, under the top line
constexpr double kOtherFretSize = 1.3;     // "(10)", the other note of an ornament
constexpr double kOtherFretBaseline = 0.2; // above the bottom of its lane
constexpr double kOtherFretGap = 0.15;     // after an ornament's sign
constexpr double kOtherFretClear = 0.3;    // at least before the next one
constexpr double kOrnamentScale = 0.7;     // of the sign in its lane

// The strings a column's notes are on, by number from 1.
using Strings = std::array<bool, core::Tuning::kMaxStrings + 1>;

struct TabNote {
    const core::Note* note = nullptr;
    std::uint8_t voice = 0;
    int string = 1;
    int fret = 0;
    std::string text;
    double size = kFretSize;
    double width = 0.0; // of the text
};

// The fret numbers of a grace note, small, left of their column (ADR-0079).
struct TabGrace {
    std::vector<TabNote> notes;
    double offset = 0.0; // of their centre, from the column's
};

struct TabColumn {
    Fraction start;
    Fraction longest;
    std::vector<TabNote> notes;
    std::vector<TabGrace> graces;         // in the order they are played
    std::vector<const core::Beat*> beats; // every beat starting here, rests included
    double breath = 0.0;                  // where a breath mark or a caesura starts, from x
    double x = 0.0;
};

// The last note drawn on a string, for hammer-ons, pull-offs and slides.
struct LastNote {
    double centre = 0.0;
    double halfWidth = 0.0;
    int fret = 0;
    core::SlideOut slideOut = core::SlideOut::None;
};

struct PendingBend {
    double centre = 0.0; // of the fret number
    double right = 0.0;  // where the arrow leaves the fret number
    double line = 0.0;   // y of the string
    double top = 0.0;    // top of the fret number
    bool pre = false;    // bent before the attack
    bool release = false;
    std::uint8_t voice = 0;
    std::string label;
    std::size_t measure = 0;
};

// What a column writes over a tablature that stands alone: the articulations
// and the fermata a standard staff would show (ADR-0085, ADR-0476). They wait
// for the end of the line, when the arcs over the top string are known.
struct OverMarks {
    double centre = 0.0;
    double edge = 0.0; // of the ink under them
    std::array<Glyph, 3> articulations{};
    std::size_t count = 0;
    bool prebend = false; // a line rises from the number: the marks go left of it
    core::Fermata fermata = core::Fermata::None;
    std::uint8_t voice = 0;
    std::size_t measure = 0;
};

// The fret (or frets) an ornament goes to, for the ornaments' lane.
struct OtherFret {
    double left = 0.0;
    double right = 0.0;
    double sign = 0.0; // the left of the sign before it, `left` without one
    std::string label;
    std::uint8_t voice = 0;
    std::size_t measure = 0;
};

constexpr std::size_t kNoMarks = static_cast<std::size_t>(-1);

// "12", "3.2": the fret a natural harmonic is touched at.
std::string harmonicFret(const core::Harmonic& harmonic, int fret) {
    if (harmonic.fretTenths <= 0) {
        return std::to_string(fret);
    }
    std::string text = std::to_string(harmonic.fretTenths / 10);
    if (harmonic.fretTenths % 10 != 0) {
        text += '.';
        text += std::to_string(harmonic.fretTenths % 10);
    }
    return text;
}

class TabWriter final : public StaffWriter {
public:
    /// `track`: the staff's track when the staff is its first, whose sound
    /// and rig changes it writes when alone (ADR-0208, ADR-0410).
    TabWriter(const core::Song& song, const core::Staff& staff, const EngravingFont& font,
              bool alone, bool rhythm, const core::Track* track)
        : StaffWriter(font, kLineSpace * (staff.tuning()->stringCount() - 1),
                      static_cast<std::size_t>(staff.tuning()->stringCount())),
          song_(song), staff_(staff), alone_(alone), showRhythm_(rhythm), lanes_(font),
          dynamics_(font), aboveRow_(font, true, track), lyrics_(staff) {}

    double header(std::size_t first) override {
        measure_ = first;
        dynamics_.start(staff_, first);
        if (alone_) {
            lyrics_.start(first);
        }
        const Glyph clef = lineCount() >= 5 ? Glyph::TabClef6 : Glyph::TabClef4;
        const BoundingBox& box = metrics(clef).box;
        double x = glyphFrom(clef, kClefX, height() / 2 + (box.southWest.y + box.northEast.y) / 2,
                             Role::Clef);
        // Under a standard staff the time signature is that staff's: the
        // tablature shows it only when it stands alone (ADR-0113).
        if (alone_ && (first == 0 || song_.measureHeader(first - 1).timeSignature !=
                                         song_.measureHeader(first).timeSignature)) {
            x = timeSignature(song_.measureHeader(first).timeSignature, x + kHeaderGap,
                              height() / 2);
        }
        return x;
    }

    double changes(std::size_t m, double x) override {
        measure_ = m;
        if (alone_ &&
            song_.measureHeader(m).timeSignature != song_.measureHeader(m - 1).timeSignature) {
            x = timeSignature(song_.measureHeader(m).timeSignature, x + kHeaderGap, height() / 2);
        }
        return x;
    }

    void collect(std::size_t m, std::vector<ColumnInk>& ink) override {
        measure_ = m;
        measureIndex_ = m;
        repeat_ = context_.at(m).repeat;
        columns_.clear();
        bool notes = false;
        const core::Measure& measure = staff_.measure(m);
        for (std::size_t v = 0; v < measure.voices.size(); ++v) {
            const core::Voice& voice = measure.voices[v];
            const std::uint8_t voiceNumber = static_cast<std::uint8_t>(v + 1);
            Fraction at;
            for (const core::Beat& beat : voice.beats) {
                TabColumn& column = columnAt(at);
                column.beats.push_back(&beat);
                column.longest = std::max(column.longest, beat.duration.length());
                for (const core::Note& note : beat.notes) {
                    if (!note.position) {
                        continue; // placed below, once the column's strings are known
                    }
                    if (std::optional<TabNote> tab = tabNote(note)) {
                        tab->voice = voiceNumber;
                        column.notes.push_back(std::move(*tab));
                        notes = true;
                    }
                }
                for (const core::Grace& grace : beat.graces) {
                    TabGrace small;
                    for (const core::Note& note : grace.notes) {
                        if (std::optional<TabNote> tab = tabNote(note, kFretSize * kGraceScale)) {
                            tab->voice = voiceNumber;
                            small.notes.push_back(std::move(*tab));
                        }
                    }
                    if (!small.notes.empty()) {
                        column.graces.push_back(std::move(small));
                    }
                }
                at += beat.duration.length();
            }
        }
        // A note without a position (read from a file that has none) takes
        // the lowest fret on a string no other note of its column is on, in
        // any voice, so that two fret numbers never share a place (ADR-0150).
        for (std::size_t v = 0; v < measure.voices.size(); ++v) {
            const core::Voice& voice = measure.voices[v];
            const std::uint8_t voiceNumber = static_cast<std::uint8_t>(v + 1);
            Fraction at;
            for (const core::Beat& beat : voice.beats) {
                if (std::ranges::any_of(beat.notes,
                                        [](const core::Note& note) { return !note.position; })) {
                    TabColumn& column = columnAt(at);
                    Strings taken{};
                    for (const TabNote& placed : column.notes) {
                        taken[static_cast<std::size_t>(placed.string)] = true;
                    }
                    for (const core::Note& note : beat.notes) {
                        if (note.position) {
                            continue;
                        }
                        if (std::optional<TabNote> tab = tabNote(note, kFretSize, &taken)) {
                            taken[static_cast<std::size_t>(tab->string)] = true;
                            tab->voice = voiceNumber;
                            column.notes.push_back(std::move(*tab));
                            notes = true;
                        }
                    }
                }
                at += beat.duration.length();
            }
        }
        ink.clear();
        rhythm_.clear();
        if (!notes) {
            columns_.clear(); // a measure of rests: one centred rest, if any
            collectAbove(m, ink);
            return;
        }
        if (showRhythm_) {
            readRhythm(staff_.measure(m));
        }
        for (TabColumn& column : columns_) {
            const double centre = centreOf(column);
            ColumnInk item{.start = column.start, .longest = column.longest};
            for (const core::Beat* beat : column.beats) {
                item.room = roomOf(item.room, beat->room); // ADR-0152
            }
            const auto beat = std::ranges::find(rhythm_, column.start, &RhythmItem::start);
            if (beat != rhythm_.end() && !beat->rest && beat->duration.dots() > 0) {
                item.right = centre + kRhythmDotGap + dotsWidth(beat->duration.dots());
            }
            if (column.notes.empty()) {
                const double width = showRhythm_ ? widthOf(restFor(*column.beats.front())) : 0.0;
                item.left = centre - width / 2;
                item.right = centre + width / 2;
                makeRoomForBreath(column, item);
                ink.push_back(item);
                continue;
            }
            item.left = centre;
            item.right = std::max(item.right, centre);
            for (const TabNote& note : column.notes) {
                const core::NoteEffects& effects = note.note->effects;
                const double half = note.width / 2 + kFretPadding;
                double left = centre - half;
                double right = centre + half;
                if (effects.slideIn != core::SlideIn::None) {
                    left -= kSlideOff + kSlideGap;
                }
                if (effects.slideOut == core::SlideOut::Downwards ||
                    effects.slideOut == core::SlideOut::Upwards) {
                    right += kSlideOff + kSlideGap;
                }
                if (!effects.bend.isEmpty()) {
                    const auto [pre, release] = bendShape(effects.bend);
                    right += kBendGap + kBendWidth * ((pre ? 0 : 1) + (release ? 1 : 0)) +
                             kArrowWidth / 2;
                }
                item.left = std::min(item.left, left);
                item.right = std::max(item.right, right);
            }
            double edge = item.left - kGraceGap;
            for (auto grace = column.graces.rbegin(); grace != column.graces.rend(); ++grace) {
                const double half = std::ranges::max(grace->notes, {}, &TabNote::width).width / 2 +
                                    kFretPadding * kGraceScale;
                grace->offset = edge - half - centre;
                edge = centre + grace->offset - half - kGraceGap;
            }
            item.left = edge + kGraceGap;
            makeRoomForBreath(column, item);
            ink.push_back(item);
        }
        collectAbove(m, ink);
    }

    [[nodiscard]] double emptyWidth() const override {
        return std::max(showRhythm_ ? widthOf(Glyph::RestWhole) : 0.0, repeatWidth(repeat_));
    }

    void draw(std::span<const ColumnPosition> positions, double start, double barline) override {
        measure_ = measureIndex_;
        if (alone_) {
            dynamics_.hairpins(staff_.measure(measureIndex_), measureIndex_, positions, barline);
            aboveRow_.draw(positions, widthOf(Glyph::NoteheadBlack) / 2, start, measureIndex_);
            lyrics_.draw(positions, widthOf(Glyph::NoteheadBlack) / 2);
        }
        measureRepeat(repeat_, start, barline);
        if (columns_.empty()) {
            if (showRhythm_ && repeat_ == core::MeasureRepeat::None) {
                const ScopedVoice scopedVoice(*this, 1);
                glyphCentred(Glyph::RestWhole, (start + barline) / 2, height() / 2, Role::Rest);
            }
            lanes_.column({}, barline, barline, measure_);
            return;
        }
        for (TabColumn& column : columns_) {
            column.x = columnX(positions, column.start);
            const double centre = column.x + centreOf(column);
            if (column.notes.empty()) {
                if (showRhythm_) {
                    const ScopedVoice scopedVoice(
                        *this, rhythmVoice_ != 0 ? rhythmVoice_ : static_cast<std::uint8_t>(1));
                    glyphCentred(restFor(*column.beats.front()), centre, height() / 2, Role::Rest);
                }
            }
            ColumnTechniques marks;
            std::optional<core::Dynamic> loudest;
            for (const core::Beat* beat : column.beats) {
                addTechniques(marks, *beat);
                addStruck(loudest, *beat);
            }
            ornament(marks, column, centre);
            // Dynamics go under the standard notation when the system has it.
            if (alone_ && loudest) {
                dynamics_.strike(*loudest, centre, measure_);
            }
            columnMarks_ = alone_ ? overMarks(column, centre) : kNoMarks;
            for (const TabGrace& grace : column.graces) {
                for (const TabNote& note : grace.notes) {
                    drawNote(note, centre + grace.offset);
                }
            }
            for (const TabNote& note : column.notes) {
                drawNote(note, centre);
                if (note.string == 1) {
                    topMarks_ = columnMarks_;
                }
            }
            if (alone_) {
                breath(column);
            }
            if (lanes_.wants(marks)) {
                lanes_.column(marks, centre,
                              nextColumnX(positions, column.start, barline) - kRunEndGap, measure_);
            }
        }
        if (!rhythm_.empty()) {
            drawRhythm();
        }
    }

private:
    // The glyph of the break after a column, if any (ADR-0095).
    [[nodiscard]] static std::optional<Glyph> breathGlyph(const TabColumn& column) {
        for (const core::Beat* beat : column.beats) {
            switch (beat->effects.breath) {
            case core::Breath::Comma:
                return Glyph::BreathMarkComma;
            case core::Breath::Caesura:
                return Glyph::Caesura;
            case core::Breath::None:
                break;
            }
        }
        return std::nullopt;
    }

    // A breath mark or a caesura goes right of the column's ink, which then
    // reaches over it so that the next beat makes room.
    void makeRoomForBreath(TabColumn& column, ColumnInk& ink) const {
        if (!alone_) {
            return; // the standard notation has it
        }
        if (const std::optional<Glyph> mark = breathGlyph(column)) {
            column.breath = ink.right + kBreathGap;
            ink.right = column.breath + metrics(*mark).box.width();
        }
    }

    void breath(const TabColumn& column) {
        if (const std::optional<Glyph> mark = breathGlyph(column)) {
            const BoundingBox& box = metrics(*mark).box;
            const double foot = *mark == Glyph::Caesura ? kCaesuraTop : -kBreathRaise;
            glyph(*mark, column.x + column.breath - box.southWest.x, foot + box.southWest.y,
                  Role::Articulation);
        }
    }

    // The fret the other note of `note`'s trill, mordent or turn is at, in
    // parentheses, a turn's two in the order they are played; empty when it
    // lies under the open string.
    [[nodiscard]] std::string otherFret(const TabNote& note) const {
        const core::NoteEffects& effects = note.note->effects;
        std::string label;
        const auto add = [&](int fret) {
            if (fret >= 0) {
                label += (label.empty() ? "(" : " ") + std::to_string(fret);
            }
        };
        if (effects.trill.isTrill()) {
            add(note.fret + effects.trill.semitones);
        } else {
            const core::KeySignature& key = song_.measureHeader(measureIndex_).keySignature;
            const core::OrnamentSteps steps = core::ornamentSteps(effects.ornament);
            for (std::size_t i = 0; i < steps.count; ++i) {
                if (steps.steps[i] > 0) {
                    add(note.fret + core::semitonesToNextStep(note.note->pitch, key));
                } else if (steps.steps[i] < 0) {
                    add(note.fret - core::semitonesToPreviousStep(note.note->pitch, key));
                }
            }
        }
        return label.empty() ? label : label + ")";
    }

    // A trill, a mordent or a turn of the column. Its sign is the standard
    // notation's when the system has it: the tablature then adds only the fret
    // the other note is at (ADR-0476).
    void ornament(ColumnTechniques& marks, const TabColumn& column, double centre) {
        const auto trilled = std::ranges::find_if(
            column.notes, [](const TabNote& note) { return note.note->effects.trill.isTrill(); });
        const auto found = trilled != column.notes.end()
                               ? trilled
                               : std::ranges::find_if(column.notes, [](const TabNote& note) {
                                     return note.note->effects.ornament != core::Ornament::None;
                                 });
        if (found == column.notes.end()) {
            return;
        }
        if (alone_ && trilled != column.notes.end()) {
            marks.trillFret = found->fret + found->note->effects.trill.semitones;
            return; // the lane writes both
        }
        double sign = 0.0; // half its width
        if (alone_) {
            marks.ornament = found->note->effects.ornament;
            sign = widthOf(ornamentGlyph(marks.ornament)) * kOrnamentScale / 2;
        }
        std::string label = otherFret(*found);
        if (label.empty()) {
            return;
        }
        const double width = textWidth(label, kOtherFretSize);
        const double left = alone_ ? centre + sign + kOtherFretGap : centre - width / 2;
        otherFrets_.push_back(OtherFret{.left = left,
                                        .right = left + width,
                                        .sign = alone_ ? centre - sign : left,
                                        .label = std::move(label),
                                        .voice = found->voice,
                                        .measure = measure_});
        lanes_.use(Lane::Ornament);
    }

    // Keeps the articulations and the fermata of `column` for the end of the
    // line; kNoMarks without any.
    std::size_t overMarks(const TabColumn& column, double centre) {
        OverMarks marks{.centre = centre, .measure = measure_};
        bool staccato = false;
        bool staccatissimo = false;
        bool tenuto = false;
        core::Accent accent = core::Accent::None;
        for (const TabNote& note : column.notes) {
            const core::NoteEffects& effects = note.note->effects;
            const bool marked = effects.staccato || effects.staccatissimo || effects.tenuto ||
                                effects.accent != core::Accent::None;
            if (marked && marks.voice == 0) {
                marks.voice = note.voice;
            }
            staccato = staccato || effects.staccato;
            staccatissimo = staccatissimo || effects.staccatissimo;
            tenuto = tenuto || effects.tenuto;
            accent = std::max(accent, effects.accent);
            marks.prebend =
                marks.prebend || (!effects.bend.isEmpty() && bendShape(effects.bend).first);
            if (note.string == 1) {
                marks.edge = -capHeight(note.size) / 2;
            }
        }
        for (const core::Beat* beat : column.beats) {
            marks.fermata = std::max(marks.fermata, beat->effects.fermata);
        }
        // The dot nearest the number, the accent outside, as by a notehead.
        const auto add = [&marks](Glyph mark) {
            marks.articulations.at(marks.count++) = mark;
        };
        if (staccatissimo) {
            add(Glyph::ArticStaccatissimoAbove);
        } else if (staccato) {
            add(Glyph::ArticStaccatoAbove);
        }
        if (tenuto) {
            add(Glyph::ArticTenutoAbove);
        }
        if (accent != core::Accent::None) {
            add(accent == core::Accent::Marcato ? Glyph::ArticMarcatoAbove
                                                : Glyph::ArticAccentAbove);
        }
        if (marks.count == 0 && marks.fermata == core::Fermata::None) {
            return kNoMarks;
        }
        overMarks_.push_back(marks);
        return overMarks_.size() - 1;
    }

    // Lifts the marks at `index` over an arc on the top string and its letter.
    void liftOverArc(std::size_t index) {
        if (index != kNoMarks) {
            overMarks_[index].edge = -(capHeight(kFretSize) / 2 + kArcGap + kArcHeight +
                                       kArcLabelGap + capHeight(kArcLabelSize));
        }
    }

    void drawOverMarks() {
        for (const OverMarks& marks : overMarks_) {
            measure_ = marks.measure;
            const ScopedVoice scopedVoice(*this, marks.voice);
            double y = marks.edge - kMarkGap;
            for (const Glyph mark : std::span(marks.articulations).first(marks.count)) {
                const BoundingBox& box = metrics(mark).box;
                const double left = marks.prebend ? marks.centre - kPrebendGap - box.width()
                                                  : marks.centre - box.width() / 2;
                glyph(mark, left - box.southWest.x, y + box.southWest.y, Role::Articulation);
                y -= box.height() + kMarkGap;
            }
        }
        for (const OverMarks& marks : overMarks_) {
            measure_ = marks.measure;
            fermata(marks.fermata, marks.centre, false);
        }
        overMarks_.clear();
        columnMarks_ = topMarks_ = kNoMarks;
    }

    // The other notes' frets in the placed lane of the ornaments, left out
    // where the next one needs the room.
    void drawOtherFrets() {
        const double y = lanes_.bottom(Lane::Ornament) - kOtherFretBaseline;
        double from = std::numeric_limits<double>::lowest();
        for (std::size_t i = 0; i < otherFrets_.size(); ++i) {
            OtherFret& fret = otherFrets_[i];
            const bool signs = fret.sign < fret.left;
            const bool cut = signs && i + 1 < otherFrets_.size() &&
                             fret.right + kOtherFretClear > otherFrets_[i + 1].sign;
            if (cut || fret.left < from) {
                continue;
            }
            const ScopedVoice scopedVoice(*this, fret.voice);
            measure_ = fret.measure;
            text(std::move(fret.label), {fret.left, y}, kOtherFretSize, Role::Technique,
                 TextAlign::Left);
            from = fret.right + kOtherFretClear;
        }
        otherFrets_.clear();
    }

    // The ties the first notes of the next measure continue, cut at the end of
    // the line.
    void tiesOut(double end) {
        const std::size_t next = measureIndex_ + 1;
        if (next >= song_.measureCount()) {
            return;
        }
        measure_ = measureIndex_;
        const core::Measure& measure = staff_.measure(next);
        for (std::size_t v = 0; v < measure.voices.size(); ++v) {
            const std::vector<core::Beat>& beats = measure.voices[v].beats;
            if (beats.empty()) {
                continue;
            }
            const ScopedVoice scopedVoice(*this, static_cast<std::uint8_t>(v + 1));
            for (const core::Note& note : beats.front().notes) {
                if (!note.effects.tiedFromPrevious || !note.position || note.position->string < 1 ||
                    static_cast<std::size_t>(note.position->string) >= last_.size()) {
                    continue;
                }
                const std::optional<LastNote>& from =
                    last_[static_cast<std::size_t>(note.position->string)];
                if (from && from->fret == note.position->fret) {
                    tie(note.position->string, from->centre + from->halfWidth * kArcInset, end);
                }
            }
        }
    }

    // A tie under the numbers it joins, as an arc over them is a hammer-on.
    void tie(int string, double from, double to) {
        if (to <= from) {
            return;
        }
        const double y = kLineSpace * (string - 1) + capHeight(kFretSize) / 2 + kArcGap;
        curve({from, y}, {to, y}, kArcHeight, defaults_.tieMidpointThickness,
              defaults_.tieEndpointThickness, Role::Tie);
    }

    // Chord symbols and beat text show over the standard notation when the
    // system has it, lyrics under it (ADR-0080, ADR-0081, ADR-0084).
    void collectAbove(std::size_t m, std::vector<ColumnInk>& ink) {
        if (alone_) {
            aboveRow_.collect(staff_, m, context_.at(m), ink, widthOf(Glyph::NoteheadBlack) / 2);
            lyrics_.collect(m, ink, widthOf(Glyph::NoteheadBlack) / 2);
        }
    }

    // The rhythm shown under the staff: the first voice of the measure with
    // notes (ADR-0041).
    void readRhythm(const core::Measure& measure) {
        rhythmVoice_ = 0;
        for (std::size_t v = 0; v < measure.voices.size(); ++v) {
            const core::Voice& voice = measure.voices[v];
            if (std::ranges::none_of(voice.beats,
                                     [](const core::Beat& beat) { return !beat.isRest(); })) {
                continue;
            }
            rhythmVoice_ = static_cast<std::uint8_t>(v + 1);
            Fraction at;
            for (const core::Beat& beat : voice.beats) {
                rhythm_.push_back(
                    RhythmItem{.start = at, .duration = beat.duration, .rest = beat.isRest()});
                at += beat.duration.length();
            }
            return;
        }
    }

    [[nodiscard]] double dotsWidth(int dots) const {
        return dots * widthOf(Glyph::AugmentationDot) + (dots - 1) * kDotSeparation;
    }

    // Stems down from under the staff, flags, beams, dots and tuplet numbers
    // of the rhythm voice, as standard notation would write them: no stem for
    // whole notes, half the stem for halves, horizontal beams at the stems'
    // end.
    void drawRhythm() {
        const ScopedVoice scopedVoice(*this, rhythmVoice_);
        const double top = height() + kRhythmGap;
        const double end = top + kRhythmStem;
        const double stemWidth = defaults_.stemThickness;
        rhythmX_.clear();
        for (const RhythmItem& item : rhythm_) {
            const auto column =
                std::ranges::lower_bound(columns_, item.start, {}, &TabColumn::start);
            rhythmX_.push_back(column->x + centreOf(*column));
        }
        const std::vector<std::vector<std::size_t>> groups =
            beamGroups(rhythm_, song_.measureHeader(measureIndex_).timeSignature);
        std::vector<int> groupOf(rhythm_.size(), -1);
        for (std::size_t g = 0; g < groups.size(); ++g) {
            for (const std::size_t i : groups[g]) {
                groupOf[i] = static_cast<int>(g);
            }
        }
        for (std::size_t i = 0; i < rhythm_.size(); ++i) {
            const RhythmItem& item = rhythm_[i];
            const core::NoteValue value = item.duration.value();
            if (item.rest || value < core::NoteValue::Half) {
                continue;
            }
            const double x = rhythmX_[i];
            line({x, value == core::NoteValue::Half ? top + kRhythmStem / 2 : top}, {x, end},
                 stemWidth, Role::Stem);
            if (groupOf[i] < 0 && beamCount(value) > 0) {
                const Glyph flag = offsetGlyph(Glyph::Flag8thDown, 2 * (beamCount(value) - 1));
                const Point attach = metrics(flag).anchor(Anchor::StemDownSW).value_or(Point{});
                glyph(flag, x - stemWidth / 2 - attach.x, end + attach.y, Role::Flag);
            }
            double dotX = x + kRhythmDotGap;
            for (int d = 0; d < item.duration.dots(); ++d) {
                dotX = glyphFrom(Glyph::AugmentationDot, dotX, end - kRhythmDotRise, Role::Dot) +
                       kDotSeparation;
            }
        }
        for (const std::vector<std::size_t>& group : groups) {
            rhythmBeams(group, end);
        }
        for (const TupletSpan& span : tupletSpans(rhythm_)) {
            const int g = groupOf[span.first];
            bool beamed = g >= 0;
            for (std::size_t i = span.first; beamed && i <= span.last; ++i) {
                beamed = groupOf[i] == g;
            }
            if (beamed) {
                beamed = std::ranges::none_of(
                    groups[static_cast<std::size_t>(g)],
                    [this](std::size_t i) { return rhythm_[i].duration.tuplet().isNone(); });
            }
            const TupletNumber number = tupletNumber(span.tuplet.actual());
            const double middle = (rhythmX_[span.first] + rhythmX_[span.last]) / 2;
            if (beamed) {
                drawTupletNumber(number, middle, end + kTupletGap + number.top);
                continue;
            }
            const double half = std::max((rhythmX_[span.last] - rhythmX_[span.first]) / 2,
                                         number.width / 2 + kTupletNumberGap + kTupletHook);
            tupletBracket(number, middle - half, middle + half, end + bracketReach(number), false);
        }
    }

    // The beams of one group, the primary one at the end of the stems and the
    // others above it; a lone shorter note gets a short beam towards its group.
    void rhythmBeams(const std::vector<std::size_t>& group, double end) {
        const double thickness = defaults_.beamThickness;
        const double stemWidth = defaults_.stemThickness;
        const double step = thickness + defaults_.beamSpacing;
        int levels = 1;
        for (const std::size_t i : group) {
            levels = std::max(levels, beamCount(rhythm_[i].duration.value()));
        }
        const auto count = [&](std::size_t k) {
            return beamCount(rhythm_[group[k]].duration.value());
        };
        for (int level = 1; level <= levels; ++level) {
            const double y = end - thickness / 2 - (level - 1) * step;
            const auto add = [&](double left, double right) {
                StaffWriter::beam({left, y}, {right, y}, thickness);
            };
            std::size_t k = 0;
            while (k < group.size()) {
                if (count(k) < level) {
                    ++k;
                    continue;
                }
                std::size_t j = k;
                while (j + 1 < group.size() && count(j + 1) >= level) {
                    ++j;
                }
                const double leftStem = rhythmX_[group[k]];
                const double rightStem = rhythmX_[group[j]];
                if (j > k) {
                    add(leftStem - stemWidth / 2, rightStem + stemWidth / 2);
                } else if (k == 0) {
                    add(leftStem - stemWidth / 2, leftStem - stemWidth / 2 + kBeamletLength);
                } else {
                    add(rightStem + stemWidth / 2 - kBeamletLength, rightStem + stemWidth / 2);
                }
                k = j + 1;
            }
        }
    }

    // Where fret numbers go from the column's x: under the centre of the
    // notehead the standard notation draws for the first note.
    [[nodiscard]] double centreOf(const TabColumn& column) const {
        Glyph head = Glyph::NoteheadBlack;
        for (const core::Beat* beat : column.beats) {
            if (beat->isRest()) {
                continue;
            }
            switch (beat->duration.value()) {
            case core::NoteValue::DoubleWhole:
                head = Glyph::NoteheadDoubleWhole;
                break;
            case core::NoteValue::Whole:
                head = Glyph::NoteheadWhole;
                break;
            case core::NoteValue::Half:
                head = Glyph::NoteheadHalf;
                break;
            default:
                break;
            }
            break;
        }
        const BoundingBox& box = metrics(head).box;
        return (box.southWest.x + box.northEast.x) / 2;
    }

    [[nodiscard]] static Glyph restFor(const core::Beat& beat) {
        return offsetGlyph(Glyph::RestDoubleWhole, static_cast<int>(beat.duration.value()));
    }

    // A bend made before the attack, and one that comes back down.
    [[nodiscard]] static std::pair<bool, bool> bendShape(const core::BendCurve& bend) {
        const std::vector<core::BendPoint>& points = bend.points();
        const bool pre = points.front().position == 0 && points.front().cents > 0;
        const bool release = points.back().cents < bend.maxCents();
        return {pre, release};
    }

    TabColumn& columnAt(const Fraction& start) {
        const auto it = std::ranges::lower_bound(columns_, start, {}, &TabColumn::start);
        if (it != columns_.end() && it->start == start) {
            return *it;
        }
        TabColumn column;
        column.start = start;
        return *columns_.insert(it, std::move(column));
    }

    // Where the note is played (its position, or the lowest fret that sounds
    // it, on a string not `taken` when one can) and what the tablature
    // writes for it, its text `size` high.
    [[nodiscard]] std::optional<TabNote> tabNote(const core::Note& note, double size = kFretSize,
                                                 const Strings* taken = nullptr) const {
        core::FretPosition position;
        if (note.position) {
            position = *note.position;
        } else {
            const std::vector<core::FretPosition> all =
                tuningHere().positionsFor(note.pitch, staff_.capo());
            if (all.empty()) {
                return std::nullopt;
            }
            const auto free = [taken](const core::FretPosition& at) {
                return taken == nullptr || at.string < 0 ||
                       static_cast<std::size_t>(at.string) >= taken->size() ||
                       !(*taken)[static_cast<std::size_t>(at.string)];
            };
            const auto lowest = [&all](auto&& keep) {
                std::optional<core::FretPosition> best;
                for (const core::FretPosition& at : all) {
                    if (keep(at) && (!best || at.fret < best->fret)) {
                        best = at;
                    }
                }
                return best;
            };
            position =
                lowest(free).value_or(*lowest([](const core::FretPosition&) { return true; }));
        }
        if (position.string < 1 || position.string > static_cast<int>(lineCount())) {
            return std::nullopt;
        }
        const core::NoteEffects& effects = note.effects;
        TabNote tab;
        tab.note = &note;
        tab.string = position.string;
        tab.fret = position.fret;
        tab.text = effects.deadNote ? std::string("X") : std::to_string(position.fret);
        if (effects.harmonic.kind == core::HarmonicKind::Natural && !effects.deadNote) {
            tab.text = "<" + harmonicFret(effects.harmonic, position.fret) + ">";
        }
        tab.size = size;
        if (effects.ghost) {
            tab.text = "(" + tab.text + ")";
        }
        if (effects.ghost || effects.tiedFromPrevious) {
            tab.size *= kSoftScale;
        }
        tab.width = textWidth(tab.text, size);
        return tab;
    }

    void drawNote(const TabNote& note, double centre) {
        const ScopedVoice scopedVoice(*this, note.voice);
        const double y = kLineSpace * (note.string - 1);
        const double half = note.width / 2;
        const double cap = capHeight(note.size);
        text(note.text, {centre, y + cap / 2}, note.size, Role::FretNumber, TextAlign::Centre,
             true);
        const core::NoteEffects& effects = note.note->effects;
        std::optional<LastNote>& previous = last_[static_cast<std::size_t>(note.string)];
        if (effects.tiedFromPrevious) {
            const bool joined = previous && previous->fret == note.fret;
            tie(note.string,
                joined ? previous->centre + previous->halfWidth * kArcInset
                       : centre - half - kTieStub,
                centre - half * kArcInset);
        }
        if (previous) {
            const bool slide = previous->slideOut == core::SlideOut::Shift ||
                               previous->slideOut == core::SlideOut::Legato;
            if (slide) {
                const double direction = note.fret > previous->fret   ? 1.0
                                         : note.fret < previous->fret ? -1.0
                                                                      : 0.0;
                line({previous->centre + previous->halfWidth + kSlideGap,
                      y + direction * kSlideRise},
                     {centre - half - kSlideGap, y - direction * kSlideRise}, kLineThickness,
                     Role::Slide);
            }
            if (effects.legatoFromPrevious || previous->slideOut == core::SlideOut::Legato) {
                const double arcY = y - cap / 2 - kArcGap;
                const double from = previous->centre + previous->halfWidth * kArcInset;
                const double to = centre - half * kArcInset;
                curve({from, arcY}, {to, arcY}, -kArcHeight, defaults_.slurMidpointThickness,
                      defaults_.slurEndpointThickness, Role::Slur);
                if (note.string == 1) {
                    liftOverArc(topMarks_);
                    liftOverArc(columnMarks_);
                }
                if (effects.legatoFromPrevious && !slide && note.fret != previous->fret) {
                    text(note.fret > previous->fret ? "H" : "P",
                         {(from + to) / 2, arcY - kArcHeight - kArcLabelGap}, kArcLabelSize,
                         Role::Technique, TextAlign::Centre, true);
                }
            }
        }
        if (effects.slideIn != core::SlideIn::None) {
            const double direction = effects.slideIn == core::SlideIn::FromBelow ? 1.0 : -1.0;
            const double end = centre - half - kSlideGap;
            line({end - kSlideOff, y + direction * kSlideRise}, {end, y - direction * kSlideRise},
                 kLineThickness, Role::Slide);
        }
        if (effects.slideOut == core::SlideOut::Downwards ||
            effects.slideOut == core::SlideOut::Upwards) {
            const double direction = effects.slideOut == core::SlideOut::Downwards ? 1.0 : -1.0;
            const double begin = centre + half + kSlideGap;
            line({begin, y - direction * kSlideRise},
                 {begin + kSlideOff, y + direction * kSlideRise}, kLineThickness, Role::Slide);
        }
        if (!effects.bend.isEmpty()) {
            const auto [pre, release] = bendShape(effects.bend);
            pendingBends_.push_back(PendingBend{.centre = centre,
                                                .right = centre + half + kBendGap,
                                                .line = y,
                                                .top = y - cap / 2,
                                                .pre = pre,
                                                .release = release,
                                                .voice = note.voice,
                                                .label = bendLabel(effects.bend.maxCents()),
                                                .measure = measure_});
            lanes_.use(Lane::Bend);
        }
        previous = LastNote{
            .centre = centre, .halfWidth = half, .fret = note.fret, .slideOut = effects.slideOut};
    }

    void close(double width) override {
        tiesOut(width - defaults_.thinBarlineThickness);
        drawOverMarks();
        if (!lanes_.empty()) {
            const std::size_t next = measureIndex_ + 1;
            lanes_.place(list_, inkTop(), width,
                         next < song_.measureCount() ? openingTechniques(staff_.measure(next))
                                                     : ColumnTechniques{});
            const double tip = lanes_.bottom(Lane::Bend);
            for (const PendingBend& bend : pendingBends_) {
                const ScopedVoice scopedVoice(*this, bend.voice);
                measure_ = bend.measure;
                bendArrows(bend, tip);
            }
            drawOtherFrets();
        }
        if (!aboveRow_.empty()) {
            aboveRow_.place(list_, inkTop(), width);
        }
        if (!lyrics_.empty()) {
            lyrics_.place(list_, inkBottom(), height(), width - defaults_.thinBarlineThickness);
        }
        if (!dynamics_.empty()) {
            dynamics_.place(list_, inkBottom(), height(), width);
        }
    }

    // A bend: a curve from the fret number up to an arrowhead at the bottom of
    // the bend lane, labelled with its size; a prebend rises straight from the
    // number; a release curves back down to the string.
    void bendArrows(const PendingBend& bend, double tip) {
        const double base = tip + kArrowLength;
        double peak = bend.centre;
        if (bend.pre) {
            line({peak, bend.top - kBendGap}, {peak, base}, kLineThickness, Role::Bend);
        } else {
            peak = bend.right + kBendWidth;
            stroke({bend.right, bend.line}, {bend.right + kBendWidth * 0.6, bend.line},
                   {peak, bend.line - (bend.line - base) * 0.4}, {peak, base});
        }
        arrowhead(peak, tip, -1.0);
        if (!bend.label.empty()) {
            text(bend.label, {peak, tip - kBendLabelGap}, kBendLabelSize, Role::Bend);
        }
        if (bend.release) {
            const double end = peak + kBendWidth;
            const double bottom = bend.line - kReleaseDrop;
            stroke({peak, tip}, {peak + kBendWidth * 0.4, tip}, {end, tip + (bottom - tip) * 0.4},
                   {end, bottom - kArrowLength});
            arrowhead(end, bottom, 1.0);
        }
    }

    void stroke(Point from, Point control1, Point control2, Point to) {
        CurveItem item;
        item.from = from;
        item.control1 = control1;
        item.control2 = control2;
        item.to = to;
        item.thickness = kLineThickness;
        item.endThickness = kLineThickness;
        item.role = Role::Bend;
        item.voice = currentVoice();
        item.measure = static_cast<std::uint32_t>(measure_);
        markVoice(currentVoice());
        list_.curves.push_back(item);
    }

    // An arrowhead with its tip at (x, y), pointing up (-1) or down (+1).
    void arrowhead(double x, double y, double direction) {
        const double base = y - direction * kArrowLength;
        polygon({{x, y}, {x - kArrowWidth / 2, base}, {x + kArrowWidth / 2, base}}, Role::Bend);
    }

    // The tuning in force in the measure being written (ADR-0201), for a note
    // without a position.
    [[nodiscard]] const core::Tuning& tuningHere() const { return *context_.at(measure_).tuning; }

    const core::Song& song_;
    const core::Staff& staff_;
    // What a measure reads from others (ADR-0396); kept from measure to measure.
    mutable StaffContext context_{song_, staff_};
    bool alone_;      // no standard notation of the staff: signature, chords, lyrics, dynamics
    bool showRhythm_; // rhythm stems, beams, flags, dots, rests and tuplets show (SE-21)
    std::uint8_t rhythmVoice_ = 0;
    std::vector<RhythmItem> rhythm_; // the voice whose rhythm shows, in the measure read last
    std::vector<double> rhythmX_;    // the stems' x
    TechniqueLanes lanes_;
    DynamicMarks dynamics_;
    AboveRow aboveRow_; // chord symbols, beat text, tuning and sound changes, when alone
    LyricsRow lyrics_;  // when alone (ADR-0084)
    std::size_t measureIndex_ = 0;
    core::MeasureRepeat repeat_ = core::MeasureRepeat::None; // the sign of the measure read
    std::vector<TabColumn> columns_;
    std::array<std::optional<LastNote>, core::Tuning::kMaxStrings + 1> last_{};
    std::vector<PendingBend> pendingBends_;
    std::vector<OverMarks> overMarks_;
    std::size_t columnMarks_ = kNoMarks; // the marks of the column being drawn
    std::size_t topMarks_ = kNoMarks;    // of the last column with a note on the top string
    std::vector<OtherFret> otherFrets_;
};

} // namespace

std::unique_ptr<StaffWriter> makeTabWriter(const core::Song& song, std::size_t track,
                                           std::size_t staff, const EngravingFont& font, bool alone,
                                           bool rhythm) {
    const core::Track& part = song.track(track);
    return std::make_unique<TabWriter>(song, part.staff(staff), font, alone, rhythm,
                                       staff == 0 ? &part : nullptr);
}

} // namespace ghostnote::notation::detail
