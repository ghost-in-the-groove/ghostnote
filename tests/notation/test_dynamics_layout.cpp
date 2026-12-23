// SPDX-License-Identifier: AGPL-3.0-or-later
// Dynamics marks and hairpins under the staff (ADR-0044, ADR-0078).
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::FretPosition;
using ghostnote::core::Instrument;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::Anchor;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutStaff;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::LineItem;
using ghostnote::notation::Role;
using ghostnote::notation::StaffBox;
using ghostnote::notation::StaffLayoutOptions;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;

namespace {

constexpr double kEpsilon = 1e-6;

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

Note pitched(std::string_view text, Dynamic dynamic) {
    Note note{.pitch = *Pitch::parse(text)};
    note.effects.dynamic = dynamic;
    return note;
}

// A note (B4 unless said otherwise) played at `dynamic`.
Beat play(Dynamic dynamic, NoteValue value = NoteValue::Quarter, std::string_view text = "B4") {
    return Beat{.duration = Duration(value), .notes = {pitched(text, dynamic)}};
}

Beat rest(NoteValue value = NoteValue::Quarter) {
    return Beat{.duration = Duration(value)};
}

// One treble staff; measures[m] holds the beats of the first voice of measure m.
Song songOf(const std::vector<std::vector<Beat>>& measures) {
    Song song;
    song.appendMeasures(measures.size());
    song.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
    for (std::size_t m = 0; m < measures.size(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = measures[m];
    }
    return song;
}

// A guitar note at `fret` on `string`, played at `dynamic`.
Beat fretted(int string, int fret, Dynamic dynamic) {
    Note note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(string, fret)),
              .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                       .fret = static_cast<std::int8_t>(fret)}};
    note.effects.dynamic = dynamic;
    return Beat{.duration = Duration(NoteValue::Quarter), .notes = {note}};
}

Song guitar(const std::vector<Beat>& beats) {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track("Guitar",
                        Instrument{.name = "Guitar", .midiProgram = 25, .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    song.track(0).staff(0).measure(0).voices[0].beats = beats;
    return song;
}

DisplayList layout(const Song& song, const StaffLayoutOptions& options = {}) {
    return layoutStaff(song, 0, 0, bravura(), options);
}

std::vector<GlyphItem> glyphs(const DisplayList& list, Role role) {
    std::vector<GlyphItem> found;
    std::ranges::copy_if(list.glyphs, std::back_inserter(found),
                         [role](const GlyphItem& item) { return item.role == role; });
    std::ranges::stable_sort(found, {}, [](const GlyphItem& item) { return item.origin.x; });
    return found;
}

std::vector<Glyph> kinds(const std::vector<GlyphItem>& items) {
    std::vector<Glyph> out;
    for (const GlyphItem& item : items) {
        out.push_back(item.glyph);
    }
    return out;
}

double left(const GlyphItem& item) {
    return item.origin.x + bravura().metrics(item.glyph).box.southWest.x;
}

double right(const GlyphItem& item) {
    return item.origin.x + bravura().metrics(item.glyph).box.northEast.x;
}

double top(const GlyphItem& item) {
    return item.origin.y - bravura().metrics(item.glyph).box.northEast.y;
}

double bottom(const GlyphItem& item) {
    return item.origin.y - bravura().metrics(item.glyph).box.southWest.y;
}

// Where the eye takes a dynamic's middle to be.
double opticalCentre(const GlyphItem& item) {
    const auto anchor = bravura().metrics(item.glyph).anchor(Anchor::OpticalCenter);
    REQUIRE(anchor.has_value());
    return item.origin.x + anchor->x;
}

double centre(const GlyphItem& item) {
    return (left(item) + right(item)) / 2;
}

} // namespace

TEST_CASE("Dynamics: a mark where the loudness changes, none for mf at the start",
          "[notation][layout][dynamics]") {
    const DisplayList list =
        layout(songOf({{play(Dynamic::MF), play(Dynamic::F), play(Dynamic::F), play(Dynamic::P)}}));
    const auto marks = glyphs(list, Role::Dynamic);
    REQUIRE(marks.size() == 2);
    CHECK(kinds(marks) == std::vector{Glyph::DynamicForte, Glyph::DynamicPiano});

    // Centred by eye under the notes where the loudness changes.
    const auto heads = glyphs(list, Role::Notehead);
    REQUIRE(heads.size() == 4);
    CHECK_THAT(opticalCentre(marks[0]), WithinAbs(centre(heads[1]), kEpsilon));
    CHECK_THAT(opticalCentre(marks[1]), WithinAbs(centre(heads[3]), kEpsilon));

    // On one baseline under the staff, clear of its bottom line.
    CHECK_THAT(marks[0].origin.y, WithinAbs(marks[1].origin.y, kEpsilon));
    for (const GlyphItem& mark : marks) {
        CHECK(top(mark) > 4.5);
        CHECK(mark.measure == 0);
    }
    CHECK(list.bottom >= bottom(marks[0]) - kEpsilon);

    // Every note at mf: nothing to say.
    const DisplayList plain = layout(songOf({{play(Dynamic::MF), play(Dynamic::MF)}}));
    CHECK(glyphs(plain, Role::Dynamic).empty());
}

TEST_CASE("Dynamics: every dynamic has its mark, and marks never overlap",
          "[notation][layout][dynamics]") {
    const DisplayList list = layout(songOf({
        {play(Dynamic::PPP), play(Dynamic::PP), play(Dynamic::P), play(Dynamic::MP)},
        {play(Dynamic::MF), play(Dynamic::F), play(Dynamic::FF), play(Dynamic::FFF)},
    }));
    const auto marks = glyphs(list, Role::Dynamic);
    CHECK(kinds(marks) == std::vector{Glyph::DynamicPPP, Glyph::DynamicPP, Glyph::DynamicPiano,
                                      Glyph::DynamicMP, Glyph::DynamicMF, Glyph::DynamicForte,
                                      Glyph::DynamicFF, Glyph::DynamicFFF});
    for (std::size_t i = 1; i < marks.size(); ++i) {
        CHECK(left(marks[i]) > right(marks[i - 1]));
    }
    // The first sits under its note; the others give way when they must.
    const auto heads = glyphs(list, Role::Notehead);
    REQUIRE(heads.size() == 8);
    CHECK_THAT(opticalCentre(marks[0]), WithinAbs(centre(heads[0]), kEpsilon));
    CHECK(right(marks.back()) <= list.width + kEpsilon);

    // Far too many for the room under their notes: they stay on the line.
    const DisplayList crowded = layout(songOf({
        {play(Dynamic::PPP, NoteValue::Eighth), play(Dynamic::FFF, NoteValue::Eighth),
         play(Dynamic::PPP, NoteValue::Eighth), play(Dynamic::FFF, NoteValue::Eighth),
         play(Dynamic::PPP, NoteValue::Eighth), play(Dynamic::FFF, NoteValue::Eighth),
         play(Dynamic::PPP, NoteValue::Eighth), play(Dynamic::FFF, NoteValue::Eighth)},
    }));
    const auto many = glyphs(crowded, Role::Dynamic);
    REQUIRE(many.size() == 8);
    for (const GlyphItem& mark : many) {
        CHECK(left(mark) >= -kEpsilon);
        CHECK(right(mark) <= crowded.width + kEpsilon);
    }
}

TEST_CASE("Dynamics: rests and tied notes keep the dynamic; a chord takes its loudest note",
          "[notation][layout][dynamics]") {
    Beat tied = play(Dynamic::FF);
    tied.notes[0].effects.tiedFromPrevious = true;
    Beat chord{.duration = Duration(NoteValue::Quarter),
               .notes = {pitched("G4", Dynamic::P), pitched("D5", Dynamic::F)}};
    const DisplayList list = layout(songOf({
        {play(Dynamic::P), rest(), play(Dynamic::P), tied},
        {chord, play(Dynamic::F), rest(NoteValue::Half)},
    }));
    const auto marks = glyphs(list, Role::Dynamic);
    REQUIRE(marks.size() == 2);
    CHECK(kinds(marks) == std::vector{Glyph::DynamicPiano, Glyph::DynamicForte});
    CHECK(marks[0].measure == 0);
    CHECK(marks[1].measure == 1);
}

TEST_CASE("Dynamics: a line starts with the dynamic in force", "[notation][layout][dynamics]") {
    const Song song = songOf({
        {play(Dynamic::P), play(Dynamic::P), play(Dynamic::P), play(Dynamic::P)},
        {rest(NoteValue::Whole)},
        {play(Dynamic::P), play(Dynamic::P), play(Dynamic::F), play(Dynamic::F)},
    });
    // From the third measure: p was in force, so only the f is marked.
    const auto marks = glyphs(layout(song, {.firstMeasure = 2}), Role::Dynamic);
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].glyph == Glyph::DynamicForte);
    CHECK(marks[0].measure == 2);
    // The whole song marks the p once.
    CHECK(kinds(glyphs(layout(song), Role::Dynamic)) ==
          std::vector{Glyph::DynamicPiano, Glyph::DynamicForte});
}

TEST_CASE("Dynamics: clear of the ink under the staff", "[notation][layout][dynamics]") {
    // Low notes with ledger lines and stems below the staff.
    const DisplayList list = layout(songOf({{play(Dynamic::F, NoteValue::Quarter, "E3"),
                                             play(Dynamic::P, NoteValue::Quarter, "C3")}}));
    const auto marks = glyphs(list, Role::Dynamic);
    REQUIRE(marks.size() == 2);
    double ink = 0.0;
    for (const GlyphItem& head : glyphs(list, Role::Notehead)) {
        ink = std::max(ink, bottom(head));
    }
    for (const auto& line : list.lines) {
        if (line.role != Role::StaffLine) {
            ink = std::max({ink, line.from.y, line.to.y});
        }
    }
    for (const GlyphItem& mark : marks) {
        CHECK(top(mark) > ink);
    }
}

TEST_CASE("Dynamics: under the standard notation, or under tablature shown alone",
          "[notation][layout][dynamics]") {
    const Song song = guitar({fretted(1, 0, Dynamic::P), fretted(1, 3, Dynamic::F)});
    const auto staffOf = [](const DisplayList& list, StaffView view) {
        const auto found = std::ranges::find(list.staves, view, &StaffBox::view);
        REQUIRE(found != list.staves.end());
        return *found;
    };

    const std::array<StaffSelection, 2> both{StaffSelection{.view = StaffView::Standard},
                                             StaffSelection{.view = StaffView::Tablature}};
    const DisplayList score = layoutSystem(song, both, bravura());
    const auto scoreMarks = glyphs(score, Role::Dynamic);
    REQUIRE(scoreMarks.size() == 2);
    const StaffBox standard = staffOf(score, StaffView::Standard);
    const StaffBox tablature = staffOf(score, StaffView::Tablature);
    for (const GlyphItem& mark : scoreMarks) {
        CHECK(top(mark) > standard.y + standard.height);
        CHECK(bottom(mark) < tablature.y);
    }

    const StaffSelection alone{.view = StaffView::Tablature};
    const DisplayList tab = layoutSystem(song, std::span(&alone, 1), bravura());
    const auto tabMarks = glyphs(tab, Role::Dynamic);
    REQUIRE(tabMarks.size() == 2);
    // Under the rhythm written below the tablature.
    double stems = 0.0;
    for (const auto& line : tab.lines) {
        if (line.role == Role::Stem) {
            stems = std::max({stems, line.from.y, line.to.y});
        }
    }
    const StaffBox strings = staffOf(tab, StaffView::Tablature);
    CHECK(stems > strings.y + strings.height);
    for (const GlyphItem& mark : tabMarks) {
        CHECK(top(mark) > stems);
    }
}

// ---- Hairpins (ADR-0078) ----------------------------------------------------------

namespace {

Beat under(Beat beat, ghostnote::core::Hairpin hairpin) {
    beat.effects.hairpin = hairpin;
    return beat;
}

std::vector<LineItem> wedgeLines(const DisplayList& list) {
    std::vector<LineItem> found;
    std::ranges::copy_if(list.lines, std::back_inserter(found),
                         [](const LineItem& item) { return item.role == Role::Hairpin; });
    // Upper line first.
    std::ranges::stable_sort(found, {},
                             [](const LineItem& item) { return item.from.y + item.to.y; });
    return found;
}

// How far apart the two lines of a wedge are at its left and right ends.
std::pair<double, double> openings(const std::vector<LineItem>& lines) {
    REQUIRE(lines.size() == 2);
    return {lines[1].from.y - lines[0].from.y, lines[1].to.y - lines[0].to.y};
}

} // namespace

TEST_CASE("Hairpins: a wedge under the notes it covers, clear of the dynamics",
          "[notation][layout][dynamics]") {
    using ghostnote::core::Hairpin;
    // p C <D E | F f: a crescendo over the middle two beats, up to the forte.
    const DisplayList list =
        layout(songOf({{play(Dynamic::P), under(play(Dynamic::P), Hairpin::Crescendo),
                        under(play(Dynamic::P), Hairpin::Crescendo), play(Dynamic::F)}}));
    const std::vector<LineItem> lines = wedgeLines(list);
    REQUIRE(lines.size() == 2);
    const auto [start, end] = openings(lines);
    CHECK_THAT(start, WithinAbs(0.0, kEpsilon)); // closed at the left...
    CHECK_THAT(end, WithinAbs(1.0, kEpsilon));   // ...open by a space at the right
    for (const LineItem& line : lines) {
        CHECK(line.measure == 0);
        CHECK(line.thickness == bravura().defaults().hairpinThickness);
    }

    const auto marks = glyphs(list, Role::Dynamic);
    REQUIRE(marks.size() == 2);
    const auto heads = glyphs(list, Role::Notehead);
    REQUIRE(heads.size() == 4);
    // From the second note's column to before the forte, on the marks' middle.
    CHECK_THAT(lines[0].from.x, WithinAbs(heads[1].origin.x, kEpsilon));
    CHECK(lines[0].to.x <= left(marks[1]) - 0.4 + kEpsilon);
    CHECK(lines[0].to.x > heads[2].origin.x);
    const double middle = (lines[0].from.y + lines[1].from.y) / 2;
    CHECK(middle > top(marks[0]));
    CHECK(middle < bottom(marks[0]));
    CHECK(lines[0].to.y > 4.0); // under the staff
}

TEST_CASE("Hairpins: a diminuendo closes, and a wedge runs over a barline",
          "[notation][layout][dynamics]") {
    using ghostnote::core::Hairpin;
    const Hairpin dim = Hairpin::Diminuendo;
    // f C >D E F | G> A2.: one wedge from D to A.
    const Song song = songOf({{play(Dynamic::F), under(play(Dynamic::F), dim),
                               under(play(Dynamic::F), dim), under(play(Dynamic::F), dim)},
                              {under(play(Dynamic::F), dim), play(Dynamic::F, NoteValue::Half)}});
    const DisplayList list = layout(song);
    const std::vector<LineItem> lines = wedgeLines(list);
    REQUIRE(lines.size() == 2);
    const auto [start, end] = openings(lines);
    CHECK_THAT(start, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(end, WithinAbs(0.0, kEpsilon));
    const auto heads = glyphs(list, Role::Notehead);
    REQUIRE(heads.size() == 6);
    CHECK_THAT(lines[0].from.x, WithinAbs(heads[1].origin.x, kEpsilon));
    CHECK(lines[0].to.x < heads[5].origin.x);
    CHECK(lines[0].to.x > heads[4].origin.x);
}

TEST_CASE("Hairpins: a wedge cut by the end of a line stays partly open",
          "[notation][layout][dynamics]") {
    using ghostnote::core::Hairpin;
    const Hairpin cresc = Hairpin::Crescendo;
    const Song song = songOf(
        {{play(Dynamic::P), under(play(Dynamic::P), cresc), under(play(Dynamic::P), cresc),
          under(play(Dynamic::P), cresc)},
         {under(play(Dynamic::P), cresc), play(Dynamic::F, NoteValue::Half), play(Dynamic::F)}});
    // The first line ends half open; the second starts half open and opens.
    const auto first = openings(wedgeLines(layout(song, {.firstMeasure = 0, .measureCount = 1})));
    CHECK_THAT(first.first, WithinAbs(0.0, kEpsilon));
    CHECK_THAT(first.second, WithinAbs(0.5, kEpsilon));
    const auto second = openings(wedgeLines(layout(song, {.firstMeasure = 1})));
    CHECK_THAT(second.first, WithinAbs(0.5, kEpsilon));
    CHECK_THAT(second.second, WithinAbs(1.0, kEpsilon));
    // Laid out whole, one wedge.
    CHECK(wedgeLines(layout(song)).size() == 2);
}

TEST_CASE("Hairpins: under tablature shown alone, and none for a song without them",
          "[notation][layout][dynamics]") {
    using ghostnote::core::Hairpin;
    Song song = guitar({fretted(1, 0, Dynamic::P), fretted(1, 2, Dynamic::P),
                        fretted(1, 3, Dynamic::P), fretted(1, 5, Dynamic::F)});
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats[1].effects.hairpin = Hairpin::Crescendo;
    beats[2].effects.hairpin = Hairpin::Crescendo;
    const StaffSelection tablature{.view = StaffView::Tablature};
    CHECK(wedgeLines(layoutSystem(song, std::span(&tablature, 1), bravura())).size() == 2);
    const std::array<StaffSelection, 2> both{StaffSelection{.view = StaffView::Standard},
                                             StaffSelection{.view = StaffView::Tablature}};
    // Under the standard notation only.
    CHECK(wedgeLines(layoutSystem(song, both, bravura())).size() == 2);

    beats[1].effects.hairpin = Hairpin::None;
    beats[2].effects.hairpin = Hairpin::None;
    CHECK(wedgeLines(layout(song)).empty());
}

TEST_CASE("notation.hairpins: one over a single short note stands between its dynamics",
          "[notation][layout][dynamics]") {
    using ghostnote::core::Hairpin;
    for (const NoteValue value : {NoteValue::Eighth, NoteValue::Sixteenth}) {
        CAPTURE(static_cast<int>(value));
        const DisplayList list =
            layout(songOf({{under(play(Dynamic::P, value), Hairpin::Crescendo),
                            play(Dynamic::F, value), play(Dynamic::F, NoteValue::Half)}}));
        const auto marks = glyphs(list, Role::Dynamic);
        const auto lines = wedgeLines(list);
        REQUIRE(marks.size() == 2);
        REQUIRE(lines.size() == 2);
        CHECK(lines[0].from.x >= right(marks[0]) + 0.4 - kEpsilon);
        CHECK(lines[0].to.x <= left(marks[1]) - 0.4 + kEpsilon);
        CHECK(lines[0].to.x - lines[0].from.x >= 1.0 - kEpsilon);
    }
}
