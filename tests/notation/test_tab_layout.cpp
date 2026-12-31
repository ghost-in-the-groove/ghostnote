// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/layout_issues.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "../common/bravura.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::BendCurve;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::FretPosition;
using ghostnote::core::Grace;
using ghostnote::core::HarmonicKind;
using ghostnote::core::Instrument;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::PalmMute;
using ghostnote::core::Pitch;
using ghostnote::core::SlideIn;
using ghostnote::core::SlideOut;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::BoundingBox;
using ghostnote::notation::capHeight;
using ghostnote::notation::CurveItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::LineItem;
using ghostnote::notation::PolygonItem;
using ghostnote::notation::Role;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextFace;
using ghostnote::notation::TextItem;
using ghostnote::notation::textWidth;
using ghostnote::test::bravura;

namespace {

constexpr double kEpsilon = 1e-9;
constexpr double kLineSpace = 1.5;
constexpr double kFretSize = 1.8; // font size of fret numbers (ADR-0131)

// The note played at `fret` on `string` of a guitar in standard tuning.
Note fretted(int string, int fret) {
    return Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(string, fret)),
                .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                         .fret = static_cast<std::int8_t>(fret)}};
}

Beat beatOf(std::vector<Note> notes, NoteValue value = NoteValue::Quarter) {
    return Beat{.duration = Duration(value), .notes = std::move(notes)};
}

Beat play(int string, int fret, NoteValue value = NoteValue::Quarter) {
    return beatOf({fretted(string, fret)}, value);
}

Beat rest(NoteValue value = NoteValue::Quarter) {
    return Beat{.duration = Duration(value)};
}

// A guitar song (or a bass one) with one voice per measure.
Song guitar(const std::vector<std::vector<Beat>>& measures,
            const Tuning& tuning = Tuning::standardGuitar()) {
    Song song;
    song.appendMeasures(measures.size());
    song.addTrack(Track("Guitar",
                        Instrument{.name = "Guitar", .midiProgram = 25, .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, tuning)}));
    for (std::size_t m = 0; m < measures.size(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = measures[m];
    }
    return song;
}

DisplayList tab(const Song& song) {
    const StaffSelection selection{.view = StaffView::Tablature};
    return layoutSystem(song, std::span(&selection, 1), bravura());
}

DisplayList notationAndTab(const Song& song) {
    const std::array<StaffSelection, 2> staves{StaffSelection{.view = StaffView::Standard},
                                               StaffSelection{.view = StaffView::Tablature}};
    return layoutSystem(song, staves, bravura());
}

template <typename Item>
std::vector<Item> byRole(const std::vector<Item>& items, Role role) {
    std::vector<Item> found;
    for (const Item& item : items) {
        if (item.role == role) {
            found.push_back(item);
        }
    }
    return found;
}

std::vector<TextItem> texts(const DisplayList& list, Role role) {
    auto found = byRole(list.texts, role);
    std::ranges::stable_sort(found, {}, [](const TextItem& item) { return item.origin.x; });
    return found;
}

std::vector<std::string> contents(const std::vector<TextItem>& items) {
    std::vector<std::string> out;
    for (const TextItem& item : items) {
        out.push_back(item.text);
    }
    return out;
}

// The baseline that centres a fret number on the line of `string`.
double fretBaseline(int string, double staffY = 0.0) {
    return staffY + kLineSpace * (string - 1) + capHeight(kFretSize) / 2;
}

double noteheadCentre(const GlyphItem& head) {
    const auto& box = bravura().metrics(head.glyph).box;
    return head.origin.x + (box.southWest.x + box.northEast.x) / 2;
}

// The ends of a label's words, however it is aligned.
double labelLeft(const TextItem& label) {
    const bool centred = label.align == ghostnote::notation::TextAlign::Centre;
    return label.origin.x - (centred ? textWidth(label) / 2 : 0.0);
}

double labelRight(const TextItem& label) {
    return labelLeft(label) + textWidth(label);
}

} // namespace

TEST_CASE("Tablature layout: a line per string and a TAB clef", "[notation][tab]") {
    const Song song = guitar({{play(1, 0)}});
    const DisplayList list = tab(song);
    const auto staff = byRole(list.lines, Role::StaffLine);
    REQUIRE(staff.size() == 6);
    for (std::size_t i = 0; i < staff.size(); ++i) {
        CHECK_THAT(staff[i].from.y, WithinAbs(kLineSpace * static_cast<double>(i), kEpsilon));
    }
    const auto clefs = byRole(list.glyphs, Role::Clef);
    REQUIRE(clefs.size() == 1);
    CHECK(clefs[0].glyph == Glyph::TabClef6);
    CHECK(byRole(list.glyphs, Role::KeySignature).empty());
    REQUIRE(list.staves.size() == 1);
    CHECK(list.staves[0].view == StaffView::Tablature);
    CHECK(list.staves[0].lines == 6);
    CHECK_THAT(list.staves[0].height, WithinAbs(7.5, kEpsilon));
    // Barlines run from the first string to the last.
    const auto barlines = byRole(list.lines, Role::Barline);
    REQUIRE_FALSE(barlines.empty());
    CHECK_THAT(barlines.front().to.y, WithinAbs(7.5, kEpsilon));

    const Song bass = guitar({{play(1, 0)}}, Tuning::standardBass());
    const DisplayList bassList = tab(bass);
    CHECK(byRole(bassList.lines, Role::StaffLine).size() == 4);
    CHECK(byRole(bassList.glyphs, Role::Clef).front().glyph == Glyph::TabClef4);
}

TEST_CASE("Tablature layout: fret numbers sit on their string lines", "[notation][tab]") {
    const Song song = guitar({{play(1, 3), beatOf({fretted(6, 0), fretted(5, 2)}), play(3, 12)}});
    const DisplayList list = tab(song);
    const auto frets = texts(list, Role::FretNumber);
    REQUIRE(contents(frets) == std::vector<std::string>{"3", "0", "2", "12"});
    CHECK_THAT(frets[0].origin.y, WithinAbs(fretBaseline(1), kEpsilon));
    CHECK_THAT(frets[3].origin.y, WithinAbs(fretBaseline(3), kEpsilon));
    // Both notes of the chord share their x; each number interrupts its line.
    std::vector<double> chordYs{frets[1].origin.y, frets[2].origin.y};
    std::ranges::sort(chordYs);
    CHECK_THAT(frets[1].origin.x, WithinAbs(frets[2].origin.x, kEpsilon));
    CHECK_THAT(chordYs[0], WithinAbs(fretBaseline(5), kEpsilon));
    CHECK_THAT(chordYs[1], WithinAbs(fretBaseline(6), kEpsilon));
    CHECK(std::ranges::all_of(frets, [](const TextItem& item) { return item.knockout; }));
    CHECK(frets[0].origin.x < frets[1].origin.x);
    CHECK(frets[1].origin.x < frets[3].origin.x);
}

TEST_CASE("Tablature layout: notes without a position take the lowest fret", "[notation][tab]") {
    Song song = guitar({{beatOf({Note{.pitch = Pitch::fromMidi(64)}}),    // E4: string 1 open
                         beatOf({Note{.pitch = Pitch::fromMidi(55)}})}}); // G3: string 3 open
    const auto frets = texts(tab(song), Role::FretNumber);
    REQUIRE(contents(frets) == std::vector<std::string>{"0", "0"});
    CHECK_THAT(frets[0].origin.y, WithinAbs(fretBaseline(1), kEpsilon));
    CHECK_THAT(frets[1].origin.y, WithinAbs(fretBaseline(3), kEpsilon));
}

TEST_CASE("Tablature layout: notes without a position take a string their column leaves free",
          "[notation][tab]") {
    // C4 and D4 both have their lowest fret on the B string: D4 goes to the
    // G string, so that the two numbers do not share a place.
    const Note c4{.pitch = Pitch::fromMidi(60)};
    const Note d4{.pitch = Pitch::fromMidi(62)};
    const auto stringOf = [](const TextItem& item) {
        return static_cast<int>(std::lround((item.origin.y - fretBaseline(1)) / kLineSpace)) + 1;
    };
    const auto frets = texts(tab(guitar({{beatOf({c4, d4})}})), Role::FretNumber);
    REQUIRE(frets.size() == 2);
    std::vector<std::pair<int, std::string>> placed{{stringOf(frets[0]), frets[0].text},
                                                    {stringOf(frets[1]), frets[1].text}};
    std::ranges::sort(placed);
    CHECK(placed == std::vector<std::pair<int, std::string>>{{2, "1"}, {3, "7"}});

    // A note of another voice that has its place keeps it: the C4 without
    // one moves off its string.
    Song voices = guitar({{beatOf({c4})}});
    voices.track(0).staff(0).measure(0).voices[1].beats = {play(2, 3)};
    const auto both = texts(tab(voices), Role::FretNumber);
    REQUIRE(both.size() == 2);
    placed = {{stringOf(both[0]), both[0].text}, {stringOf(both[1]), both[1].text}};
    std::ranges::sort(placed);
    CHECK(placed == std::vector<std::pair<int, std::string>>{{2, "3"}, {3, "5"}});
}

TEST_CASE("Tablature layout: notation and tablature line up", "[notation][tab]") {
    const Song song =
        guitar({{play(1, 3), play(2, 1, NoteValue::Eighth), play(2, 3, NoteValue::Eighth), rest(),
                 beatOf({fretted(3, 2), fretted(4, 2)})},
                {play(6, 3, NoteValue::Whole)}});
    const DisplayList list = notationAndTab(song);
    REQUIRE(list.staves.size() == 2);
    const double tabY = list.staves[1].y;
    CHECK(list.staves[0].y == 0.0);
    CHECK(list.staves[1].view == StaffView::Tablature);
    // The tablature is below every mark of the notation staff.
    double notationBottom = 0.0;
    for (const GlyphItem& item : list.glyphs) {
        if (item.origin.y < tabY - 1.0) {
            notationBottom = std::max(notationBottom, item.origin.y);
        }
    }
    CHECK(tabY > notationBottom);
    CHECK(tabY >= 4.0 + 4.0);

    // Each fret number is centred under its notehead.
    auto heads = byRole(list.glyphs, Role::Notehead);
    std::ranges::stable_sort(heads, {}, [](const GlyphItem& item) { return item.origin.x; });
    const auto frets = texts(list, Role::FretNumber);
    REQUIRE(frets.size() == heads.size());
    for (std::size_t i = 0; i < frets.size(); ++i) {
        CHECK_THAT(frets[i].origin.x, WithinAbs(noteheadCentre(heads[i]), 1e-6));
    }
    // Shared barlines, measures and a rest only in the notation.
    std::vector<double> notationBars;
    std::vector<double> tabBars;
    std::size_t joins = 0;
    for (const LineItem& line : byRole(list.lines, Role::Barline)) {
        if (line.from.y < tabY - kEpsilon && line.to.y > tabY + kEpsilon) {
            ++joins; // the line joining the staves at the start of the system
            continue;
        }
        (line.from.y < tabY - kEpsilon ? notationBars : tabBars).push_back(line.from.x);
    }
    CHECK(notationBars == tabBars);
    CHECK(joins == 1);
    CHECK(list.measures.size() == 2);
    for (const GlyphItem& item : byRole(list.glyphs, Role::Rest)) {
        CHECK(item.origin.y < tabY);
    }
    // On its own the tablature shows the rest.
    CHECK(byRole(tab(song).glyphs, Role::Rest).size() == 1);
}

TEST_CASE("Tablature layout: the time signature shows alone, not under a staff",
          "[notation][tab]") {
    Song song = guitar(
        {{play(1, 0), play(1, 0), play(1, 0), play(1, 0)}, {play(1, 0), play(1, 0), play(1, 0)}});
    song.measureHeader(1).timeSignature = TimeSignature(3, 4);
    // Alone, the tablature carries the signature and its change: two digits each.
    CHECK(byRole(tab(song).glyphs, Role::TimeSignature).size() == 4);
    // Under a standard staff the signature is that staff's alone (ADR-0113).
    const DisplayList both = notationAndTab(song);
    REQUIRE(both.staves.size() == 2);
    const auto signs = byRole(both.glyphs, Role::TimeSignature);
    CHECK(signs.size() == 4);
    for (const GlyphItem& sign : signs) {
        CHECK(sign.origin.y < both.staves[1].y);
    }
    // The measures of both staves still start together after the change.
    REQUIRE(both.measures.size() == 2);
}

TEST_CASE("Tablature layout: dead, ghost, tied and harmonic notes", "[notation][tab]") {
    Note dead = fretted(5, 0);
    dead.effects.deadNote = true;
    Note ghost = fretted(4, 5);
    ghost.effects.ghost = true;
    Note tied = fretted(4, 5);
    tied.effects.tiedFromPrevious = true;
    Note harmonic = fretted(3, 12);
    harmonic.effects.harmonic = {.kind = HarmonicKind::Natural, .fretTenths = 120};
    Note node = fretted(2, 3);
    node.effects.harmonic = {.kind = HarmonicKind::Natural, .fretTenths = 32};
    const Song song = guitar(
        {{beatOf({dead}), beatOf({ghost}), beatOf({tied}), beatOf({harmonic})}, {beatOf({node})}});
    const auto frets = texts(tab(song), Role::FretNumber);
    CHECK(contents(frets) == std::vector<std::string>{"X", "(5)", "5", "<12>", "<3.2>"});
    // Parentheses are written smaller, so that they clear the strings
    // beside them (ADR-0150), and so is a note tied on to (ADR-0476).
    REQUIRE(frets.size() == 5);
    CHECK_THAT(frets[0].size, WithinAbs(kFretSize, kEpsilon));
    CHECK_THAT(frets[1].size, WithinAbs(kFretSize * 0.8, kEpsilon));
    CHECK_THAT(frets[2].size, WithinAbs(kFretSize * 0.8, kEpsilon));
    CHECK_THAT(frets[3].size, WithinAbs(kFretSize, kEpsilon));
}

TEST_CASE("Tablature layout: hammer-ons and pull-offs", "[notation][tab]") {
    Note hammer = fretted(2, 7);
    hammer.effects.legatoFromPrevious = true;
    Note pull = fretted(2, 5);
    pull.effects.legatoFromPrevious = true;
    const Song song = guitar({{play(2, 5), beatOf({hammer}), beatOf({pull}), play(2, 5)}});
    const DisplayList list = tab(song);
    const auto arcs = byRole(list.curves, Role::Slur);
    REQUIRE(arcs.size() == 2);
    const auto frets = texts(list, Role::FretNumber);
    REQUIRE(frets.size() == 4);
    // Each arc goes over the numbers it joins, between their centres.
    for (std::size_t i = 0; i < arcs.size(); ++i) {
        const CurveItem& arc = arcs[i];
        CHECK(arc.from.x >= frets[i].origin.x);
        CHECK(arc.to.x <= frets[i + 1].origin.x);
        CHECK(arc.control1.y < arc.from.y);
        CHECK(arc.from.y < kLineSpace - capHeight(kFretSize) / 2);
        CHECK(arc.thickness > arc.endThickness);
    }
    CHECK(contents(texts(list, Role::Slur)) == std::vector<std::string>{"h", "p"});
}

TEST_CASE("Tablature layout: the arcs of a chord keep clear of its numbers", "[notation][tab]") {
    const auto hammered = [](int string, int fret) {
        Note note = fretted(string, fret);
        note.effects.legatoFromPrevious = true;
        return note;
    };
    const Beat open = beatOf({fretted(2, 5), fretted(3, 5), fretted(4, 5)});
    // Joined together they have one arc, over them all, and a letter each.
    const DisplayList all =
        tab(guitar({{open, beatOf({hammered(2, 7), hammered(3, 7), hammered(4, 7)})}}));
    const auto shared = byRole(all.curves, Role::Slur);
    REQUIRE(shared.size() == 1);
    CHECK(shared[0].from.y < kLineSpace - capHeight(kFretSize) / 2);
    CHECK(texts(all, Role::Slur).size() == 3);
    // One of the strings inside: its arc goes between the numbers over it.
    const DisplayList one =
        tab(guitar({{open, beatOf({fretted(2, 5), hammered(3, 7), fretted(4, 5)})}}));
    const auto arcs = byRole(one.curves, Role::Slur);
    REQUIRE(arcs.size() == 1);
    const auto frets = texts(one, Role::FretNumber);
    REQUIRE(frets.size() == 6);
    const double half = textWidth("5", kFretSize) / 2;
    CHECK(arcs[0].from.x >= frets[0].origin.x + half - kEpsilon);
    CHECK(arcs[0].to.x <= frets[3].origin.x - half + kEpsilon);
    // So does a tie's.
    Note held = fretted(3, 5);
    held.effects.tiedFromPrevious = true;
    const DisplayList tied = tab(guitar({{open, beatOf({fretted(2, 7), held, fretted(4, 7)})}}));
    const auto ties = byRole(tied.curves, Role::Tie);
    REQUIRE(ties.size() == 1);
    CHECK(ties[0].from.x >= texts(tied, Role::FretNumber)[0].origin.x + half - kEpsilon);

    // Under a number of the string over it, between the two it joins, it lies
    // low along its own string.
    const DisplayList far = tab(guitar({{play(4, 5), play(3, 5), beatOf({hammered(4, 7)})}}));
    const auto low = byRole(far.curves, Role::Slur);
    REQUIRE(low.size() == 1);
    const double number = 2 * kLineSpace + capHeight(kFretSize) / 2; // the bottom of the 5
    CHECK(low[0].from.y + (low[0].control1.y - low[0].from.y) * 0.75 > number);
}

TEST_CASE("Tablature layout: the prebend of a chord's note rises beside the numbers over it",
          "[notation][tab]") {
    Note bent = fretted(3, 7);
    bent.effects.bend = ghostnote::core::BendCurve(
        {{.position = 0, .cents = 200}, {.position = 100, .cents = 200}});
    const auto rise = [](const DisplayList& list) {
        const auto lines = byRole(list.lines, Role::Bend);
        REQUIRE_FALSE(lines.empty());
        return lines.back().from.x; // the upright one
    };
    const DisplayList alone = tab(guitar({{beatOf({bent})}}));
    CHECK_THAT(rise(alone), WithinAbs(texts(alone, Role::FretNumber)[0].origin.x, kEpsilon));
    const DisplayList chord = tab(guitar({{beatOf({fretted(2, 12), bent})}}));
    CHECK(rise(chord) >
          texts(chord, Role::FretNumber)[0].origin.x + textWidth("12", kFretSize) / 2);
    CHECK(ghostnote::notation::overlaps(std::span(&chord, 1), bravura()).empty());
}

TEST_CASE("Tablature layout: grace notes are small fret numbers before their note",
          "[notation][tab]") {
    // A grace note hammered on to the 7th fret (ADR-0079).
    Note hammer = fretted(3, 7);
    hammer.effects.legatoFromPrevious = true;
    Beat graced = beatOf({hammer});
    graced.graces = {Grace{.duration = Duration(NoteValue::Eighth), .notes = {fretted(3, 5)}}};
    const DisplayList list = tab(guitar({{play(1, 0), graced}}));
    const auto frets = texts(list, Role::FretNumber);
    REQUIRE(contents(frets) == std::vector<std::string>{"0", "5", "7"});
    const double small = kFretSize * 0.65;
    CHECK_THAT(frets[1].size, WithinAbs(small, kEpsilon));
    CHECK_THAT(frets[2].size, WithinAbs(kFretSize, kEpsilon));
    CHECK_THAT(frets[1].origin.y, WithinAbs(kLineSpace * 2 + capHeight(small) / 2, kEpsilon));
    CHECK(frets[1].knockout);
    // The hammer-on's arc joins the grace note to its note, too near for an "h"
    // between them.
    const auto arcs = byRole(list.curves, Role::Slur);
    REQUIRE(arcs.size() == 1);
    CHECK(arcs[0].from.x >= frets[1].origin.x);
    CHECK(arcs[0].to.x <= frets[2].origin.x);
    CHECK(texts(list, Role::Slur).empty());
    CHECK(frets[1].origin.x - frets[0].origin.x > 0.8);
    CHECK(frets[2].origin.x - frets[1].origin.x > 0.6);
    // Room is made for it when the note before leaves too little.
    const auto after = [](const Beat& beat) {
        return texts(tab(guitar({{play(1, 0, NoteValue::ThirtySecond), beat}})), Role::FretNumber)
            .back()
            .origin.x;
    };
    CHECK(after(graced) > after(beatOf({hammer})) + 0.5);
}

TEST_CASE("Tablature layout: slides between, into and out of notes", "[notation][tab]") {
    Note up = fretted(3, 5);
    up.effects.slideOut = SlideOut::Shift;
    Note into = fretted(3, 9);
    into.effects.slideIn = SlideIn::FromBelow;
    Note off = fretted(3, 7);
    off.effects.slideOut = SlideOut::Downwards;
    const Song song = guitar({{beatOf({up}), play(3, 7), beatOf({into}), beatOf({off})}});
    const DisplayList list = tab(song);
    auto slides = byRole(list.curves, Role::Slide);
    std::ranges::stable_sort(slides, {}, [](const CurveItem& item) { return item.from.x; });
    REQUIRE(slides.size() == 3);
    const auto frets = texts(list, Role::FretNumber);
    // 5 to 7: a line climbing between the two numbers.
    CHECK(slides[0].from.x > frets[0].origin.x);
    CHECK(slides[0].to.x < frets[1].origin.x);
    CHECK(slides[0].to.y < slides[0].from.y);
    // Into the 9 from below, ending before it.
    CHECK(slides[1].to.x < frets[2].origin.x);
    CHECK(slides[1].from.x > frets[1].origin.x);
    CHECK(slides[1].to.y < slides[1].from.y);
    // Out of the last note downwards.
    CHECK(slides[2].from.x > frets[3].origin.x);
    CHECK(slides[2].to.y > slides[2].from.y);
    CHECK(slides[2].to.x < list.width);
    // The string stops under each: a blank patch clears it.
    const auto patches = texts(list, Role::Slide);
    REQUIRE(patches.size() == 3);
    for (const TextItem& patch : patches) {
        CHECK(patch.knockout);
        CHECK(patch.text.find_first_not_of(' ') == std::string::npos);
    }
}

TEST_CASE("Tablature layout: bends rise to arrows above the staff", "[notation][tab]") {
    Note full = fretted(2, 8);
    full.effects.bend = BendCurve::bend(200);
    Note half = fretted(3, 7);
    half.effects.bend = BendCurve::bendRelease(100);
    Note pre = fretted(2, 10);
    pre.effects.bend = BendCurve::preBend(300);
    const Song song = guitar({{beatOf({full}), beatOf({half}), beatOf({pre})}});
    const DisplayList list = tab(song);
    const auto labels = texts(list, Role::Bend);
    CHECK(contents(labels) == std::vector<std::string>{"1", "\u00BD", "1\u00BD"});
    const auto arrows = byRole(list.polygons, Role::Bend);
    REQUIRE(arrows.size() == 4); // three up, one release down
    const auto frets = texts(list, Role::FretNumber);
    int up = 0;
    for (const PolygonItem& arrow : arrows) {
        REQUIRE(arrow.points.size() == 4); // notched at its base
        const ghostnote::notation::Point tip = arrow.points[0];
        const bool pointsUp = tip.y < arrow.points[1].y;
        up += pointsUp ? 1 : 0;
        if (pointsUp) {
            CHECK(tip.y < 0.0); // above the first string
        } else {
            CHECK(tip.y > 0.0); // back down towards the string
        }
    }
    CHECK(up == 3);
    // The farther the string is bent, the higher the arrow; with a release its
    // figure goes over the tip, otherwise beside it.
    std::vector<ghostnote::notation::Point> tips;
    for (const PolygonItem& arrow : arrows) {
        if (arrow.points[0].y < arrow.points[1].y) {
            tips.push_back(arrow.points[0]);
        }
    }
    REQUIRE(tips.size() == 3);
    CHECK(tips[1].y > tips[0].y); // half a tone, one, one and a half
    CHECK(tips[0].y > tips[2].y);
    CHECK(labels[0].origin.x > tips[0].x);
    CHECK(labels[0].origin.y > tips[0].y);
    CHECK_THAT(labels[1].origin.x, WithinAbs(tips[1].x, kEpsilon));
    CHECK(labels[1].origin.y < tips[1].y);
    CHECK(labels[2].origin.x > tips[2].x);
    // The prebend rises straight from its number.
    const auto lines = byRole(list.lines, Role::Bend);
    CHECK(
        std::ranges::all_of(lines, [](const LineItem& line) { return line.from.x == line.to.x; }));
    CHECK(std::ranges::count_if(lines, [&](const LineItem& line) {
              return std::abs(line.from.x - frets[2].origin.x) < kEpsilon;
          }) == 1);
    CHECK(byRole(list.curves, Role::Bend).size() == 3); // two bends, one release
}

TEST_CASE("Tablature layout: palm mute and let ring run over their notes", "[notation][tab]") {
    std::vector<Beat> beats;
    for (int i = 0; i < 4; ++i) {
        Note note = fretted(6, 0);
        note.effects.palmMute = i < 3;
        note.effects.letRing = i == 3;
        beats.push_back(beatOf({note}, NoteValue::Quarter));
    }
    Note ring = fretted(1, 0);
    ring.effects.letRing = true;
    const Song song = guitar({beats, {beatOf({ring}, NoteValue::Whole)}});
    const DisplayList list = tab(song);
    auto marks = texts(list, Role::PalmMute);
    std::ranges::copy(texts(list, Role::LetRing), std::back_inserter(marks));
    REQUIRE(contents(marks) == std::vector<std::string>{"P.M.", "let ring"});
    CHECK(marks[0].origin.y < 0.0);
    CHECK(marks[0].face == TextFace::Bold);
    CHECK(marks[1].face == TextFace::Italic);
    const auto frets = texts(list, Role::FretNumber);
    REQUIRE(frets.size() == 5);
    auto runs = byRole(list.lines, Role::PalmMute);
    std::ranges::copy(byRole(list.lines, Role::LetRing), std::back_inserter(runs));
    REQUIRE(runs.size() == 2);
    // The palm mute's bar goes from its first note to its third, before the
    // fourth; "P.M." is before it.
    CHECK(runs[0].from.x < frets[0].origin.x + 1.0);
    CHECK(runs[0].from.x > marks[0].origin.x + textWidth(marks[0]));
    CHECK(runs[0].to.x > frets[2].origin.x);
    CHECK(runs[0].to.x < frets[3].origin.x);
    CHECK(runs[0].dash == 0.0);
    // Let ring's thin line carries over the barline and opens upwards at its
    // end: nothing to take for a palm mute.
    CHECK(runs[1].thickness < runs[0].thickness / 2);
    CHECK(runs[1].to.x > frets[4].origin.x);
    const auto tails = byRole(list.curves, Role::LetRing);
    REQUIRE(tails.size() == 1);
    CHECK_THAT(tails[0].from.x, WithinAbs(runs[1].to.x, kEpsilon));
    CHECK(tails[0].to.y < tails[0].from.y);
    CHECK(list.measures.size() == 2);
}

TEST_CASE("Tablature layout: let ring on every other note is not written over itself",
          "[notation][tab]") {
    std::vector<Beat> beats;
    for (int i = 0; i < 8; ++i) {
        const bool bass = i % 2 == 0;
        Note note = fretted(bass ? 6 : 4, bass ? 3 : 0);
        note.effects.letRing = bass;
        beats.push_back(beatOf({note}, NoteValue::Eighth));
    }
    const DisplayList list = tab(guitar({beats, beats}));
    CHECK(ghostnote::notation::overlaps(std::span(&list, 1), bravura()).empty());
    // Eight runs, and words only where they have room.
    const std::size_t words = texts(list, Role::LetRing).size();
    CHECK(words > 1);
    CHECK(words < 8);
}

TEST_CASE("Tablature layout: a palm mute the next line goes on with reaches the line's end",
          "[notation][tab]") {
    // Palm-muted quarters through the first measure and into the second.
    std::vector<Beat> first;
    for (int i = 0; i < 4; ++i) {
        Note note = fretted(6, 0);
        note.effects.palmMute = true;
        first.push_back(beatOf({note}));
    }
    std::vector<Beat> second = first;
    second[2].notes[0].effects.palmMute = false;
    second[3].notes[0].effects.palmMute = false;
    const Song song = guitar({first, second});
    const StaffSelection selection{.view = StaffView::Tablature};
    // How far the bar's end is from the line's end and from its last number.
    const auto reach = [&](std::size_t from, std::size_t count) {
        const DisplayList list = layoutSystem(song, std::span(&selection, 1), bravura(),
                                              {.firstMeasure = from, .measureCount = count});
        const auto bars = byRole(list.lines, Role::PalmMute);
        REQUIRE(bars.size() == 1);
        CHECK(contents(texts(list, Role::PalmMute)) == std::vector<std::string>{"P.M."});
        return std::pair(list.width - bars[0].to.x, bars[0]);
    };
    // Cut by the end of the line after the first measure: up to that end...
    CHECK(reach(0, 1).first < 0.5);
    // ...and the next line names it again and ends it after its second note.
    CHECK(reach(1, 1).first > 3.0);
    // On one line it is one bar.
    CHECK(reach(0, 2).first > 3.0);
}

TEST_CASE("Tablature layout: vibrato and pick strokes above the staff", "[notation][tab]") {
    Note shaken = fretted(2, 7);
    shaken.effects.vibrato = ghostnote::core::Vibrato::Slight;
    Beat down = play(1, 0);
    down.effects.pickStroke = ghostnote::core::PickStroke::Down;
    Beat up = play(1, 0);
    up.effects.pickStroke = ghostnote::core::PickStroke::Up;
    const Song song = guitar({{beatOf({shaken}, NoteValue::Half), down, up}});
    const DisplayList list = tab(song);
    // The note's string waves from its number until the next (ADR-0476).
    const auto waves = byRole(list.curves, Role::Vibrato);
    REQUIRE(waves.size() >= 2);
    const auto frets = texts(list, Role::FretNumber);
    for (const CurveItem& wave : waves) {
        CHECK_THAT(wave.from.y, WithinAbs(kLineSpace, kEpsilon));
        CHECK(wave.from.x > frets[0].origin.x);
        CHECK(wave.to.x < frets[1].origin.x);
    }
    const auto strokes = byRole(list.glyphs, Role::Stroke);
    REQUIRE(strokes.size() == 2);
    CHECK(strokes[0].glyph == Glyph::StringsDownBow);
    CHECK(strokes[1].glyph == Glyph::StringsUpBow);
    CHECK(strokes[0].origin.y < 0.0);
}

TEST_CASE("Tablature layout: a chord's strum is a line beside its numbers", "[notation][tab]") {
    // ADR-0478: a brush is straight and an arpeggio wavy, both with an
    // arrowhead at the string they end on, from over the highest string of the
    // chord to under the lowest.
    Beat plain = beatOf({fretted(5, 2), fretted(4, 2), fretted(3, 0)});
    Beat down = plain;
    down.effects.strum = ghostnote::core::Strum::Down;
    Beat rolled = plain;
    rolled.effects.strum = ghostnote::core::Strum::Up;
    rolled.effects.strumStyle = ghostnote::core::StrumStyle::Arpeggio;
    const DisplayList list = tab(guitar({{plain, down, rolled, plain}}));
    CHECK(byRole(list.glyphs, Role::Stroke).empty());

    const auto lines = byRole(list.lines, Role::Arpeggio);
    const auto waves = byRole(list.curves, Role::Arpeggio);
    const auto heads = byRole(list.polygons, Role::Arpeggio);
    REQUIRE(lines.size() == 1);
    REQUIRE(waves.size() >= 4);
    REQUIRE(heads.size() == 2);
    // The stroke down goes from the low strings to the high ones: up the page.
    const auto tipOf = [](const PolygonItem& head) {
        return head.points.back();
    };
    CHECK(tipOf(heads[0]).y < 2 * kLineSpace);
    CHECK(tipOf(heads[1]).y > 4 * kLineSpace);
    // Left of the chord's numbers and right of those before it.
    const auto numbers = byRole(list.texts, Role::FretNumber);
    REQUIRE(numbers.size() == 12);
    const auto leftOf = [&](std::size_t first) {
        double left = numbers[first].origin.x;
        for (std::size_t i = first; i < first + 3; ++i) {
            const double width = textWidth(numbers[i].text, numbers[i].size, numbers[i].face);
            left = std::min(left, numbers[i].origin.x - width / 2);
        }
        return left;
    };
    CHECK(tipOf(heads[0]).x < leftOf(3));
    CHECK(tipOf(heads[0]).x > leftOf(0));
    CHECK(tipOf(heads[1]).x < leftOf(6));
    CHECK(tipOf(heads[1]).x > leftOf(3));
}

TEST_CASE("Tablature layout: strums and tremolo picking above the staff", "[notation][tab]") {
    // A single note's strum, as a strumming pattern writes it.
    Beat downStrum = play(3, 0);
    downStrum.effects.strum = ghostnote::core::Strum::Down;
    Beat upStrum = downStrum;
    upStrum.effects.strum = ghostnote::core::Strum::Up;
    upStrum.effects.pickStroke = ghostnote::core::PickStroke::Up;
    Beat fast = play(1, 5);
    fast.effects.tremoloPicking = NoteValue::Sixteenth;
    Beat faster = play(1, 5);
    faster.effects.tremoloPicking = NoteValue::ThirtySecond;
    const Song song = guitar({{downStrum, upStrum, fast, faster}});
    const DisplayList list = tab(song);
    auto marks = byRole(list.glyphs, Role::Stroke);
    std::ranges::copy(byRole(list.glyphs, Role::Technique), std::back_inserter(marks));
    std::ranges::stable_sort(marks, {}, [](const GlyphItem& item) { return item.origin.x; });
    REQUIRE(marks.size() == 5);
    // Arrows the way the pick goes over the strings, as strumming patterns write them.
    CHECK(marks[0].glyph == Glyph::ArrowBlackDown);
    const auto upArrow = std::ranges::find(marks, Glyph::ArrowBlackUp, &GlyphItem::glyph);
    const auto upBow = std::ranges::find(marks, Glyph::StringsUpBow, &GlyphItem::glyph);
    const auto inkLeft = [](const GlyphItem& mark) {
        return mark.origin.x + bravura().metrics(mark.glyph).box.southWest.x * mark.scale;
    };
    const auto inkRight = [](const GlyphItem& mark) {
        return mark.origin.x + bravura().metrics(mark.glyph).box.northEast.x * mark.scale;
    };
    REQUIRE(upArrow != marks.end());
    REQUIRE(upBow != marks.end());
    // A pick stroke and a strum on one beat stand side by side.
    CHECK(inkRight(*upBow) < inkLeft(*upArrow));
    // Tremolo picking: one slash per beam of the repeated notes' value.
    CHECK(marks[3].glyph == Glyph::Tremolo2);
    CHECK(marks[4].glyph == Glyph::Tremolo3);
    // In one lane: the slashes' ink is centred at the same height.
    const auto inkBottom = [](const GlyphItem& mark) {
        return mark.origin.y - bravura().metrics(mark.glyph).box.southWest.y * mark.scale;
    };
    const auto inkTop = [](const GlyphItem& mark) {
        return mark.origin.y - bravura().metrics(mark.glyph).box.northEast.y * mark.scale;
    };
    CHECK_THAT(inkBottom(marks[3]) + inkTop(marks[3]),
               WithinAbs(inkBottom(marks[4]) + inkTop(marks[4]), 1e-9));
    for (const GlyphItem& mark : marks) {
        CHECK(mark.origin.y < 0.0); // above the staff
    }
    // The slashes cross a short upright stem centred on them, as on a note's
    // stem, so that they do not read as dashes (ADR-0190).
    const auto stems = byRole(list.lines, Role::Technique);
    REQUIRE(stems.size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        const GlyphItem& slashes = marks[3 + i];
        const BoundingBox& box = bravura().metrics(slashes.glyph).box;
        const double middle =
            slashes.origin.x + (box.southWest.x + box.northEast.x) * slashes.scale / 2;
        const LineItem& stem = stems[i];
        CHECK_THAT(stem.from.x, WithinAbs(middle, 1e-9));
        CHECK_THAT(stem.to.x, WithinAbs(middle, 1e-9));
        CHECK(stem.from.y > inkBottom(slashes));
        CHECK(stem.to.y < inkTop(slashes));
        CHECK(stem.from.y - stem.to.y >= 2.5 - 1e-9); // long enough to read as a stem
        CHECK(slashes.scale > 0.8);                   // large enough to read as slashes
        // Clear of the strums beside it, whose height it shares.
        CHECK(inkRight(*upArrow) < inkLeft(slashes));
    }
}

TEST_CASE("Tablature layout: standard notation shows ties and articulations", "[notation][tab]") {
    Note held = fretted(1, 0); // E4, written E5: stem down
    held.effects.staccato = true;
    Note tied = fretted(1, 0);
    tied.effects.tiedFromPrevious = true;
    tied.effects.accent = ghostnote::core::Accent::Accent;
    Note low = fretted(6, 3); // G2, written G3: stem up
    low.effects.staccato = true;
    const Song song = guitar({{beatOf({held}, NoteValue::Half), beatOf({tied}), beatOf({low})}});
    const StaffSelection standard{};
    const DisplayList list = layoutSystem(song, std::span(&standard, 1), bravura());
    auto heads = byRole(list.glyphs, Role::Notehead);
    std::ranges::stable_sort(heads, {}, [](const GlyphItem& item) { return item.origin.x; });
    REQUIRE(heads.size() == 3);
    const auto ties = byRole(list.curves, Role::Tie);
    REQUIRE(ties.size() == 1);
    const auto& box = bravura().metrics(heads[0].glyph).box;
    CHECK(ties[0].from.x > heads[0].origin.x + box.northEast.x);
    CHECK(ties[0].to.x < heads[1].origin.x);
    // Stems down: the tie curves above the notes.
    CHECK(ties[0].from.y < heads[0].origin.y);
    CHECK(ties[0].control1.y < ties[0].from.y);
    auto marks = byRole(list.glyphs, Role::Articulation);
    std::ranges::stable_sort(marks, {}, [](const GlyphItem& item) { return item.origin.x; });
    REQUIRE(marks.size() == 3);
    CHECK(marks[0].glyph == Glyph::ArticStaccatoAbove);
    CHECK(marks[0].origin.y < heads[0].origin.y);
    CHECK(marks[1].glyph == Glyph::ArticAccentAbove);
    CHECK(marks[2].glyph == Glyph::ArticStaccatoBelow);
    CHECK(marks[2].origin.y > heads[2].origin.y);
}

TEST_CASE("Tablature layout: tenuto by the notehead, beyond a staccato dot, accents outside",
          "[notation][tab]") {
    // ADR-0088.
    Note held = fretted(1, 0); // written E5: stem down, marks above
    held.effects.tenuto = true;
    held.effects.accent = ghostnote::core::Accent::Accent;
    Note portato = fretted(6, 3); // written G3: stem up, marks below
    portato.effects.staccato = true;
    portato.effects.tenuto = true;
    const Song song =
        guitar({{beatOf({held}, NoteValue::Half), beatOf({portato}), beatOf({fretted(6, 3)})}});
    const StaffSelection standard{};
    const DisplayList list = layoutSystem(song, std::span(&standard, 1), bravura());
    auto heads = byRole(list.glyphs, Role::Notehead);
    std::ranges::stable_sort(heads, {}, [](const GlyphItem& item) { return item.origin.x; });
    REQUIRE(heads.size() == 3);
    const auto marks = byRole(list.glyphs, Role::Articulation);
    REQUIRE(marks.size() == 4);
    const auto find = [&](Glyph glyph) {
        const auto found = std::ranges::find(marks, glyph, &GlyphItem::glyph);
        REQUIRE(found != marks.end());
        return *found;
    };
    const GlyphItem tenuto = find(Glyph::ArticTenutoAbove);
    const GlyphItem accent = find(Glyph::ArticAccentAbove);
    CHECK(tenuto.origin.y < heads[0].origin.y);
    CHECK(accent.origin.y <
          tenuto.origin.y - bravura().metrics(Glyph::ArticTenutoAbove).box.height());
    // Portato: the dot under the notehead, the line under the dot.
    const GlyphItem dot = find(Glyph::ArticStaccatoBelow);
    const GlyphItem line = find(Glyph::ArticTenutoBelow);
    CHECK(dot.origin.y > heads[1].origin.y);
    CHECK(line.origin.y > dot.origin.y);
    CHECK(line.origin.x < heads[2].origin.x);
}

TEST_CASE("Tablature layout: a staccatissimo wedge in the place of a staccato dot",
          "[notation][tab]") {
    // ADR-0094: by the notehead, a tenuto beyond it.
    Note high = fretted(1, 0); // written E5: stem down, marks above
    high.effects.staccatissimo = true;
    high.effects.staccato = true;
    Note low = fretted(6, 3); // written G3: stem up, marks below
    low.effects.staccatissimo = true;
    low.effects.tenuto = true;
    const Song song = guitar({{beatOf({high}, NoteValue::Half), beatOf({low}), beatOf({low})}});
    const StaffSelection standard{};
    const DisplayList list = layoutSystem(song, std::span(&standard, 1), bravura());
    auto heads = byRole(list.glyphs, Role::Notehead);
    std::ranges::stable_sort(heads, {}, [](const GlyphItem& item) { return item.origin.x; });
    REQUIRE(heads.size() == 3);
    const auto marks = byRole(list.glyphs, Role::Articulation);
    REQUIRE(marks.size() == 5);
    const auto all = [&](Glyph glyph) {
        std::vector<GlyphItem> found;
        std::ranges::copy_if(marks, std::back_inserter(found),
                             [glyph](const GlyphItem& item) { return item.glyph == glyph; });
        std::ranges::stable_sort(found, {}, [](const GlyphItem& item) { return item.origin.x; });
        return found;
    };
    // Above the stem-down note, alone: no dot beside it.
    const auto above = all(Glyph::ArticStaccatissimoAbove);
    REQUIRE(above.size() == 1);
    CHECK(above[0].origin.y < heads[0].origin.y);
    CHECK(all(Glyph::ArticStaccatoAbove).empty());
    // Under the stem-up notes, the tenuto line beyond each wedge.
    const auto wedges = all(Glyph::ArticStaccatissimoBelow);
    const auto lines = all(Glyph::ArticTenutoBelow);
    REQUIRE(wedges.size() == 2);
    REQUIRE(lines.size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        CHECK(wedges[i].origin.y > heads[i + 1].origin.y);
        CHECK(lines[i].origin.y > wedges[i].origin.y);
    }
}

TEST_CASE("Standard notation: a breath mark over the staff and a caesura through it",
          "[notation][tab]") {
    // ADR-0095: right of their beats, which make room for them among sixteenths.
    Note note = fretted(3, 2); // A3, written A4
    Beat comma = beatOf({note}, NoteValue::Sixteenth);
    comma.effects.breath = ghostnote::core::Breath::Comma;
    Beat caesura = beatOf({note}, NoteValue::Sixteenth);
    caesura.effects.breath = ghostnote::core::Breath::Caesura;
    const StaffSelection standard{};
    const auto headsOf = [&](const Song& song) {
        const DisplayList list = layoutSystem(song, std::span(&standard, 1), bravura());
        auto heads = byRole(list.glyphs, Role::Notehead);
        std::ranges::stable_sort(heads, {}, [](const GlyphItem& item) { return item.origin.x; });
        return std::pair(list, heads);
    };
    const auto [plain, plainHeads] = headsOf(
        guitar({{beatOf({note}, NoteValue::Sixteenth), beatOf({note}, NoteValue::Sixteenth),
                 beatOf({note}, NoteValue::Sixteenth), beatOf({note}, NoteValue::Sixteenth)}}));
    const auto [marked, heads] = headsOf(guitar({{comma, beatOf({note}, NoteValue::Sixteenth),
                                                  caesura, beatOf({note}, NoteValue::Sixteenth)}}));
    REQUIRE(heads.size() == 4);
    REQUIRE(plainHeads.size() == 4);
    const auto marks = byRole(marked.glyphs, Role::Articulation);
    REQUIRE(marks.size() == 2);
    const auto find = [&](Glyph glyph) {
        const auto found = std::ranges::find(marks, glyph, &GlyphItem::glyph);
        REQUIRE(found != marks.end());
        return *found;
    };
    const GlyphItem breath = find(Glyph::BreathMarkComma);
    const GlyphItem cut = find(Glyph::Caesura);
    const auto& headBox = bravura().metrics(heads[0].glyph).box;
    // Between their beat and the next one.
    CHECK(breath.origin.x > heads[0].origin.x + headBox.northEast.x);
    CHECK(breath.origin.x + bravura().metrics(Glyph::BreathMarkComma).box.northEast.x <
          heads[1].origin.x);
    CHECK(cut.origin.x > heads[2].origin.x + headBox.northEast.x);
    CHECK(cut.origin.x < heads[3].origin.x);
    // The comma over the top line (y 0), the caesura across it.
    CHECK(breath.origin.y - bravura().metrics(Glyph::BreathMarkComma).box.southWest.y < 0.0);
    const auto& cutBox = bravura().metrics(Glyph::Caesura).box;
    CHECK(cut.origin.y - cutBox.northEast.y < 0.0);
    CHECK(cut.origin.y - cutBox.southWest.y > 0.0);
    // The beats after them moved right to make room.
    CHECK(heads[1].origin.x - heads[0].origin.x > plainHeads[1].origin.x - plainHeads[0].origin.x);
}

TEST_CASE("Tablature layout: a palm mute says how much of the palm is on when not all",
          "[notation][tab]") {
    const auto labels = [](const std::vector<int>& percents) {
        std::vector<Beat> beats;
        for (const int percent : percents) {
            Note note = fretted(6, 0);
            note.effects.palmMute = PalmMute::of(percent);
            beats.push_back(beatOf({note}, NoteValue::Quarter));
        }
        return contents(texts(tab(guitar({beats})), Role::PalmMute));
    };
    CHECK(labels({100, 100, 0, 100}) == std::vector<std::string>{"P.M."});
    CHECK(labels({70, 70, 70, 0}) == std::vector<std::string>{"P.M. 70 %"});
    CHECK(labels({100, 67, 33, 0}) == std::vector<std::string>{"P.M. 100\u201333 %"});
    CHECK(labels({50, 0, 100, 100}) == std::vector<std::string>{"P.M. 50 %", "P.M."});
}

TEST_CASE("Tablature layout: techniques go above the notation without tablature",
          "[notation][tab]") {
    Note muted = fretted(6, 0);
    muted.effects.palmMute = true;
    const Song song = guitar({{beatOf({muted}), beatOf({muted})}});
    const StaffSelection standard{};
    const DisplayList alone = layoutSystem(song, std::span(&standard, 1), bravura());
    CHECK(contents(texts(alone, Role::PalmMute)) == std::vector<std::string>{"P.M."});
    // With tablature the mark moves above the tablature, once.
    const DisplayList both = notationAndTab(song);
    const auto marks = texts(both, Role::PalmMute);
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].origin.y > 4.0);
    CHECK(marks[0].origin.y < both.staves[1].y);
}

TEST_CASE("Tablature layout: wah marks are an o and a + over the beat, in notation and tab",
          "[notation][tab]") {
    // ADR-0429: "o" for the pedal open, "+" for it closed, a rest's too.
    Beat open = play(3, 7);
    open.effects.wah = ghostnote::core::Wah::Open;
    Beat closed = play(3, 7);
    closed.effects.wah = ghostnote::core::Wah::Closed;
    Beat pause = rest();
    pause.effects.wah = ghostnote::core::Wah::Open;
    const Song song = guitar({{open, closed, pause, play(3, 9)}});
    const StaffSelection standard{};
    const DisplayList notation = layoutSystem(song, std::span(&standard, 1), bravura());
    CHECK(contents(texts(notation, Role::Technique)) == std::vector<std::string>{"o", "+", "o"});
    // With tablature once, above the notation, as the other techniques are.
    const DisplayList both = notationAndTab(song);
    const auto marks = texts(both, Role::Technique);
    REQUIRE(marks.size() == 3);
    CHECK(marks[0].origin.x < marks[1].origin.x);
    CHECK(marks[1].origin.x < marks[2].origin.x);
    CHECK(marks[0].origin.y < both.staves[1].y);
    const DisplayList tablature = tab(song);
    CHECK(contents(texts(tablature, Role::Technique)) == std::vector<std::string>{"o", "+", "o"});
    // Without a mark there is no lane.
    const DisplayList plain =
        layoutSystem(guitar({{play(3, 7), play(3, 9)}}), std::span(&standard, 1), bravura());
    CHECK(texts(plain, Role::Technique).empty());
}

TEST_CASE("Tablature layout: rhythm under the tablature without notation", "[notation][tab]") {
    constexpr double kBottomLine = 7.5;
    const auto stemsOf = [](const DisplayList& list) {
        auto found = byRole(list.lines, Role::Stem);
        std::ranges::stable_sort(found, {}, [](const LineItem& line) { return line.from.x; });
        return found;
    };
    const auto low = [](const LineItem& line) {
        return std::max(line.from.y, line.to.y);
    };
    const auto high = [](const LineItem& line) {
        return std::min(line.from.y, line.to.y);
    };
    const auto glyphTop = [](const GlyphItem& item) {
        return item.origin.y - bravura().metrics(item.glyph).box.northEast.y;
    };

    SECTION("stems under the fret numbers, beams for eighths, a shorter stem for a half") {
        const Song song = guitar({{play(1, 0), play(2, 1, NoteValue::Eighth),
                                   play(3, 2, NoteValue::Eighth), play(1, 3, NoteValue::Half)}});
        const DisplayList list = tab(song);
        const auto stems = stemsOf(list);
        const auto frets = texts(list, Role::FretNumber);
        REQUIRE(stems.size() == 4);
        REQUIRE(frets.size() == 4);
        for (std::size_t i = 0; i < stems.size(); ++i) {
            CHECK(stems[i].from.x == stems[i].to.x);
            CHECK_THAT(stems[i].from.x, WithinAbs(frets[i].origin.x, kEpsilon));
            CHECK(high(stems[i]) > kBottomLine + 0.5);
            CHECK_THAT(low(stems[i]), WithinAbs(low(stems[0]), kEpsilon));
        }
        CHECK(high(stems[3]) > high(stems[0]) + 0.5);
        CHECK_THAT(high(stems[1]), WithinAbs(high(stems[0]), kEpsilon));
        REQUIRE(list.beams.size() == 1);
        const auto& beam = list.beams[0];
        CHECK(beam.left.y == beam.right.y);
        CHECK_THAT(beam.left.y + beam.thickness / 2, WithinAbs(low(stems[1]), kEpsilon));
        CHECK(beam.left.x <= stems[1].from.x);
        CHECK(beam.right.x >= stems[2].from.x);
        CHECK(byRole(list.glyphs, Role::Flag).empty());
        CHECK(list.bottom >= low(stems[0]) - kEpsilon);
    }
    SECTION("flags, dots, rests and whole notes") {
        const Song song =
            guitar({{play(1, 0, NoteValue::Eighth), rest(NoteValue::Eighth),
                     Beat{.duration = Duration(NoteValue::Quarter, 1), .notes = {fretted(2, 1)}},
                     play(3, 2, NoteValue::Eighth), rest()},
                    {play(6, 3, NoteValue::Whole)}});
        const DisplayList list = tab(song);
        const auto stems = stemsOf(list);
        REQUIRE(stems.size() == 3); // no stem for rests or the whole note
        CHECK(list.beams.empty());
        const auto flags = byRole(list.glyphs, Role::Flag);
        REQUIRE(flags.size() == 2);
        CHECK(flags[0].glyph == Glyph::Flag8thDown);
        CHECK(flags[1].glyph == Glyph::Flag8thDown);
        const auto dots = byRole(list.glyphs, Role::Dot);
        REQUIRE(dots.size() == 1);
        CHECK(dots[0].origin.x > stems[1].from.x);
        CHECK(dots[0].origin.x < stems[2].from.x);
        CHECK(dots[0].origin.y > high(stems[1]));
        CHECK(dots[0].origin.y < low(stems[1]));
        CHECK(byRole(list.glyphs, Role::Rest).size() == 2);
    }
    SECTION("the dot of a flagged note is right of its flag") {
        const DisplayList list = tab(guitar(
            {{Beat{.duration = Duration(NoteValue::Eighth, 1), .notes = {fretted(3, 2)}},
              rest(NoteValue::Sixteenth),
              Beat{.duration = Duration(NoteValue::Sixteenth, 1), .notes = {fretted(3, 4)}},
              rest(NoteValue::ThirtySecond), rest(NoteValue::Eighth), rest(NoteValue::Half)}}));
        const auto flags = byRole(list.glyphs, Role::Flag);
        const auto dots = byRole(list.glyphs, Role::Dot);
        REQUIRE(flags.size() == 2);
        REQUIRE(dots.size() == 2);
        for (std::size_t i = 0; i < flags.size(); ++i) {
            CHECK(dots[i].origin.x + bravura().metrics(dots[i].glyph).box.southWest.x >
                  flags[i].origin.x + bravura().metrics(flags[i].glyph).box.northEast.x);
        }
    }
    SECTION("the rests of another voice are not drawn") {
        Song song = guitar({{play(2, 5, NoteValue::Half), play(2, 7, NoteValue::Half)}});
        auto& lower = song.track(0).staff(0).measure(0).voices[1].beats;
        lower = {play(6, 0, NoteValue::Half), play(6, 0), rest()};
        CHECK(byRole(tab(song).glyphs, Role::Rest).empty());
        // With the rhythm in the lower voice, its own rest and no other.
        auto& upper = song.track(0).staff(0).measure(0).voices[0].beats;
        upper = {rest(NoteValue::Half), rest(NoteValue::Half)};
        lower = {play(6, 0, NoteValue::Half), rest(), play(6, 0)};
        const DisplayList list = tab(song);
        const auto rests = byRole(list.glyphs, Role::Rest);
        REQUIRE(rests.size() == 1);
        CHECK(rests[0].glyph == Glyph::RestQuarter);
    }
    SECTION("sixteenths: a second beam, a beamlet after a dotted eighth") {
        const Song song =
            guitar({{play(1, 0, NoteValue::Sixteenth), play(1, 1, NoteValue::Sixteenth),
                     play(1, 2, NoteValue::Sixteenth), play(1, 3, NoteValue::Sixteenth),
                     Beat{.duration = Duration(NoteValue::Eighth, 1), .notes = {fretted(2, 1)}},
                     play(2, 3, NoteValue::Sixteenth), rest(NoteValue::Half)}});
        const DisplayList list = tab(song);
        const auto stems = stemsOf(list);
        REQUIRE(stems.size() == 6);
        REQUIRE(list.beams.size() == 4);
        auto beams = list.beams;
        std::ranges::sort(beams, {}, [](const auto& beam) { return beam.left.x + beam.left.y; });
        // Secondary beams lie above the primary ones, towards the staff.
        const double primary =
            std::ranges::max(list.beams, {}, [](const auto& b) { return b.left.y; }).left.y;
        const auto secondary = std::ranges::count_if(
            list.beams, [&](const auto& b) { return b.left.y < primary - kEpsilon; });
        CHECK(secondary == 2);
        const auto shortest = std::ranges::min(
            list.beams, {}, [](const auto& beam) { return beam.right.x - beam.left.x; });
        CHECK(shortest.right.x - shortest.left.x < stems[5].from.x - stems[4].from.x);
    }
    SECTION("a triplet: its number under the beam") {
        const ghostnote::core::Tuplet triplet(3, 2);
        const auto eighth = [&](int string, int fret) {
            return Beat{.duration = Duration(NoteValue::Eighth, 0, triplet),
                        .notes = {fretted(string, fret)}};
        };
        const Song song = guitar(
            {{eighth(1, 0), eighth(2, 1), eighth(3, 2), play(1, 3, NoteValue::Half), play(1, 0)}});
        const DisplayList list = tab(song);
        const auto numbers = byRole(list.glyphs, Role::Tuplet);
        REQUIRE(numbers.size() == 1);
        CHECK(numbers[0].glyph == Glyph::Tuplet3);
        REQUIRE(list.beams.size() == 1);
        const double beamBottom = list.beams[0].left.y + list.beams[0].thickness / 2;
        CHECK(glyphTop(numbers[0]) > beamBottom + 0.25);
        CHECK(glyphTop(numbers[0]) < beamBottom + 1.0);
        CHECK(byRole(list.lines, Role::Tuplet).empty());
    }
    SECTION("under standard notation the tablature has no rhythm") {
        const Song song = guitar({{play(1, 0), play(2, 1, NoteValue::Eighth),
                                   play(3, 2, NoteValue::Eighth), play(1, 3, NoteValue::Half)}});
        const DisplayList list = notationAndTab(song);
        REQUIRE(list.staves.size() == 2);
        const double tabY = list.staves[1].y;
        const auto stems = byRole(list.lines, Role::Stem);
        CHECK(stems.size() == 4);
        for (const LineItem& stem : stems) {
            CHECK(std::max(stem.from.y, stem.to.y) < tabY);
        }
        CHECK(list.beams.size() == 1);
    }
}

TEST_CASE("Tablature layout: rejects what it cannot show", "[notation][tab]") {
    Song song = guitar({{play(1, 0)}});
    song.addTrack(Track("Flute", Instrument{.name = "Flute"}, {Staff(Clef::Treble)}));
    const StaffSelection flute{.track = 1, .view = StaffView::Tablature};
    CHECK_THROWS_AS(layoutSystem(song, std::span(&flute, 1), bravura()), std::invalid_argument);
    CHECK_THROWS_AS(layoutSystem(song, {}, bravura()), std::invalid_argument);
    const StaffSelection missing{.track = 7};
    CHECK_THROWS_AS(layoutSystem(song, std::span(&missing, 1), bravura()), std::out_of_range);
}

TEST_CASE("Tablature layout: whole tracks as notation, tablature or both", "[notation][tab]") {
    using ghostnote::notation::selectTracks;
    using ghostnote::notation::TrackView;
    Song song = guitar({{play(1, 0)}});
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano"}, {Staff(Clef::Treble), Staff(Clef::Bass)}));
    const std::array<std::size_t, 2> both{0, 1};

    const auto standard = selectTracks(song, both, TrackView::Standard);
    CHECK(standard == std::vector<StaffSelection>{{.track = 0, .staff = 0},
                                                  {.track = 1, .staff = 0},
                                                  {.track = 1, .staff = 1}});
    // Staves without a tuning stay in standard notation.
    const auto tablature = selectTracks(song, both, TrackView::Tablature);
    CHECK(tablature ==
          std::vector<StaffSelection>{{.track = 0, .staff = 0, .view = StaffView::Tablature},
                                      {.track = 1, .staff = 0},
                                      {.track = 1, .staff = 1}});
    const auto all = selectTracks(song, both, TrackView::Both);
    CHECK(all == std::vector<StaffSelection>{{.track = 0, .staff = 0},
                                             {.track = 0, .staff = 0, .view = StaffView::Tablature},
                                             {.track = 1, .staff = 0},
                                             {.track = 1, .staff = 1}});
    CHECK_NOTHROW(layoutSystem(song, all, bravura()));

    CHECK(ghostnote::notation::hasTablature(song, both));
    const std::array<std::size_t, 1> piano{1};
    CHECK_FALSE(ghostnote::notation::hasTablature(song, piano));
    const std::array<std::size_t, 1> missing{2};
    CHECK_THROWS_AS(selectTracks(song, missing, TrackView::Both), std::out_of_range);
}

TEST_CASE("Tablature layout: each track shown its own way", "[notation][tab]") {
    using ghostnote::notation::selectTracks;
    using ghostnote::notation::TrackView;
    Song song = guitar({{play(1, 0)}});
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano"}, {Staff(Clef::Treble), Staff(Clef::Bass)}));
    song.addTrack(song.track(0));
    const std::array<std::size_t, 3> every{0, 1, 2};

    // The first guitar as tablature, the second as notation; the piano has
    // no tablature, so it shows notation whatever its view.
    const std::array<TrackView, 3> views{TrackView::Tablature, TrackView::Tablature,
                                         TrackView::Standard};
    const auto shown = selectTracks(song, every, views);
    CHECK(shown ==
          std::vector<StaffSelection>{{.track = 0, .staff = 0, .view = StaffView::Tablature},
                                      {.track = 1, .staff = 0},
                                      {.track = 1, .staff = 1},
                                      {.track = 2, .staff = 0}});
    CHECK_NOTHROW(layoutSystem(song, shown, bravura()));

    // The same view for each is the view for all.
    const std::array<TrackView, 3> same{TrackView::Both, TrackView::Both, TrackView::Both};
    CHECK(selectTracks(song, every, same) == selectTracks(song, every, TrackView::Both));

    // In the order the tracks are given, with a view for each.
    const std::array<std::size_t, 2> reversed{2, 0};
    const std::array<TrackView, 2> two{TrackView::Both, TrackView::Standard};
    CHECK(selectTracks(song, reversed, two) ==
          std::vector<StaffSelection>{{.track = 2, .staff = 0},
                                      {.track = 2, .staff = 0, .view = StaffView::Tablature},
                                      {.track = 0, .staff = 0}});
    CHECK_THROWS_AS(selectTracks(song, every, two), std::invalid_argument);
}

TEST_CASE("Tablature layout: whammy bar and bass techniques above the staff", "[notation][tab]") {
    using ghostnote::core::BendForm;
    using ghostnote::core::whammyCurve;
    Beat dip = play(3, 5);
    dip.effects.whammyBar = whammyCurve(BendForm::BendRelease, -300);
    Beat dive = play(3, 7);
    dive.effects.whammyBar = whammyCurve(BendForm::Bend, -200);
    Beat slap = play(4, 3);
    slap.effects.bassTechnique = ghostnote::core::BassTechnique::Slap;
    Beat pull = play(1, 5);
    pull.effects.whammyBar = whammyCurve(BendForm::PreBend, 100);
    pull.effects.bassTechnique = ghostnote::core::BassTechnique::Pop;
    const Song song = guitar({{dip, dive, slap, pull}});
    const DisplayList list = tab(song);

    // "w/bar" starts each run of whammy-bar beats from its first curve; every
    // beat says how far the bar goes, in steps from the written pitch.
    const auto labels = texts(list, Role::Whammy);
    CHECK(contents(labels) ==
          std::vector<std::string>{"w/bar", "1\u00BD", "1", "w/bar", "+\u00BD"});
    const auto frets = texts(list, Role::FretNumber);
    REQUIRE(frets.size() == 4);
    REQUIRE(labels.size() == 5);
    // Five labels over four quarters: they move back to end with the line.
    CHECK(labels[0].origin.x <= frets[0].origin.x + kEpsilon);
    for (std::size_t i = 0; i < labels.size(); ++i) {
        CHECK(labels[i].origin.y < 0.0); // above the staff
        if (i > 0) {                     // clear of the label before
            CHECK(labelLeft(labels[i]) >= labelRight(labels[i - 1]));
        }
    }

    // The curve, drawn after its beat's number: the dip goes down and comes
    // back, the dive goes down and holds, and the pre-pull rises from the
    // written pitch before the attack, then holds.
    auto lines = byRole(list.lines, Role::Whammy);
    std::ranges::stable_sort(lines, {}, [](const LineItem& line) { return line.from.x; });
    REQUIRE(lines.size() == 7); // three, two, then a rise and a hold
    for (const LineItem& line : lines) {
        CHECK(line.from.y < 0.0);
        CHECK(line.to.y < 0.0);
        CHECK(line.from.y > labels[1].origin.y); // under the figures
    }
    CHECK(lines[0].to.y > lines[0].from.y);                          // the dip goes down,
    CHECK_THAT(lines[1].to.y, WithinAbs(lines[1].from.y, kEpsilon)); // holds,
    CHECK(lines[2].to.y < lines[2].from.y);                          // and comes back
    CHECK_THAT(lines[2].to.y, WithinAbs(lines[0].from.y, kEpsilon));
    CHECK(lines[3].from.x > frets[1].origin.x - kEpsilon);
    CHECK(lines[3].to.y > lines[3].from.y);
    CHECK_THAT(lines[5].from.x, WithinAbs(lines[5].to.x, kEpsilon)); // the rise is upright
    CHECK(lines[5].to.y < lines[5].from.y);

    // Slap and pop are lettered over their beats.
    const auto techniques = texts(list, Role::Technique);
    REQUIRE(contents(techniques) == std::vector<std::string>{"S", "P"});
    CHECK_THAT(techniques[0].origin.x, WithinAbs(frets[2].origin.x, kEpsilon));
    CHECK(techniques[0].origin.y < 0.0);
}

TEST_CASE("Tablature layout: whammy-bar depths stand over the curve, clear of each other",
          "[notation][tab]") {
    using ghostnote::core::BendForm;
    using ghostnote::core::whammyCurve;
    constexpr double kLabelGap = 0.2;
    const auto sortedLabels = [](const DisplayList& list) {
        auto labels = texts(list, Role::Whammy);
        std::ranges::stable_sort(labels, {}, [](const TextItem& item) { return item.origin.x; });
        for (std::size_t i = 1; i < labels.size(); ++i) {
            CHECK(labelLeft(labels[i]) >= labelRight(labels[i - 1]) + kLabelGap - kEpsilon);
        }
        return labels;
    };

    // A dip's depth is centred over its curve.
    Beat dive = play(3, 7, NoteValue::Whole);
    dive.effects.whammyBar = whammyCurve(BendForm::Bend, -200);
    Beat dip = play(3, 7, NoteValue::Whole);
    dip.effects.whammyBar = whammyCurve(BendForm::BendRelease, -100);
    const DisplayList roomy = tab(guitar({{dive}, {dip}}));
    const auto labels = sortedLabels(roomy);
    REQUIRE(contents(labels) == std::vector<std::string>{"w/bar", "1", "\u00BD"});
    const auto frets = texts(roomy, Role::FretNumber);
    REQUIRE(frets.size() == 2);
    auto lines = byRole(roomy.lines, Role::Whammy);
    std::ranges::stable_sort(lines, {}, [](const LineItem& line) { return line.from.x; });
    const auto descent = std::ranges::find_if(lines, [&](const LineItem& line) {
        return line.from.x > frets[1].origin.x - kEpsilon && line.to.y > line.from.y;
    });
    REQUIRE(descent != lines.end());
    CHECK_THAT(labels[2].origin.x, WithinAbs((descent->from.x + lines.back().to.x) / 2, kEpsilon));

    // Crowded sixteenths: a depth that only repeats the one before is left
    // out where it has no room; a new depth is always written.
    std::vector<Beat> quick;
    for (int i = 0; i < 8; ++i) {
        Beat beat = play(2, 5, NoteValue::Sixteenth);
        beat.effects.whammyBar = whammyCurve(BendForm::BendRelease, i == 5 ? -200 : -50);
        quick.push_back(beat);
    }
    quick.push_back(rest(NoteValue::Half));
    const auto crowded = contents(sortedLabels(tab(guitar({quick}))));
    CHECK(std::ranges::count(crowded, std::string("w/bar")) == 1);
    CHECK(std::ranges::count(crowded, std::string("1")) == 1);
    CHECK(std::ranges::count(crowded, std::string("\u00BC")) >= 1);
    CHECK(crowded.size() <= 9);

    // On the last beat of a line, the labels and "P.M." end with the line
    // (ADR-0176).
    Beat last = play(2, 5, NoteValue::Sixteenth);
    last.effects.whammyBar = whammyCurve(BendForm::BendRelease, -300);
    last.notes[0].effects.palmMute = true;
    const DisplayList atEnd =
        tab(guitar({{rest(NoteValue::Half), rest(NoteValue::Quarter), rest(NoteValue::Eighth),
                     rest(NoteValue::Sixteenth), last}}));
    double lineEnd = 0.0; // the outer edge of the final barline
    for (const LineItem& barline : byRole(atEnd.lines, Role::Barline)) {
        lineEnd = std::max(lineEnd, barline.from.x + barline.thickness / 2);
    }
    REQUIRE(lineEnd > 0.0);
    const auto ending = sortedLabels(atEnd);
    REQUIRE(contents(ending) == std::vector<std::string>{"w/bar", "1\u00BD"});
    auto words = ending;
    words.push_back(texts(atEnd, Role::PalmMute).at(0));
    for (const TextItem& word : words) {
        CHECK(labelRight(word) <= lineEnd + kEpsilon);
    }
}
