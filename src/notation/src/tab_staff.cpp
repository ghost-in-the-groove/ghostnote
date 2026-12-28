// SPDX-License-Identifier: AGPL-3.0-or-later
// Tablature of a fretted staff: fret numbers on string lines and guitar
// techniques (ADR-0012).
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/tuning.hpp>

#include "layout_common.hpp"
#include "technique_rows.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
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
constexpr double kFretPadding = 0.12; // around a fret number, in its column's ink
constexpr double kArcGap = 0.17;      // between a fret number and an arc
constexpr double kArcHeight = 0.62;   // of hammer-on, pull-off and tie arcs
constexpr double kArcInset = 0.1;     // arcs start this far past a number's centre
constexpr double kArcSlope = 0.5;     // of its length, the highest a short arc is
constexpr double kArcLowGap = 0.55;   // from its string to an arc under other numbers
constexpr double kArcLow = 0.2;       // and how high that one is
constexpr double kLetterSize = 1.35;  // "h" and "p" between their numbers
constexpr double kLetterDrop = 0.4;   // from the string to their baseline
constexpr double kLetterClear = 0.12; // left free beside them
constexpr double kSlideGap = 0.28;    // between a slide and its fret numbers
constexpr double kSlideTight = 0.1;   // and at least, between close numbers
constexpr double kSlideRise = 0.48;   // half the height a slide climbs
constexpr double kSlideOff = 1.35;    // slides into and out of a note
constexpr double kSlideCurve = 0.8;   // how far those that curve go from the string
constexpr double kSlideThickness = 0.25;
constexpr double kStringClear = 0.4; // of the string's line, cleared under a mark on it
constexpr double kBendThickness = 0.21;
constexpr double kBendGap = 0.08;      // between a fret number and its bend
constexpr double kBendWidth = 0.85;    // horizontal run of a bend
constexpr double kReleaseWidth = 1.35; // from a bend's arrow to its release's
constexpr double kArrowLength = 1.05;
constexpr double kArrowWidth = 0.94;
constexpr double kArrowNotch = 0.8;  // from an arrow's tip to where its line ends
constexpr double kBendLeast = 0.35;  // how high a bend's arrow goes: this,
constexpr double kBendPerTone = 1.6; // and this for each tone,
constexpr double kBendMost = 4.0;    // up to this
constexpr double kBendLevel = 1.5;   // the arrows that all end level
constexpr double kBendLabelSize = 1.65;
constexpr double kBendLabelBeside = 0.6; // right of the arrow, under its tip
constexpr double kBendLabelDrop = 1.15;
constexpr double kBendLabelGap = 0.25; // or over the tip
constexpr double kBendUnderTip = 0.45; // room over an arrow, and over a label over it
constexpr double kBendUnderLabel = 1.6;
constexpr double kReleaseDrop = 0.55; // a release ends this far above its string
constexpr double kWaveGap = 0.25;     // between a number and the wave of its string
constexpr double kWaveLeast = 1.35;   // a shorter wave goes over the staff
constexpr double kSleeveReach = 0.9;  // a palm mute's sleeve past the centres of its numbers
constexpr double kSleeveHalf = 0.74;  // half its height
constexpr double kSleeveThickness = 0.13;
constexpr double kRingGap = 0.05; // between a number and the open arc of a note that rings
constexpr double kRingDrop = 0.3;
constexpr double kRingHeight = 0.5;
constexpr double kRingLeast = 0.95;
constexpr double kRingMost = 1.7;
constexpr double kRunEndGap = 0.3;     // a technique run ends before the next column
constexpr double kRhythmGap = 0.8;     // between the last string and the rhythm stems
constexpr double kRhythmStem = 2.5;    // rhythm stems of quarters and shorter
constexpr double kRhythmDotGap = 0.3;  // between a rhythm stem and its dots
constexpr double kRhythmDotRise = 0.9; // dots this far above the end of their stem
constexpr double kDotSeparation = 0.25;
constexpr double kGraceGap = 0.4;         // between grace fret numbers, and before their column
constexpr double kTieStub = 0.9;          // a tie from the line before, left of its number
constexpr double kArticulationGap = 0.3;  // between a staccato dot and an accent
constexpr double kRowClear = 0.3;         // an arc on the top string may reach into the gap over it
constexpr double kKnockoutPad = 0.08;     // round a knocked-out text, of its size, as renderers do
constexpr double kArticulationLift = 0.1; // under the first of them
constexpr double kSpreadGap = 0.35;       // between a strum's line and the numbers
constexpr double kSpreadOver = 0.85;      // it goes past the lines of its strings
constexpr double kSpreadClear = 0.15;     // and nothing from the numbers before touches it
constexpr double kScrapeGap = 0.35;       // between a number and the pick's scrape
constexpr double kScrapeLeast = 1.5;
constexpr double kScrapeMost = 4.0;
constexpr double kScrapeLean = 0.55; // either side of the string
constexpr double kScrapeSwing = 0.22;
constexpr double kScrapePeriod = 0.62;
constexpr double kPrebendGap = 0.25; // between those marks and a prebend's line
constexpr double kCaesuraTop = 1.0;  // a caesura's foot, under the top line

// The strings a column's notes are on, by number from 1.
using Strings = std::array<bool, core::Tuning::kMaxStrings + 1>;

struct TabNote {
    const core::Note* note = nullptr;
    std::uint8_t voice = 0;
    int string = 1;
    int fret = 0;
    std::string text;
    double size = kFretSize;
    double width = 0.0;                               // of the text
    bool tied = false;                                // held on, not struck
    core::PickScrape scrape = core::PickScrape::None; // of its beat, on the beat's first note
};

// The pick's scrape of `beat` along the string of its first note, or none where
// the string has a mark of its own there: "p.s." says it over the staff then.
core::PickScrape scrapeBeside(const core::Note& note, const core::Beat& beat) {
    const core::NoteEffects& effects = note.effects;
    const bool taken = !effects.bend.isEmpty() || effects.vibrato != core::Vibrato::None ||
                       effects.slideOut != core::SlideOut::None;
    return taken ? core::PickScrape::None : beat.effects.pickScrape;
}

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
    // The strum or arpeggio drawn beside the numbers (ADR-0478), if any, and
    // the middle of its line, from x.
    const core::Beat* spread = nullptr;
    double spreadX = 0.0;
    double x = 0.0;
};

// The last note drawn on a string, for hammer-ons, pull-offs and slides.
struct LastNote {
    double centre = 0.0;
    double halfWidth = 0.0;
    int fret = 0;
    core::SlideOut slideOut = core::SlideOut::None;
    bool bent = false; // an arrow rises from it
    /// Where the barline after its measure begins, once that measure is drawn.
    std::optional<double> barline{};
};

// What an arc on a string has to know of the strings beside it, as a column is
// drawn: whether the notes there are joined to those before them, on which side
// of the numbers, and where the numbers are.
struct StringJoint {
    int side = 0;               // of a hammer-on's or a slide's arc: -1 over, 1 under
    bool numbered = false;      // it has a number in the column
    double half = 0.0;          // half as wide as that number
    std::optional<double> from; // the centre of the last number before it
    double fromHalf = 0.0;      // half as wide as that one
};

// Where an arc goes: between two x, `gap` from its string.
struct ArcRoom {
    double from = 0.0;
    double to = 0.0;
    double gap = capHeight(kFretSize) / 2 + kArcGap;
    double height = kArcHeight;
    bool crowded = false;

    // How high the arc is: one squeezed in no more than its length allows.
    [[nodiscard]] double rise() const {
        return crowded ? std::min(height, kArcSlope * (to - from)) : height;
    }
};

struct PendingBend {
    double centre = 0.0; // of the fret number
    double peak = 0.0;   // x of the arrow
    double left = 0.0;   // where its line leaves the fret number
    double line = 0.0;   // y of the string
    double top = 0.0;    // top of the fret number
    double rise = 0.0;   // of the arrow's tip over the bottom of the row
    bool labelOver = false;
    bool pre = false; // bent before the attack
    bool release = false;
    std::uint8_t voice = 0;
    std::string label;
    std::size_t measure = 0;
};

// The vibrato of a column whose strings wave, until the next column says whether
// a slide or an arc leaves from them (ADR-0476).
struct PendingWave {
    struct String {
        int string = 1;
        double half = 0.0; // half the width of the number
    };
    std::vector<String> strings;
    core::Vibrato vibrato = core::Vibrato::None;
    MarkPlace place;
};

// The longest fermata of some beats, and the voice it holds: 0 for several.
struct Held {
    core::Fermata fermata = core::Fermata::None;
    std::uint8_t voice = 0;

    void add(const core::Beat& beat, std::uint8_t whose) {
        if (beat.effects.fermata != core::Fermata::None) {
            voice = fermata == core::Fermata::None || voice == whose ? whose : 0;
            fermata = std::max(fermata, beat.effects.fermata);
        }
    }
};

// A palm mute's sleeve round the numbers of one string.
struct Sleeve {
    bool open = false;
    double from = 0.0; // the centre of its first number
    double to = 0.0;   // and of its last
    std::uint8_t voice = 0;
    std::size_t measure = 0;
};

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
              bool alone, bool rhythm, const SymbolDrawings& drawings, const core::Track* track,
              StyledStrokes strokes)
        : StaffWriter(font, kLineSpace * (staff.tuning()->stringCount() - 1),
                      static_cast<std::size_t>(staff.tuning()->stringCount())),
          song_(song), staff_(staff), alone_(alone), showRhythm_(rhythm), drawings_(drawings),
          strokes_(std::move(strokes)), rows_(font, drawings), dynamics_(font),
          aboveRow_(font, true, track), lyrics_(staff) {}

    double header(std::size_t first, HeaderPart part, double x) override {
        measure_ = first;
        if (part == HeaderPart::Clef) {
            dynamics_.start(staff_, first);
            if (alone_) {
                lyrics_.start(first);
            }
            const Glyph clef = lineCount() >= 5 ? Glyph::TabClef6 : Glyph::TabClef4;
            const BoundingBox& box = metrics(clef).box;
            return glyphFrom(clef, x + kClefX,
                             height() / 2 + (box.southWest.y + box.northEast.y) / 2, Role::Clef);
        }
        // Under a standard staff the time signature is that staff's: the
        // tablature shows it only when it stands alone (ADR-0113).
        if (part == HeaderPart::Time && alone_ &&
            (first == 0 || song_.measureHeader(first - 1).timeSignature !=
                               song_.measureHeader(first).timeSignature)) {
            x = timeSignature(song_.measureHeader(first).timeSignature, x + kHeaderGap,
                              height() / 2);
        }
        return x;
    }

    double changes(std::size_t m, HeaderPart part, double x) override {
        measure_ = m;
        if (part == HeaderPart::Time && alone_ &&
            song_.measureHeader(m).timeSignature != song_.measureHeader(m - 1).timeSignature) {
            x = timeSignature(song_.measureHeader(m).timeSignature, x + kHeaderGap, height() / 2);
        }
        return x;
    }

    void collect(std::size_t m, std::vector<ColumnInk>& ink) override {
        measure_ = m;
        measureIndex_ = m;
        repeat_ = context_.at(m).repeat;
        clearColumns();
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
                    if (std::optional<TabNote> tab = tabNote(note, isTied(m, v, beat, note))) {
                        tab->voice = voiceNumber;
                        if (&note == &beat.notes.front()) {
                            tab->scrape = scrapeBeside(note, beat);
                        }
                        column.notes.push_back(std::move(*tab));
                        notes = true;
                    }
                }
                for (const core::Grace& grace : beat.graces) {
                    TabGrace small;
                    for (const core::Note& note : grace.notes) {
                        if (std::optional<TabNote> tab =
                                tabNote(note, false, kFretSize * kGraceScale)) {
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
                        if (std::optional<TabNote> tab =
                                tabNote(note, isTied(m, v, beat, note), kFretSize, &taken)) {
                            taken[static_cast<std::size_t>(tab->string)] = true;
                            tab->voice = voiceNumber;
                            if (&note == &beat.notes.front()) {
                                tab->scrape = scrapeBeside(note, beat);
                            }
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
                const auto i = static_cast<std::size_t>(beat - rhythm_.begin());
                item.right = dotsFrom(i, centre) + dotsWidth(beat->duration.dots());
            }
            if (column.notes.empty()) {
                const bool rests = beat != rhythm_.end() && beat->rest;
                const double width = rests ? widthOf(restFor(beat->duration)) : 0.0;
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
                if (note.scrape != core::PickScrape::None) {
                    right += kScrapeGap + kScrapeLeast;
                }
                if (!effects.bend.isEmpty()) {
                    const auto [pre, release] = bendShape(effects.bend);
                    right = std::max(right, centre +
                                                (pre ? prebendBeside(column.notes, note)
                                                     : half + kBendGap + kBendWidth) +
                                                (release ? kReleaseWidth : 0.0) + kArrowWidth / 2);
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
            column.spread = spreadOf(column);
            if (column.spread != nullptr) {
                column.spreadX = item.left - kSpreadGap - kSpreadWidth / 2;
                item.left -= kSpreadGap + kSpreadWidth;
            }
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
        start_ = start;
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
            if (alone_) { // no standard staff over it to show it (ADR-0085)
                Held held;
                const auto& voices = staff_.measure(measureIndex_).voices;
                for (std::size_t v = 0; v < voices.size(); ++v) {
                    for (const core::Beat& beat : voices[v].beats) {
                        held.add(beat, static_cast<std::uint8_t>(v + 1));
                    }
                }
                const double centre = (start + barline) / 2;
                fermataSign(held, {.centre = centre, .end = barline, .measure = measure_});
            }
            settleWave(nullptr);
            muted({}, barline);
            rows_.column({}, {.centre = barline, .end = barline, .measure = measure_});
            closeMeasure(barline);
            return;
        }
        strokes_.read(staff_.measure(measureIndex_));
        for (std::size_t c = 0; c < columns_.size(); ++c) {
            TabColumn& column = columns_[c];
            column.x = columnX(positions, column.start);
            spreadEdge_ = spreadEdge(column, column.x);
            const double centre = column.x + centreOf(column);
            if (column.notes.empty()) {
                // Another voice's rest is rhythm, which is not shown (ADR-0041).
                const auto item = std::ranges::find(rhythm_, column.start, &RhythmItem::start);
                if (item != rhythm_.end() && item->rest) {
                    const ScopedVoice scopedVoice(*this, rhythmVoice_);
                    glyphCentred(restFor(item->duration), centre, height() / 2, Role::Rest);
                }
            }
            ColumnTechniques marks;
            std::optional<core::Dynamic> loudest;
            for (const core::Beat* beat : column.beats) {
                addTechniques(marks, *beat, voiceOf(*beat));
                strokes_.add(marks, *beat, voiceOf(*beat));
                addStruck(loudest, *beat);
            }
            const double end = nextColumnX(positions, column.start, barline) - kRunEndGap;
            const MarkPlace place{.centre = centre, .end = end, .measure = measure_};
            // On the strings, before the line of the strum that comes next too.
            double free = end;
            if (c + 1 < columns_.size()) {
                const TabColumn& next = columns_[c + 1];
                free = std::min(free, spreadEdge(next, columnX(positions, next.start)));
            }
            settleWave(&column);
            ornament(column, place);
            harmonic(marks, column, place);
            wave(marks, column, place, free);
            if (drawings_.letRing == LetRingDrawing::Arcs) {
                marks.letRing = false;
                ringing(column, centre, free);
            }
            if (drawings_.palmMute == PalmMuteDrawing::Sleeve) {
                muted(column.notes, centre);
            }
            // Dynamics go under the standard notation when the system has it.
            if (alone_ && loudest) {
                dynamics_.strike(*loudest, centre, measure_);
            }
            for (const TabGrace& grace : column.graces) {
                readJoints(grace.notes);
                for (const TabNote& note : grace.notes) {
                    drawNote(note, centre + grace.offset, grace.notes);
                }
            }
            readJoints(column.notes);
            for (const TabNote& note : column.notes) {
                drawNote(note, centre, column.notes);
            }
            if (column.spread != nullptr) {
                strumBeside(column);
                marks.strum = core::Strum::None;
            }
            if (marks.pickScrape != core::PickScrape::None && scrape(column, centre, free)) {
                marks.pickScrape = core::PickScrape::None;
            }
            if (alone_) {
                stresses(column.beats, centre);
                articulations(column, place);
                breath(column);
            }
            if (rows_.wants(marks)) {
                rows_.column(marks, place);
            }
        }
        if (!rhythm_.empty()) {
            drawRhythm();
        }
        closeMeasure(barline);
    }

private:
    // The voice, from 1, of a beat of the measure drawn.
    [[nodiscard]] std::uint8_t voiceOf(const core::Beat& beat) const {
        const auto& voices = staff_.measure(measureIndex_).voices;
        const std::less<const core::Beat*> before{};
        for (std::size_t v = 0; v < voices.size(); ++v) {
            const std::vector<core::Beat>& beats = voices[v].beats;
            if (!beats.empty() && !before(&beat, &beats.front()) && !before(&beats.back(), &beat)) {
                return static_cast<std::uint8_t>(v + 1);
            }
        }
        return 0;
    }

    // The beat of a column whose chord is spread over its strings with a line
    // beside its numbers: a brush or an arpeggio of two notes or more. A single
    // note's keeps its arrow over the staff, as a pattern of strums does.
    [[nodiscard]] static const core::Beat* spreadOf(const TabColumn& column) {
        const auto found = std::ranges::find_if(column.beats, [](const core::Beat* beat) {
            return beat->notes.size() > 1 && beat->effects.strum != core::Strum::None &&
                   beat->effects.strumStyle != core::StrumStyle::Rasgueado;
        });
        return found == column.beats.end() ? nullptr : *found;
    }

    // Where the marks between the numbers before `column`, drawn at `x`, and its
    // own end: at that line, if it has one.
    [[nodiscard]] static double spreadEdge(const TabColumn& column, double x) {
        return column.spread == nullptr ? std::numeric_limits<double>::max()
                                        : x + column.spreadX - kSpreadWidth / 2 - kSpreadClear;
    }

    // That line, from over the highest of its strings to under the lowest. A
    // stroke down goes over the strings from the lowest up, and so does its
    // arrow on the page.
    void strumBeside(const TabColumn& column) {
        int highest = core::Tuning::kMaxStrings;
        int lowest = 1;
        std::uint8_t voice = 0;
        for (const TabNote& note : column.notes) {
            if (std::ranges::any_of(column.spread->notes, [&note](const core::Note& other) {
                    return &other == note.note;
                })) {
                highest = std::min(highest, note.string);
                lowest = std::max(lowest, note.string);
                voice = voice == 0 ? note.voice : voice;
            }
        }
        if (highest > lowest) {
            return;
        }
        const ScopedVoice scopedVoice(*this, voice);
        const double x = column.x + column.spreadX;
        const double top = kLineSpace * (highest - 1) - kSpreadOver;
        const double bottom = kLineSpace * (lowest - 1) + kSpreadOver;
        spread(x, top, bottom, column.spread->effects.strum == core::Strum::Down,
               column.spread->effects.strumStyle == core::StrumStyle::Arpeggio);
        if (top < 0.0) {
            rows_.reserve(Row::Ink, x - kSpreadWidth / 2, x + kSpreadWidth / 2, -top - kRowClear);
        }
    }

    // The edge of the pick along the string: a wave that leaves the number of
    // the beat's first note and falls or rises across its string.
    bool scrape(const TabColumn& column, double centre, double end) {
        for (const TabNote& note : column.notes) {
            const core::PickScrape way = note.scrape;
            if (way == core::PickScrape::None) {
                continue;
            }
            const ScopedVoice scopedVoice(*this, note.voice);
            const double y = kLineSpace * (note.string - 1);
            const double from = centre + note.width / 2 + kScrapeGap;
            const double to = std::max(from + kScrapeLeast, std::min(end, from + kScrapeMost));
            const double lean = way == core::PickScrape::Down ? kScrapeLean : -kScrapeLean;
            clearString(from - 0.1, to + 0.1, y, Role::Technique);
            CurveItem pen;
            pen.thickness = pen.endThickness = kBendThickness;
            pen.role = Role::Technique;
            pen.voice = currentVoice();
            pen.measure = static_cast<std::uint32_t>(measure_);
            const std::size_t first = list_.curves.size();
            waveLine(list_, {from, y}, {to, y}, kScrapeSwing, kScrapePeriod, pen);
            // Leaning from `lean` over the string to as much under it.
            const auto leaned = [&](Point& point) {
                point.y += lean * (2.0 * (point.x - from) / (to - from) - 1.0);
            };
            for (std::size_t i = first; i < list_.curves.size(); ++i) {
                CurveItem& piece = list_.curves[i];
                for (Point* point : {&piece.from, &piece.control1, &piece.control2, &piece.to}) {
                    leaned(*point);
                }
            }
            return true;
        }
        return false;
    }

    void stresses(std::span<const core::Beat* const> beats, double centre) {
        for (const core::Beat* beat : beats) {
            if (beat->effects.stress != core::Stress::None && !beat->notes.empty()) {
                dynamics_.stress(beat->effects.stress, centre, measure_);
                return;
            }
        }
    }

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
            const double left = column.x + column.breath;
            glyph(*mark, left - box.southWest.x, foot + box.southWest.y, Role::Articulation);
            if (*mark != Glyph::Caesura) {
                rows_.reserve(Row::Ink, left, left + box.width(),
                              kBreathRaise + box.height() - kRowClear);
            }
        }
    }

    // The frets the other notes of `note`'s trill, mordent or turn are at, a
    // turn's two in the order they are played; empty when they lie under the
    // open string.
    [[nodiscard]] std::string otherFrets(const TabNote& note) const {
        const core::NoteEffects& effects = note.note->effects;
        std::string frets;
        const auto add = [&](int fret) {
            if (fret >= 0) {
                frets += (frets.empty() ? "" : " ") + std::to_string(fret);
            }
        };
        if (effects.trill.isTrill()) {
            add(note.fret + effects.trill.semitones);
            return frets;
        }
        const core::KeySignature& key = song_.measureHeader(measureIndex_).keySignature;
        const core::OrnamentSteps steps = core::ornamentSteps(effects.ornament);
        for (std::size_t i = 0; i < steps.count; ++i) {
            if (steps.steps[i] > 0) {
                add(note.fret + core::semitonesToNextStep(note.note->pitch, key));
            } else if (steps.steps[i] < 0) {
                add(note.fret - core::semitonesToPreviousStep(note.note->pitch, key));
            }
        }
        return frets;
    }

    // A trill, a mordent or a turn of the column. Its sign is the standard
    // notation's when the system has it: the tablature then adds only the frets
    // of the other notes (ADR-0476).
    void ornament(const TabColumn& column, MarkPlace place) {
        const auto trilled = std::ranges::find_if(
            column.notes, [](const TabNote& note) { return note.note->effects.trill.isTrill(); });
        const bool trill = trilled != column.notes.end();
        const auto found =
            trill ? trilled : std::ranges::find_if(column.notes, [](const TabNote& note) {
                return note.note->effects.ornament != core::Ornament::None;
            });
        if (found == column.notes.end()) {
            return;
        }
        place.voice = found->voice;
        std::string frets =
            trill || drawings_.ornament == OrnamentDrawing::Fret ? otherFrets(*found) : "";
        if (alone_) {
            rows_.ornament(trill ? Glyph::OrnamentTrill
                                 : ornamentGlyph(found->note->effects.ornament),
                           std::move(frets), place);
        } else if (!frets.empty()) {
            rows_.otherFrets(frets, place);
        }
    }

    // An artificial or a tapped harmonic with the fret the other hand touches,
    // as far above the note's as the node is.
    void harmonic(ColumnTechniques& marks, const TabColumn& column, const MarkPlace& place) {
        if (marks.harmonic != core::HarmonicKind::Artificial &&
            marks.harmonic != core::HarmonicKind::Tapped) {
            return;
        }
        const auto note = std::ranges::find_if(column.notes, [&marks](const TabNote& other) {
            return other.note->effects.harmonic.kind == marks.harmonic;
        });
        if (note == column.notes.end() || note->note->effects.harmonic.fretTenths <= 0) {
            return; // its name alone, as the row writes it
        }
        core::Harmonic node = note->note->effects.harmonic;
        node.fretTenths = static_cast<std::int16_t>(node.fretTenths + note->fret * 10);
        rows_.harmonic(marks.harmonic, harmonicFret(node, note->fret),
                       place.of(marks.voices.harmonic));
        marks.harmonic = core::HarmonicKind::None;
    }

    // The vibrato of the column: on its strings when each note leaves room for
    // the wave and nothing else rises or slides from it, unless the next column
    // says otherwise; over the staff if not.
    void wave(ColumnTechniques& marks, const TabColumn& column, MarkPlace place, double free) {
        place.end = std::min(place.end, free);
        if (marks.vibrato == core::Vibrato::None || drawings_.vibrato != VibratoDrawing::String) {
            return;
        }
        PendingWave pending{.strings = {}, .vibrato = marks.vibrato, .place = place};
        for (const TabNote& note : column.notes) {
            const core::NoteEffects& effects = note.note->effects;
            if (effects.vibrato == core::Vibrato::None) {
                continue;
            }
            if (place.end - place.centre - note.width / 2 - kWaveGap < kWaveLeast ||
                !effects.bend.isEmpty() || effects.slideOut != core::SlideOut::None) {
                return;
            }
            pending.place.voice = note.voice;
            pending.strings.push_back({.string = note.string, .half = note.width / 2});
        }
        if (!pending.strings.empty()) {
            marks.vibrato = core::Vibrato::None;
            wave_ = std::move(pending);
        }
    }

    // Draws the vibrato that waited for `next`, the column after it, or for the
    // end of the line.
    void settleWave(const TabColumn* next) {
        if (!wave_) {
            return;
        }
        const PendingWave waiting = *std::exchange(wave_, std::nullopt);
        const bool joined = next != nullptr && std::ranges::any_of(waiting.strings, [&](auto from) {
                                return std::ranges::any_of(next->notes, [&](const TabNote& note) {
                                    return note.string == from.string &&
                                           (note.note->effects.legatoFromPrevious ||
                                            note.note->effects.slideIn != core::SlideIn::None);
                                });
                            });
        const std::size_t here = std::exchange(measure_, waiting.place.measure);
        if (joined) {
            rows_.vibrato(waiting.vibrato, waiting.place);
        } else {
            const ScopedVoice scopedVoice(*this, waiting.place.voice);
            const bool wide = waiting.vibrato == core::Vibrato::Wide;
            CurveItem pen;
            pen.thickness = pen.endThickness = kBendThickness;
            pen.role = Role::Vibrato;
            pen.voice = currentVoice();
            pen.measure = static_cast<std::uint32_t>(measure_);
            for (const PendingWave::String& string : waiting.strings) {
                const double y = kLineSpace * (string.string - 1);
                const double from = waiting.place.centre + string.half + kWaveGap;
                clearString(from - kWaveGap, waiting.place.end, y, Role::Vibrato);
                waveLine(list_, {from, y}, {waiting.place.end, y}, wide ? 0.5 : 0.27,
                         wide ? 1.5 : 1.1, pen);
            }
        }
        measure_ = here;
    }

    // Between `left` and `right`, the wider side of the barline that parts them,
    // if any: up to the `barline`, or from the start of the measure drawn.
    [[nodiscard]] std::pair<double, double> besideBarline(double left, double right,
                                                          std::optional<double> barline) const {
        if (!barline) {
            return {left, right};
        }
        return *barline - left > right - start_ ? std::pair(left, *barline)
                                                : std::pair(start_, right);
    }

    // The measure ends at `barline`: the notes last played on their strings are
    // now before it.
    void closeMeasure(double barline) {
        for (std::optional<LastNote>& last : last_) {
            if (last && !last->barline) {
                last->barline = barline;
            }
        }
    }

    // Clears the string's line from `from` to `to` for the mark of `role` drawn
    // on it: a knocked-out text that writes nothing.
    void clearString(double from, double to, double y, Role role) {
        const double size = kStringClear / (capHeight(1.0) + 2 * kKnockoutPad);
        const double space = textWidth(" ", size);
        const double room = to - from - 2 * kKnockoutPad * size;
        if (room < space) {
            return;
        }
        text(std::string(static_cast<std::size_t>(room / space), ' '),
             {(from + to) / 2, y + capHeight(size) / 2}, size, role, TextAlign::Centre, true);
    }

    // An open arc from each note that rings on.
    void ringing(const TabColumn& column, double centre, double end) {
        for (const TabNote& note : column.notes) {
            if (!note.note->effects.letRing) {
                continue;
            }
            const ScopedVoice scopedVoice(*this, note.voice);
            const double from = centre + note.width / 2 + kRingGap;
            const double length = std::clamp(end - from, kRingLeast, kRingMost);
            const double y = kLineSpace * (note.string - 1) + kRingDrop;
            curve({from, y}, {from + length, y}, kRingHeight, defaults_.tieMidpointThickness,
                  defaults_.tieEndpointThickness, Role::LetRing);
        }
    }

    // Goes on with the sleeves of the strings `notes` mutes and closes the
    // others.
    void muted(std::span<const TabNote> notes, double centre) {
        for (std::size_t string = 1; string < sleeves_.size(); ++string) {
            Sleeve& sleeve = sleeves_[string];
            const auto note = std::ranges::find_if(notes, [string](const TabNote& other) {
                return static_cast<std::size_t>(other.string) == string &&
                       other.note->effects.palmMute;
            });
            if (note == notes.end()) {
                closeSleeve(string);
            } else if (sleeve.open) {
                sleeve.to = centre;
            } else {
                sleeve = Sleeve{.open = true,
                                .from = centre,
                                .to = centre,
                                .voice = note->voice,
                                .measure = measure_};
            }
        }
    }

    void closeSleeve(std::size_t string) {
        Sleeve& sleeve = sleeves_[string];
        if (!std::exchange(sleeve.open, false)) {
            return;
        }
        const ScopedVoice scopedVoice(*this, sleeve.voice);
        const std::size_t here = std::exchange(measure_, sleeve.measure);
        const double y = kLineSpace * (static_cast<double>(string) - 1);
        const double left = sleeve.from - kSleeveReach + kSleeveHalf;
        const double right = sleeve.to + kSleeveReach - kSleeveHalf;
        for (const double side : {-kSleeveHalf, kSleeveHalf}) {
            line({left, y + side}, {right, y + side}, kSleeveThickness, Role::PalmMute);
        }
        const double round = kSleeveHalf * 4 / 3; // a half circle, near enough
        stroke({left, y - kSleeveHalf}, {left - round, y - kSleeveHalf},
               {left - round, y + kSleeveHalf}, {left, y + kSleeveHalf}, kSleeveThickness,
               Role::PalmMute);
        stroke({right, y - kSleeveHalf}, {right + round, y - kSleeveHalf},
               {right + round, y + kSleeveHalf}, {right, y + kSleeveHalf}, kSleeveThickness,
               Role::PalmMute);
        measure_ = here;
    }

    // The articulations and the fermata of a column of a tablature that stands
    // alone, which a standard staff would show (ADR-0085, ADR-0476): the dot
    // nearest the number, the accent outside, as by a notehead.
    void articulations(const TabColumn& column, MarkPlace place) {
        bool staccato = false;
        bool staccatissimo = false;
        bool tenuto = false;
        bool prebend = false; // a line rises from the number: the marks go left of it
        core::Accent accent = core::Accent::None;
        for (const TabNote& note : column.notes) {
            const core::NoteEffects& effects = note.note->effects;
            const bool marked = effects.staccato || effects.staccatissimo || effects.tenuto ||
                                effects.accent != core::Accent::None;
            if (marked && place.voice == 0) {
                place.voice = note.voice;
            }
            staccato = staccato || effects.staccato;
            staccatissimo = staccatissimo || effects.staccatissimo;
            tenuto = tenuto || effects.tenuto;
            accent = std::max(accent, effects.accent);
            prebend = prebend || (!effects.bend.isEmpty() && bendShape(effects.bend).first);
        }
        double lift = kArticulationLift;
        const auto add = [&](Glyph mark) {
            const BoundingBox& box = metrics(mark).box;
            const double centre =
                prebend ? place.centre - kPrebendGap - box.width() / 2 : place.centre;
            rows_.sign(Row::Articulation, mark, centre, place, Role::Articulation, 1.0, lift);
            lift += box.height() + kArticulationGap;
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
        Held held;
        for (const core::Beat* beat : column.beats) {
            held.add(*beat, voiceOf(*beat));
        }
        fermataSign(held, place);
    }

    void fermataSign(const Held& held, MarkPlace place) {
        if (held.fermata == core::Fermata::None) {
            return;
        }
        place.voice = held.voice;
        rows_.sign(Row::Fermata,
                   held.fermata == core::Fermata::Short  ? Glyph::FermataShortAbove
                   : held.fermata == core::Fermata::Long ? Glyph::FermataLongAbove
                                                         : Glyph::FermataAbove,
                   place.centre, place, Role::Fermata);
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
                if (!isTied(next, v, beats.front(), note) || !note.position ||
                    note.position->string < 1 ||
                    static_cast<std::size_t>(note.position->string) >= last_.size()) {
                    continue;
                }
                const std::optional<LastNote>& from =
                    last_[static_cast<std::size_t>(note.position->string)];
                if (from && from->fret == note.position->fret) {
                    const std::size_t below = static_cast<std::size_t>(note.position->string) + 1;
                    const bool crowded = below < last_.size() && last_[below] &&
                                         last_[below]->centre >= from->centre;
                    tie(note.position->string,
                        {.from = from->centre + (crowded ? from->halfWidth : kArcInset),
                         .to = end});
                }
            }
        }
    }

    // A tie under the numbers it joins, as an arc over them is a hammer-on.
    void tie(int string, const ArcRoom& room) {
        if (room.to <= room.from) {
            return;
        }
        const double y = kLineSpace * (string - 1) + room.gap;
        curve({room.from, y}, {room.to, y}, room.rise(), defaults_.tieMidpointThickness,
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
            break;
        }
        groups_.clear();
        beamGroups(rhythm_, song_.measureHeader(measureIndex_).timeSignature, groups_);
        groupOf_.assign(rhythm_.size(), -1);
        for (std::size_t g = 0; g < groups_.size(); ++g) {
            for (std::size_t i = groups_[g].first; i <= groups_[g].last; ++i) {
                groupOf_[i] = static_cast<int>(g);
            }
        }
    }

    // The flag of rhythm item i, which no beam takes.
    [[nodiscard]] std::optional<Glyph> flagOf(std::size_t i) const {
        const int beams = beamCount(rhythm_[i].duration.value());
        if (beams == 0 || groupOf_[i] >= 0) {
            return std::nullopt;
        }
        return offsetGlyph(Glyph::Flag8thDown, 2 * (beams - 1));
    }

    // Where `flag` goes by a stem at x: its origin, y from the stem's end.
    [[nodiscard]] Point flagAt(Glyph flag, double x) const {
        const Point attach = metrics(flag).anchor(Anchor::StemDownSW).value_or(Point{});
        return {x - defaults_.stemThickness / 2 - attach.x, attach.y};
    }

    // Where the dots of rhythm item i start, its stem at x: past its flag.
    [[nodiscard]] double dotsFrom(std::size_t i, double x) const {
        const double from = x + kRhythmDotGap;
        const std::optional<Glyph> flag = flagOf(i);
        if (!flag) {
            return from;
        }
        return std::max(from, flagAt(*flag, x).x + metrics(*flag).box.northEast.x + kDotSeparation);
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
        for (std::size_t i = 0; i < rhythm_.size(); ++i) {
            const RhythmItem& item = rhythm_[i];
            const core::NoteValue value = item.duration.value();
            if (item.rest || value < core::NoteValue::Half) {
                continue;
            }
            const double x = rhythmX_[i];
            line({x, value == core::NoteValue::Half ? top + kRhythmStem / 2 : top}, {x, end},
                 stemWidth, Role::Stem);
            if (const std::optional<Glyph> flag = flagOf(i)) {
                const Point origin = flagAt(*flag, x);
                glyph(*flag, origin.x, end + origin.y, Role::Flag);
            }
            double dotX = dotsFrom(i, x);
            for (int d = 0; d < item.duration.dots(); ++d) {
                dotX = glyphFrom(Glyph::AugmentationDot, dotX, end - kRhythmDotRise, Role::Dot) +
                       kDotSeparation;
            }
        }
        for (const BeamGroup& group : groups_) {
            rhythmBeams(group, end);
        }
        for (const TupletSpan& span : tupletSpans(rhythm_)) {
            const int g = groupOf_[span.first];
            bool beamed = g >= 0;
            for (std::size_t i = span.first; beamed && i <= span.last; ++i) {
                beamed = groupOf_[i] == g;
            }
            if (beamed) {
                const BeamGroup& group = groups_[static_cast<std::size_t>(g)];
                for (std::size_t i = group.first; beamed && i <= group.last; ++i) {
                    beamed = !rhythm_[i].duration.tuplet().isNone();
                }
            }
            const TupletNumber number = tupletNumber(span.tuplet.actual());
            const double from = rhythmX_[span.first];
            const double to = rhythmX_[span.last];
            if (beamed) {
                drawTupletNumber(number, (from + to) / 2, end + kTupletGap + number.top);
                continue;
            }
            tupletBracket(number, from, to, end + bracketReach(number), false);
        }
    }

    // The beams of one group, the primary one at the end of the stems and the
    // others above it; a lone shorter note gets a short beam towards its group.
    void rhythmBeams(const BeamGroup& group, double end) {
        const double thickness = defaults_.beamThickness;
        const double stemWidth = defaults_.stemThickness;
        const double step = thickness + defaults_.beamSpacing;
        int levels = 1;
        const auto count = [&](std::size_t i) {
            return beamCount(rhythm_[i].duration.value());
        };
        for (std::size_t i = group.first; i <= group.last; ++i) {
            levels = std::max(levels, count(i));
        }
        for (int level = 1; level <= levels; ++level) {
            const double y = end - thickness / 2 - (level - 1) * step;
            const auto add = [&](double left, double right) {
                StaffWriter::beam({left, y}, {right, y}, thickness);
            };
            std::size_t k = group.first;
            while (k <= group.last) {
                if (count(k) < level) {
                    ++k;
                    continue;
                }
                std::size_t j = k;
                while (j < group.last && count(j + 1) >= level) {
                    ++j;
                }
                const double leftStem = rhythmX_[k];
                const double rightStem = rhythmX_[j];
                if (j > k) {
                    add(leftStem - stemWidth / 2, rightStem + stemWidth / 2);
                } else if (k == group.first) {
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

    [[nodiscard]] static Glyph restFor(const core::Duration& duration) {
        return offsetGlyph(Glyph::RestDoubleWhole, static_cast<int>(duration.value()));
    }

    // A bend made before the attack, and one that comes back down.
    [[nodiscard]] static std::pair<bool, bool> bendShape(const core::BendCurve& bend) {
        const std::vector<core::BendPoint>& points = bend.points();
        const bool pre = points.front().position == 0 && points.front().cents > 0;
        const bool release = points.back().cents < bend.maxCents();
        return {pre, release};
    }

    // Drops the last measure's columns and keeps the room of their lists.
    void clearColumns() {
        for (TabColumn& column : columns_) {
            column.notes.clear();
            column.beats.clear();
            spares_.push_back(std::move(column));
        }
        columns_.clear();
    }

    TabColumn& columnAt(const Fraction& start) {
        const auto it = std::ranges::lower_bound(columns_, start, {}, &TabColumn::start);
        if (it != columns_.end() && it->start == start) {
            return *it;
        }
        TabColumn column;
        if (!spares_.empty()) {
            column.notes = std::move(spares_.back().notes);
            column.beats = std::move(spares_.back().beats);
            spares_.pop_back();
        }
        column.start = start;
        return *columns_.insert(it, std::move(column));
    }

    // Whether the tie on `note`, of `beat` in voice v of measure m, continues
    // a note, or the music a repeat sign before it stands for. A note whose tie
    // does not is struck (ADR-0394) and written as any other.
    [[nodiscard]] bool isTied(std::size_t m, std::size_t v, const core::Beat& beat,
                              const core::Note& note) const {
        if (!note.effects.tiedFromPrevious) {
            return false;
        }
        const auto b = static_cast<std::size_t>(&beat - staff_.measure(m).voices[v].beats.data());
        const auto n = static_cast<std::size_t>(&note - beat.notes.data());
        return (b == 0 && m > 0 && staff_.measure(m - 1).repeat != core::MeasureRepeat::None) ||
               core::TieChains(song_, staff_, v).previous({.measure = m, .beat = b, .note = n});
    }

    // Where the note is played (its position, or the lowest fret that sounds
    // it, on a string not `taken` when one can) and what the tablature
    // writes for it, its text `size` high and smaller when it is `tied`.
    [[nodiscard]] std::optional<TabNote> tabNote(const core::Note& note, bool tied,
                                                 double size = kFretSize,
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
        tab.tied = tied;
        if (effects.ghost || tied) {
            tab.size *= kSoftScale;
        }
        tab.width = textWidth(tab.text, size);
        return tab;
    }

    // The arc `note` is joined with to the last number of its string: under the
    // numbers when an arrow rises from that one; 0 for none.
    [[nodiscard]] int arcSide(const TabNote& note) const {
        const std::optional<LastNote>& previous = last_[static_cast<std::size_t>(note.string)];
        if (!previous || (!note.note->effects.legatoFromPrevious &&
                          previous->slideOut != core::SlideOut::Legato)) {
            return 0;
        }
        return previous->bent ? 1 : -1;
    }

    // Reads joints_ for the notes about to be drawn together.
    void readJoints(std::span<const TabNote> notes) {
        for (std::size_t s = 0; s < last_.size(); ++s) {
            joints_[s] = {};
            if (last_[s]) {
                joints_[s].from = last_[s]->centre;
                joints_[s].fromHalf = last_[s]->halfWidth;
            }
        }
        for (const TabNote& note : notes) {
            StringJoint& joint = joints_[static_cast<std::size_t>(note.string)];
            joint.numbered = true;
            joint.half = note.width / 2;
            joint.side = arcSide(note);
        }
    }

    // The room of an arc on `string` from the number `left` to the one at
    // `right`, `half` as wide on each side, towards `side`: over them both, or
    // between them where the next string has numbers beside them. Where it has
    // some between the two, the arc lies low along its own string.
    [[nodiscard]] ArcRoom arcRoom(int string, int side, const LastNote& left, double right,
                                  double half) const {
        const StringJoint& next = joints_[static_cast<std::size_t>(string + side)];
        const bool before = next.from && *next.from == left.centre;
        const bool between = next.from && *next.from > left.centre;
        ArcRoom room{.from = left.centre + kArcInset, .to = right - kArcInset};
        if (next.numbered || before || between) {
            room.from = left.centre + std::max(left.halfWidth, before ? next.fromHalf : 0.0);
            room.to = right - std::max(half, next.half);
            room.crowded = true;
        }
        if (between) {
            room.gap = kArcLowGap;
            room.height = kArcLow;
        }
        return room;
    }

    // Whether the next string's arc says it for `string` too: the notes of a
    // chord joined together have one, over them all (ADR-0478).
    [[nodiscard]] bool arcShared(int string, int side) const {
        const StringJoint& next = joints_[static_cast<std::size_t>(string + side)];
        return next.side == side && next.from == here(string).from;
    }

    [[nodiscard]] const StringJoint& here(int string) const {
        return joints_[static_cast<std::size_t>(string)];
    }

    // How far right of the numbers' centre the prebend of `note` rises, clear of
    // the numbers on the strings over it: 0 without any.
    [[nodiscard]] static double prebendBeside(std::span<const TabNote> together,
                                              const TabNote& note) {
        double half = 0.0;
        for (const TabNote& other : together) {
            if (other.string < note.string) {
                half = std::max({half, other.width / 2, note.width / 2});
            }
        }
        return half > 0.0 ? half + kBendGap + kArrowWidth / 2 : 0.0;
    }

    // Draws `note`, one of those struck `together`.
    void drawNote(const TabNote& note, double centre, std::span<const TabNote> together) {
        const ScopedVoice scopedVoice(*this, note.voice);
        const double y = kLineSpace * (note.string - 1);
        const double half = note.width / 2;
        const double cap = capHeight(note.size);
        const core::NoteEffects& effects = note.note->effects;
        if (!note.tied || effects.ghost || drawings_.tie == TieDrawing::Number) {
            text(note.text, {centre, y + cap / 2}, note.size, Role::FretNumber, TextAlign::Centre,
                 true);
        }
        std::optional<LastNote>& previous = last_[static_cast<std::size_t>(note.string)];
        if (note.string == 1) {
            top_ = std::min(top_, y - cap / 2);
        }
        if (note.tied) {
            const bool joined = previous && previous->fret == note.fret;
            ArcRoom room;
            if (joined) {
                room = arcRoom(note.string, 1, *previous, centre, half);
            } else { // to nothing on the line: a stub before the number
                const StringJoint& below = joints_[static_cast<std::size_t>(note.string) + 1];
                room.crowded = below.numbered;
                const double beside = below.numbered ? std::max(half, below.half) : half;
                room.from = std::min(centre - beside, spreadEdge_) - kTieStub;
                room.to = centre - (below.numbered ? beside : kArcInset);
            }
            if (room.from < spreadEdge_) {
                room.to = std::min(room.to, spreadEdge_);
            }
            tie(note.string, room);
        }
        if (previous) {
            const bool slide = previous->slideOut == core::SlideOut::Shift ||
                               previous->slideOut == core::SlideOut::Legato;
            const double left = previous->centre + previous->halfWidth;
            // What joins them ends at the line of a strum between the two.
            const bool strummed = previous->centre < spreadEdge_ && spreadEdge_ < centre;
            const double right = strummed ? spreadEdge_ : centre - half;
            if (slide) {
                const double direction = note.fret > previous->fret   ? 1.0
                                         : note.fret < previous->fret ? -1.0
                                                                      : 0.0;
                const double gap = right - left > 3 * kSlideGap ? kSlideGap : kSlideTight;
                slideLine({left + gap, y + direction * kSlideRise},
                          {right - gap, y - direction * kSlideRise}, y, {left, right},
                          previous->barline);
            }
            if (const int side = arcSide(note); side != 0) {
                ArcRoom room = arcRoom(note.string, side, *previous, centre, half);
                if (strummed) {
                    room.to = std::min(room.to, spreadEdge_);
                    room.crowded = true;
                }
                const double from = room.from;
                const double to = room.to;
                if (!arcShared(note.string, side) && from < to) {
                    const double arcY = y + side * room.gap;
                    curve({from, arcY}, {to, arcY}, side * room.rise(),
                          defaults_.slurMidpointThickness, defaults_.slurEndpointThickness,
                          Role::Slur);
                }
                if (note.string == 1 && !previous->bent) {
                    rows_.reserve(Row::Ink, from, to,
                                  std::max(0.0, kArcGap + kArcHeight - kRowClear));
                }
                if (effects.legatoFromPrevious && !slide && !previous->bent &&
                    note.fret != previous->fret && drawings_.legato == LegatoDrawing::Letter) {
                    const char* letter = note.fret > previous->fret ? "h" : "p";
                    const auto [begins, ends] = besideBarline(left, right, previous->barline);
                    if (ends - begins >
                        textWidth(letter, kLetterSize, TextFace::Bold) + kLetterClear) {
                        text(letter, {(begins + ends) / 2, y + kLetterDrop}, kLetterSize,
                             Role::Slur, TextAlign::Centre, true);
                        list_.texts.back().face = TextFace::Bold;
                    }
                }
            }
        }
        if (effects.slideIn != core::SlideIn::None) {
            const double direction = effects.slideIn == core::SlideIn::FromBelow ? 1.0 : -1.0;
            const double end = centre - half - kSlideGap;
            if (drawings_.slide == SlideDrawing::Curved) {
                clearString(end - kSlideOff, centre - half, y, Role::Slide);
                stroke({end - kSlideOff, y + direction * kSlideCurve},
                       {end - kSlideOff * 0.85, y + direction * kSlideCurve * 0.35},
                       {end - kSlideOff * 0.6, y}, {end, y}, kSlideThickness, Role::Slide);
            } else {
                slideLine({end - kSlideOff, y + direction * kSlideRise},
                          {end, y - direction * kSlideRise}, y, {end - kSlideOff, centre - half});
            }
        }
        if (effects.slideOut == core::SlideOut::Downwards ||
            effects.slideOut == core::SlideOut::Upwards) {
            const double direction = effects.slideOut == core::SlideOut::Downwards ? 1.0 : -1.0;
            const double begin = centre + half + kSlideGap;
            if (drawings_.slide == SlideDrawing::Curved) {
                clearString(centre + half, begin + kSlideOff, y, Role::Slide);
                stroke({begin, y}, {begin + kSlideOff * 0.6, y},
                       {begin + kSlideOff * 0.85, y + direction * kSlideCurve * 0.35},
                       {begin + kSlideOff, y + direction * kSlideCurve}, kSlideThickness,
                       Role::Slide);
            } else {
                slideLine({begin, y - direction * kSlideRise},
                          {begin + kSlideOff, y + direction * kSlideRise}, y,
                          {centre + half, begin + kSlideOff});
            }
        }
        if (!effects.bend.isEmpty()) {
            const auto [pre, release] = bendShape(effects.bend);
            const int cents = effects.bend.maxCents();
            pendingBends_.push_back(PendingBend{
                .centre = centre,
                .peak =
                    centre + (pre ? prebendBeside(together, note) : half + kBendGap + kBendWidth),
                .left = centre + half + kBendGap,
                .line = y,
                .top = y - cap / 2,
                .rise = drawings_.bend == BendDrawing::Level
                            ? kBendLevel
                            : std::min(kBendMost, kBendLeast + kBendPerTone * cents / 200.0),
                .labelOver = release,
                .pre = pre,
                .release = release,
                .voice = note.voice,
                .label = toneText(cents),
                .measure = measure_});
        }
        previous = LastNote{.centre = centre,
                            .halfWidth = half,
                            .fret = note.fret,
                            .slideOut = effects.slideOut,
                            .bent = !effects.bend.isEmpty()};
    }

    // A slide from `from` to `to` across the string at `y`, whose line stops for
    // it between the two x of `cleared`: up to the numbers beside it, and not
    // under the `barline` it crosses, which stays whole.
    void slideLine(Point from, Point to, double y, std::pair<double, double> cleared,
                   std::optional<double> barline = std::nullopt) {
        clearString(cleared.first, barline.value_or(cleared.second), y, Role::Slide);
        if (barline) {
            clearString(start_, cleared.second, y, Role::Slide);
        }
        const Point third{(to.x - from.x) / 3, (to.y - from.y) / 3};
        stroke(from, {from.x + third.x, from.y + third.y}, {to.x - third.x, to.y - third.y}, to,
               kSlideThickness, Role::Slide);
    }

    // Keeps room for the bends of the line. Labels go beside their arrow, or
    // over it where the next arrow is too near.
    void reserveBends() {
        for (std::size_t i = 0; i < pendingBends_.size(); ++i) {
            PendingBend& bend = pendingBends_[i];
            const double width = textWidth(bend.label, kBendLabelSize, TextFace::Bold);
            double right = bend.peak + kBendLabelBeside + width;
            if (i + 1 < pendingBends_.size() && pendingBends_[i + 1].centre > bend.centre) {
                bend.labelOver =
                    bend.labelOver || right > pendingBends_[i + 1].peak - kArrowWidth / 2;
            }
            if (bend.labelOver) {
                right = std::max(bend.peak + std::max(width, kArrowWidth) / 2,
                                 bend.release ? bend.peak + kReleaseWidth : 0.0);
            }
            rows_.reserve(Row::Bend, std::min(bend.left, bend.peak - kArrowWidth / 2), right,
                          bend.rise + (bend.labelOver ? kBendUnderLabel : kBendUnderTip));
        }
    }

    void close(double width) override {
        settleWave(nullptr);
        for (std::size_t string = 1; string < sleeves_.size(); ++string) {
            closeSleeve(string);
        }
        tiesOut(width - defaults_.thinBarlineThickness);
        reserveBends();
        if (!rows_.empty()) {
            const std::size_t next = measureIndex_ + 1;
            rows_.place(list_, top_, width - defaults_.thinBarlineThickness,
                        next < song_.measureCount() ? openingTechniques(staff_.measure(next))
                                                    : ColumnTechniques{});
            for (const PendingBend& bend : pendingBends_) {
                const ScopedVoice scopedVoice(*this, bend.voice);
                measure_ = bend.measure;
                bendArrows(bend, rows_.bottom(Row::Bend) - bend.rise);
            }
            pendingBends_.clear();
        }
        top_ = 0.0;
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

    // A bend: a line from the fret number up to an arrow with its tip at `tip`,
    // the higher the farther the string is bent, and its size in tones; a
    // prebend rises straight from the number, or from a square corner beside
    // those over it in its chord; a release comes back down to the string.
    void bendArrows(const PendingBend& bend, double tip) {
        const double peak = bend.peak;
        const double end = tip + kArrowNotch;
        if (bend.pre && peak > bend.centre) {
            const double from = bend.line - kSlideGap;
            line({bend.left, from}, {peak + kBendThickness / 2, from}, kBendThickness, Role::Bend);
            line({peak, from}, {peak, end}, kBendThickness, Role::Bend);
        } else if (bend.pre) {
            line({peak, bend.top - kBendGap}, {peak, end}, kBendThickness, Role::Bend);
        } else {
            const double from = bend.line - kSlideGap;
            const double turn = std::max(end, bend.line - 1.7);
            stroke({bend.left, from}, {bend.left + kBendWidth * 0.7, from}, {peak, bend.line - 0.8},
                   {peak, turn}, kBendThickness, Role::Bend);
            if (turn > end) {
                line({peak, turn}, {peak, end}, kBendThickness, Role::Bend);
            }
        }
        arrow(peak, tip, -1.0);
        if (bend.release) {
            const double down = peak + kReleaseWidth;
            const double foot = bend.line - kReleaseDrop;
            stroke({peak + 0.3, tip + 0.45}, {peak + 1.0, tip + 0.5}, {down, tip + 1.2},
                   {down, foot - kArrowNotch}, kBendThickness, Role::Bend);
            arrow(down, foot, 1.0);
        }
        if (bend.label.empty()) {
            return;
        }
        const Point at = bend.labelOver ? Point{peak, tip - kBendLabelGap}
                                        : Point{peak + kBendLabelBeside, tip + kBendLabelDrop};
        text(bend.label, at, kBendLabelSize, Role::Bend,
             bend.labelOver ? TextAlign::Centre : TextAlign::Left);
        list_.texts.back().face = TextFace::Bold;
    }

    void stroke(Point from, Point control1, Point control2, Point to, double thickness, Role role) {
        CurveItem item;
        item.from = from;
        item.control1 = control1;
        item.control2 = control2;
        item.to = to;
        item.thickness = thickness;
        item.endThickness = thickness;
        item.role = role;
        item.voice = currentVoice();
        item.measure = static_cast<std::uint32_t>(measure_);
        markVoice(currentVoice());
        list_.curves.push_back(item);
    }

    // An arrow with its tip at (x, y), pointing up (-1) or down (+1), notched
    // where its line ends.
    void arrow(double x, double y, double direction) {
        const double base = y - direction * kArrowLength;
        polygon({{x, y},
                 {x - kArrowWidth / 2, base},
                 {x, y - direction * kArrowNotch},
                 {x + kArrowWidth / 2, base}},
                Role::Bend);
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
    std::vector<BeamGroup> groups_;  // of rhythm_
    std::vector<int> groupOf_;       // and the one of each of its items, -1 without
    SymbolDrawings drawings_;
    StyledStrokes strokes_;
    TechniqueRows rows_;
    DynamicMarks dynamics_;
    AboveRow aboveRow_; // chord symbols, beat text, tuning and sound changes, when alone
    LyricsRow lyrics_;  // when alone (ADR-0084)
    std::size_t measureIndex_ = 0;
    core::MeasureRepeat repeat_ = core::MeasureRepeat::None; // the sign of the measure read
    std::vector<TabColumn> columns_;
    std::vector<TabColumn> spares_; // of measures before, for the room of their lists
    std::array<std::optional<LastNote>, core::Tuning::kMaxStrings + 1> last_{};
    std::array<StringJoint, core::Tuning::kMaxStrings + 2> joints_{}; // one past each end
    double start_ = 0.0; // of the measure drawn, after its barline and changes
    // Of the column drawn: where the line of its strum starts, past all without.
    double spreadEdge_ = std::numeric_limits<double>::max();
    std::vector<PendingBend> pendingBends_;
    std::optional<PendingWave> wave_;
    std::array<Sleeve, core::Tuning::kMaxStrings + 1> sleeves_{};
    double top_ = 0.0; // of the numbers on the top string, negative over the staff
};

} // namespace

std::unique_ptr<StaffWriter> makeTabWriter(const core::Song& song, std::size_t track,
                                           std::size_t staff, const EngravingFont& font, bool alone,
                                           bool rhythm, const SymbolDrawings& drawings) {
    const core::Track& part = song.track(track);
    return std::make_unique<TabWriter>(song, part.staff(staff), font, alone, rhythm, drawings,
                                       staff == 0 ? &part : nullptr,
                                       StyledStrokes(part, drawings.playedStrokes));
}

} // namespace ghostnote::notation::detail
