// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a laid-out page holds layout adjustments (ADR-0152): the marks an
// editor shows over it, from the page's boxes and the song.
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/layout_marks.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "../common/bravura.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Break;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::FretPosition;
using ghostnote::core::Instrument;
using ghostnote::core::LayoutScope;
using ghostnote::core::MeasureLayout;
using ghostnote::core::MeasureLayouts;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::DisplayList;
using ghostnote::notation::LayoutMark;
using ghostnote::notation::LayoutMarkKind;
using ghostnote::notation::layoutMarks;
using ghostnote::notation::layoutPages;
using ghostnote::notation::markKindName;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::SystemBox;
using ghostnote::test::bravura;

namespace {

Beat sing(const char* pitch) {
    return Beat{.duration = Duration(NoteValue::Quarter),
                .notes = {Note{.pitch = *Pitch::parse(pitch)}}};
}

// `count` measures of two voices of four quarter notes each, one staff each.
Song duet(std::size_t count) {
    Song song;
    song.appendMeasures(count);
    song.addTrack(Track("Upper", Instrument{.name = "Upper"}, {Staff(Clef::Treble)}));
    song.addTrack(Track("Lower", Instrument{.name = "Lower"}, {Staff(Clef::Bass)}));
    for (std::size_t m = 0; m < count; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {sing("C5"), sing("D5"), sing("E5"),
                                                             sing("F5")};
        song.track(1).staff(0).measure(m).voices[0].beats = {sing("C3"), sing("D3"), sing("E3"),
                                                             sing("F3")};
    }
    return song;
}

const std::array<StaffSelection, 2> kBoth{StaffSelection{.track = 0}, StaffSelection{.track = 1}};
const std::array<StaffSelection, 1> kUpper{StaffSelection{.track = 0}};

void store(Song& song, LayoutScope scope, std::size_t measure, MeasureLayout layout) {
    const MeasureLayouts& stored = song.measureLayouts(scope);
    std::vector<MeasureLayout> layouts =
        stored ? *stored : std::vector<MeasureLayout>(song.measureCount());
    layouts[measure] = layout;
    song.setMeasureLayouts(scope, MeasureLayouts(std::move(layouts)));
}

const SystemBox& systemOf(const DisplayList& page, std::size_t measure) {
    const auto found = std::ranges::find_if(page.systems, [&](const SystemBox& system) {
        return measure >= system.firstMeasure &&
               measure < system.firstMeasure + system.measureCount;
    });
    REQUIRE(found != page.systems.end());
    return *found;
}

} // namespace

TEST_CASE("Layout marks: a song without adjustments has no marks", "[notation][marks]") {
    const Song song = duet(8);
    const std::vector<DisplayList> pages = layoutPages(song, kBoth, bravura());
    REQUIRE_FALSE(pages.empty());
    CHECK(layoutMarks(pages.front(), song, kBoth).empty());
}

TEST_CASE("Layout marks: room stands at its column, read as the layout reads it",
          "[notation][marks]") {
    Song song = duet(8);
    // Measure 2's third beat: room on both staves, the larger wins; its
    // second beat: less room on the lower staff only.
    song.track(0).staff(0).measure(2).voices[0].beats[2].room = 4;
    song.track(1).staff(0).measure(2).voices[0].beats[2].room = 8;
    song.track(1).staff(0).measure(2).voices[0].beats[1].room = -2;
    const std::vector<DisplayList> pages = layoutPages(song, kBoth, bravura());
    const DisplayList& page = pages.front();
    const std::vector<LayoutMark> marks = layoutMarks(page, song, kBoth);
    REQUIRE(marks.size() == 2);
    const auto columnX = [&](Fraction start) {
        const auto found = std::ranges::find_if(page.columns, [&](const auto& column) {
            return column.measure == 2 && column.start == start;
        });
        REQUIRE(found != page.columns.end());
        return found->x;
    };
    const SystemBox& system = systemOf(page, 2);
    CHECK(marks[0] == LayoutMark{.kind = LayoutMarkKind::Room,
                                 .measure = 2,
                                 .x = columnX(Fraction(1, 4)),
                                 .y = system.top,
                                 .value = -2});
    CHECK(marks[1] == LayoutMark{.kind = LayoutMarkKind::Room,
                                 .measure = 2,
                                 .x = columnX(Fraction(1, 2)),
                                 .y = system.top,
                                 .value = 8});
    CHECK(system.top <= system.y);

    // With the upper staff alone, the lower staff's room is not shown.
    const std::vector<DisplayList> upper = layoutPages(song, kUpper, bravura());
    const std::vector<LayoutMark> alone = layoutMarks(upper.front(), song, kUpper);
    REQUIRE(alone.size() == 1);
    CHECK(alone[0].value == 4);
}

TEST_CASE("Layout marks: a staff shown as notation and tablature counts once",
          "[notation][marks]") {
    Song song;
    song.appendMeasures(4);
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .midiProgram = 25},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    for (std::size_t m = 0; m < 4; ++m) {
        for (int fret = 0; fret < 4; ++fret) {
            song.track(0).staff(0).measure(m).voices[0].beats.push_back(Beat{
                .duration = Duration(NoteValue::Quarter),
                .notes = {Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(1, fret)),
                               .position = FretPosition{.string = 1,
                                                        .fret = static_cast<std::int8_t>(fret)}}}});
        }
    }
    song.track(0).staff(0).measure(1).voices[0].beats[0].room = 6;
    const std::array<StaffSelection, 2> twice{
        StaffSelection{.track = 0, .view = StaffView::Standard},
        StaffSelection{.track = 0, .view = StaffView::Tablature}};
    const std::vector<DisplayList> pages = layoutPages(song, twice, bravura());
    const std::vector<LayoutMark> marks = layoutMarks(pages.front(), song, twice);
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].kind == LayoutMarkKind::Room);
    CHECK(marks[0].value == 6);
}

TEST_CASE("Layout marks: spacing at a measure's end, breaks at its start, in the scope "
          "shown",
          "[notation][marks]") {
    Song song = duet(12);
    store(song, LayoutScope::song(), 3, MeasureLayout{.breakBefore = Break::System});
    store(song, LayoutScope::song(), 5, MeasureLayout{.breakBefore = Break::Keep, .spacing = 120});
    // The first measure's break means nothing.
    store(song, LayoutScope::song(), 0, MeasureLayout{.breakBefore = Break::Page});
    // The upper track's own layouts are not the song's.
    store(song, LayoutScope::ofTrack(0), 7, MeasureLayout{.spacing = 80});

    const std::vector<DisplayList> pages = layoutPages(song, kBoth, bravura());
    const DisplayList& page = pages.front();
    const auto box = [&](std::size_t measure) {
        const auto found = std::ranges::find_if(
            page.measures, [&](const auto& measureBox) { return measureBox.index == measure; });
        REQUIRE(found != page.measures.end());
        return *found;
    };
    const std::vector<LayoutMark> marks = layoutMarks(page, song, kBoth);
    REQUIRE(marks.size() == 3);
    CHECK(marks[0] == LayoutMark{.kind = LayoutMarkKind::SystemBreak,
                                 .measure = 3,
                                 .x = box(3).x,
                                 .y = systemOf(page, 3).top});
    CHECK(marks[1] == LayoutMark{.kind = LayoutMarkKind::Keep,
                                 .measure = 5,
                                 .x = box(5).x,
                                 .y = systemOf(page, 5).top});
    CHECK(marks[2] == LayoutMark{.kind = LayoutMarkKind::Spacing,
                                 .measure = 5,
                                 .x = box(5).x + box(5).width,
                                 .y = systemOf(page, 5).top,
                                 .value = 120});
    // The system break starts a system there.
    CHECK(systemOf(page, 3).firstMeasure == 3);

    const std::vector<DisplayList> upper = layoutPages(song, kUpper, bravura());
    const std::vector<LayoutMark> own = layoutMarks(upper.front(), song, kUpper);
    REQUIRE(own.size() == 1);
    CHECK(own[0].kind == LayoutMarkKind::Spacing);
    CHECK(own[0].measure == 7);
    CHECK(own[0].value == 80);
}

TEST_CASE("Layout marks: a page break's mark is on the page it starts", "[notation][marks]") {
    Song song = duet(6);
    store(song, LayoutScope::song(), 4, MeasureLayout{.breakBefore = Break::Page});
    const std::vector<DisplayList> pages = layoutPages(song, kBoth, bravura());
    REQUIRE(pages.size() == 2);
    CHECK(layoutMarks(pages[0], song, kBoth).empty());
    const std::vector<LayoutMark> marks = layoutMarks(pages[1], song, kBoth);
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].kind == LayoutMarkKind::PageBreak);
    CHECK(marks[0].measure == 4);
    CHECK(markKindName(marks[0].kind) == "pageBreak");
    CHECK(markKindName(LayoutMarkKind::Room) == "room");
    CHECK(markKindName(LayoutMarkKind::Spacing) == "spacing");
    CHECK(markKindName(LayoutMarkKind::SystemBreak) == "systemBreak");
    CHECK(markKindName(LayoutMarkKind::Keep) == "keep");
}
