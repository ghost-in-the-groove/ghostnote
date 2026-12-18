// SPDX-License-Identifier: AGPL-3.0-or-later
// Per-track tablature rhythm control (SE-21): Auto, Show and Hide in tab-alone
// and combined views across stems, beams, dots, rests and tuplets.
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/layout_issues.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/pdf.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/staff_size.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <stdexcept>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::FretPosition;
using ghostnote::core::Instrument;
using ghostnote::core::LayoutSettings;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::Tuplet;
using ghostnote::notation::BeamItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::fittedStaffSpace;
using ghostnote::notation::FontOutlines;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::kA4;
using ghostnote::notation::layoutIssues;
using ghostnote::notation::layoutPages;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::layoutView;
using ghostnote::notation::LineItem;
using ghostnote::notation::PageLayoutCache;
using ghostnote::notation::pageOptions;
using ghostnote::notation::PdfOptions;
using ghostnote::notation::Role;
using ghostnote::notation::selectTracks;
using ghostnote::notation::showsTabRhythm;
using ghostnote::notation::StaffBox;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TabRhythm;
using ghostnote::notation::toPdf;
using ghostnote::notation::TrackView;
using ghostnote::notation::typicalSystemHeight;

namespace {

constexpr double kEpsilon = 1e-9;

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

const FontOutlines& bravuraOutlines() {
    static const FontOutlines outlines = [] {
        auto loaded =
            FontOutlines::fromFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.otf");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return outlines;
}

Note fretted(int string, int fret, const Tuning& tuning = Tuning::standardGuitar()) {
    return Note{.pitch = Pitch::fromMidi(tuning.midiAt(string, fret)),
                .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                         .fret = static_cast<std::int8_t>(fret)}};
}

Beat play(int string, int fret, NoteValue value = NoteValue::Quarter, int dots = 0,
          Tuplet tuplet = {}, const Tuning& tuning = Tuning::standardGuitar()) {
    return Beat{.duration = Duration(value, dots, tuplet),
                .notes = {fretted(string, fret, tuning)}};
}

Beat rest(NoteValue value = NoteValue::Quarter, int dots = 0, Tuplet tuplet = {}) {
    return Beat{.duration = Duration(value, dots, tuplet)};
}

// A song covering stems, flags, beams, dots, beat rests, whole-measure rests,
// beamed eighth triplets and bracketed quarter triplets across two tracks.
Song twoTrackRhythmSong() {
    Song song;
    song.appendMeasures(4);
    song.addTrack(Track("Lead Guitar",
                        Instrument{.name = "Guitar", .midiProgram = 25, .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    song.addTrack(Track("Bass", Instrument{.name = "Bass", .midiProgram = 33, .writtenOffset = 12},
                        {Staff(Clef::Bass8vb, Tuning::standardBass())}));

    const Tuplet triplet(3, 2);
    const auto guitar = [&](std::size_t m, std::vector<Beat> beats) {
        song.track(0).staff(0).measure(m).voices[0].beats = std::move(beats);
    };
    const auto bass = [&](std::size_t m, std::vector<Beat> beats) {
        song.track(1).staff(0).measure(m).voices[0].beats = std::move(beats);
    };

    // Measure 0: dotted quarter + eighth flag + beamed eighths + eighth rest + eighth.
    guitar(0, {play(1, 3, NoteValue::Quarter, 1), play(2, 5, NoteValue::Eighth),
               play(3, 4, NoteValue::Eighth), rest(NoteValue::Eighth),
               play(4, 2, NoteValue::Quarter)});
    // Measure 1: beamed eighth triplet + quarter-note triplet (bracketed).
    guitar(1,
           {play(1, 0, NoteValue::Eighth, 0, triplet), play(2, 1, NoteValue::Eighth, 0, triplet),
            play(3, 2, NoteValue::Eighth, 0, triplet), play(1, 3, NoteValue::Quarter, 0, triplet),
            play(2, 3, NoteValue::Quarter, 0, triplet),
            play(3, 2, NoteValue::Quarter, 0, triplet)});
    // Measure 2: sixteenths (double beam) + half note.
    guitar(2, {play(1, 5, NoteValue::Sixteenth), play(1, 7, NoteValue::Sixteenth),
               play(1, 8, NoteValue::Sixteenth), play(1, 10, NoteValue::Sixteenth),
               play(2, 5, NoteValue::Half), rest(NoteValue::Quarter)});
    // Measure 3: whole-measure rest.
    guitar(3, {rest(NoteValue::Whole)});

    const Tuning b = Tuning::standardBass();
    bass(0, {play(4, 0, NoteValue::Quarter, 1, {}, b), play(3, 2, NoteValue::Eighth, 0, {}, b),
             play(2, 2, NoteValue::Eighth, 0, {}, b), rest(NoteValue::Eighth),
             play(1, 0, NoteValue::Quarter, 0, {}, b)});
    bass(1, {play(4, 3, NoteValue::Eighth, 0, triplet, b),
             play(3, 0, NoteValue::Eighth, 0, triplet, b),
             play(2, 0, NoteValue::Eighth, 0, triplet, b),
             play(4, 5, NoteValue::Quarter, 0, triplet, b),
             play(3, 2, NoteValue::Quarter, 0, triplet, b),
             play(2, 2, NoteValue::Quarter, 0, triplet, b)});
    bass(2, {play(4, 0, NoteValue::Half, 0, {}, b), play(3, 3, NoteValue::Quarter, 0, {}, b),
             rest(NoteValue::Quarter)});
    bass(3, {rest(NoteValue::Whole)});
    return song;
}

template <typename Item>
std::size_t countRole(const std::vector<Item>& items, Role role) {
    return static_cast<std::size_t>(std::ranges::count(items, role, &Item::role));
}

template <typename Item, typename Pred>
std::size_t countRoleWhere(const std::vector<Item>& items, Role role, Pred&& pred) {
    std::size_t n = 0;
    for (const Item& item : items) {
        if (item.role == role && pred(item)) {
            ++n;
        }
    }
    return n;
}

// Finds the vertical span [topY, bottomY) of a staff inside a system: from its
// top line (or previous staff) down to the top line of the next staff (or end).
std::pair<double, double> staffBand(const DisplayList& system, std::size_t index) {
    REQUIRE(index < system.staves.size());
    const double top = system.staves[index].y;
    const double bottom =
        index + 1 < system.staves.size() ? system.staves[index + 1].y : system.bottom + 1.0;
    return {top, bottom};
}

} // namespace

TEST_CASE("SE-21: TabRhythm selection and showsTabRhythm resolution", "[notation][tab][se21]") {
    Song song = twoTrackRhythmSong();
    song.addTrack(Track("Flute", Instrument{.name = "Flute"}, {Staff(Clef::Treble)}));

    const std::array<std::size_t, 3> tracks{0, 1, 2};
    const std::array<TrackView, 3> views{TrackView::Both, TrackView::Tablature,
                                         TrackView::Tablature};
    const std::array<TabRhythm, 3> rhythms{TabRhythm::Show, TabRhythm::Hide, TabRhythm::Show};
    const auto staves = selectTracks(song, tracks, views, rhythms);

    // Track 0 has Standard (Auto) + Tablature (Show), Track 1 has Tablature (Hide),
    // Track 2 (no tuning) stays Standard (Auto).
    REQUIRE(
        staves ==
        std::vector<StaffSelection>{
            {.track = 0, .staff = 0, .view = StaffView::Standard, .tabRhythm = TabRhythm::Auto},
            {.track = 0, .staff = 0, .view = StaffView::Tablature, .tabRhythm = TabRhythm::Show},
            {.track = 1, .staff = 0, .view = StaffView::Tablature, .tabRhythm = TabRhythm::Hide},
            {.track = 2, .staff = 0, .view = StaffView::Standard, .tabRhythm = TabRhythm::Auto},
        });
    CHECK_FALSE(showsTabRhythm(staves[0], staves));
    CHECK(showsTabRhythm(staves[1], staves));
    CHECK_FALSE(showsTabRhythm(staves[2], staves));
    CHECK_FALSE(showsTabRhythm(staves[3], staves));

    // Auto keeps ADR-0041 behaviour: false with Standard above, true when alone.
    const auto bothAuto = selectTracks(song, std::array<std::size_t, 1>{0}, TrackView::Both);
    CHECK_FALSE(showsTabRhythm(bothAuto[1], bothAuto));
    const auto tabAuto = selectTracks(song, std::array<std::size_t, 1>{0}, TrackView::Tablature);
    CHECK(showsTabRhythm(tabAuto[0], tabAuto));

    // Reordering tracks preserves each track's display choices.
    const std::array<std::size_t, 2> reordered{1, 0};
    const std::array<TrackView, 2> reorderedViews{TrackView::Tablature, TrackView::Both};
    const std::array<TabRhythm, 2> reorderedRhythms{TabRhythm::Hide, TabRhythm::Show};
    const auto moved = selectTracks(song, reordered, reorderedViews, reorderedRhythms);
    REQUIRE(moved.size() == 3);
    CHECK(moved[0] ==
          StaffSelection{
              .track = 1, .staff = 0, .view = StaffView::Tablature, .tabRhythm = TabRhythm::Hide});
    CHECK(moved[1] ==
          StaffSelection{
              .track = 0, .staff = 0, .view = StaffView::Standard, .tabRhythm = TabRhythm::Auto});
    CHECK(moved[2] ==
          StaffSelection{
              .track = 0, .staff = 0, .view = StaffView::Tablature, .tabRhythm = TabRhythm::Show});

    const std::array<TabRhythm, 1> wrongSize{TabRhythm::Show};
    CHECK_THROWS_AS(selectTracks(song, tracks, views, wrongSize), std::invalid_argument);
    CHECK_THROWS_AS(selectTracks(song, tracks, TrackView::Both, wrongSize), std::invalid_argument);
}

TEST_CASE("SE-21: tab-alone Auto, Show and Hide control stems, beams, dots, rests and tuplets",
          "[notation][tab][se21]") {
    const Song song = twoTrackRhythmSong();
    const std::array<std::size_t, 1> one{0};

    const DisplayList autoList = layoutSystem(
        song, selectTracks(song, one, TrackView::Tablature, TabRhythm::Auto), bravura());
    const DisplayList showList = layoutSystem(
        song, selectTracks(song, one, TrackView::Tablature, TabRhythm::Show), bravura());
    const DisplayList hideList = layoutSystem(
        song, selectTracks(song, one, TrackView::Tablature, TabRhythm::Hide), bravura());

    // Auto and Show behave identically when tablature stands alone.
    CHECK(autoList == showList);
    CHECK(countRole(autoList.lines, Role::Stem) > 0);
    CHECK(autoList.beams.size() > 0);
    CHECK(countRole(autoList.glyphs, Role::Flag) > 0);
    CHECK(countRole(autoList.glyphs, Role::Dot) > 0);
    CHECK(countRole(autoList.glyphs, Role::Rest) ==
          3); // m.0 eighth rest, m.2 quarter rest, m.3 whole rest
    CHECK(countRole(autoList.glyphs, Role::Tuplet) ==
          2); // beamed 8th triplet + bracketed quarter triplet
    CHECK(countRole(autoList.lines, Role::Tuplet) > 0); // quarter triplet bracket lines

    // Hide suppresses stems, beams, flags, dots, rests and tuplets, keeping
    // fret numbers and the standalone time signature.
    CHECK(countRole(hideList.lines, Role::Stem) == 0);
    CHECK(hideList.beams.empty());
    CHECK(countRole(hideList.glyphs, Role::Flag) == 0);
    CHECK(countRole(hideList.glyphs, Role::Dot) == 0);
    CHECK(countRole(hideList.glyphs, Role::Rest) == 0);
    CHECK(countRole(hideList.glyphs, Role::Tuplet) == 0);
    CHECK(countRole(hideList.lines, Role::Tuplet) == 0);
    CHECK(countRole(hideList.texts, Role::FretNumber) ==
          countRole(autoList.texts, Role::FretNumber));
    CHECK(countRole(hideList.glyphs, Role::TimeSignature) ==
          countRole(autoList.glyphs, Role::TimeSignature));
    CHECK(hideList.bottom < autoList.bottom);
}

TEST_CASE("SE-21: combined view Show draws rhythm under tablature; Auto and Hide omit it",
          "[notation][tab][se21]") {
    const Song song = twoTrackRhythmSong();
    const std::array<std::size_t, 1> one{0};

    const DisplayList autoList =
        layoutSystem(song, selectTracks(song, one, TrackView::Both, TabRhythm::Auto), bravura());
    const DisplayList hideList =
        layoutSystem(song, selectTracks(song, one, TrackView::Both, TabRhythm::Hide), bravura());
    const DisplayList showList =
        layoutSystem(song, selectTracks(song, one, TrackView::Both, TabRhythm::Show), bravura());

    CHECK(autoList == hideList);
    REQUIRE(autoList.staves.size() == 2);
    REQUIRE(showList.staves.size() == 2);
    const double autoTabY = autoList.staves[1].y;
    const double showTabY = showList.staves[1].y;

    // Auto/Hide: no rhythm items on or below the tablature staff.
    CHECK(countRoleWhere(autoList.lines, Role::Stem, [autoTabY](const LineItem& item) {
              return item.from.y >= autoTabY;
          }) == 0);
    CHECK(countRoleWhere(autoList.glyphs, Role::Rest, [autoTabY](const GlyphItem& item) {
              return item.origin.y >= autoTabY;
          }) == 0);
    CHECK(countRoleWhere(autoList.glyphs, Role::Tuplet, [autoTabY](const GlyphItem& item) {
              return item.origin.y >= autoTabY;
          }) == 0);

    // Show: stems, beams, flags, dots, rests and tuplets appear on/under the
    // tablature staff, while the time signature remains on the standard staff.
    const double tabBottomLine = showTabY + showList.staves[1].height;
    CHECK(countRoleWhere(showList.lines, Role::Stem, [tabBottomLine](const LineItem& item) {
              return std::min(item.from.y, item.to.y) > tabBottomLine;
          }) > 0);
    CHECK(std::ranges::any_of(showList.beams, [tabBottomLine](const BeamItem& item) {
        return item.left.y > tabBottomLine;
    }));
    CHECK(countRoleWhere(showList.glyphs, Role::Flag, [tabBottomLine](const GlyphItem& item) {
              return item.origin.y > tabBottomLine;
          }) > 0);
    CHECK(countRoleWhere(showList.glyphs, Role::Dot, [tabBottomLine](const GlyphItem& item) {
              return item.origin.y > tabBottomLine;
          }) > 0);
    CHECK(countRoleWhere(showList.glyphs, Role::Rest, [showTabY](const GlyphItem& item) {
              return item.origin.y > showTabY;
          }) == 3);
    CHECK(countRoleWhere(showList.glyphs, Role::Tuplet, [tabBottomLine](const GlyphItem& item) {
              return item.origin.y > tabBottomLine;
          }) == 2);
    CHECK(countRoleWhere(showList.lines, Role::Tuplet, [tabBottomLine](const LineItem& item) {
              return item.from.y > tabBottomLine;
          }) > 0);
    CHECK(countRoleWhere(showList.glyphs, Role::TimeSignature, [showTabY](const GlyphItem& item) {
              return item.origin.y >= showTabY;
          }) == 0);
    CHECK(showList.bottom > autoList.bottom + 2.0);
}

TEST_CASE("SE-21: two tracks with independent choices keep collision-free spacing and print",
          "[notation][tab][se21]") {
    const Song song = twoTrackRhythmSong();
    const std::array<std::size_t, 2> two{0, 1};

    SECTION("combined view: track 0 Show, track 1 Hide") {
        const auto staves =
            selectTracks(song, two, std::array<TrackView, 2>{TrackView::Both, TrackView::Both},
                         std::array<TabRhythm, 2>{TabRhythm::Show, TabRhythm::Hide});
        const DisplayList system = layoutSystem(song, staves, bravura());
        REQUIRE(system.staves.size() == 4);
        const auto [t0TabTop, t0TabBottom] = staffBand(system, 1);
        const auto [t1StdTop, t1StdBottom] = staffBand(system, 2);
        const auto [t1TabTop, t1TabBottom] = staffBand(system, 3);
        (void)t0TabTop;
        (void)t1StdBottom;
        (void)t1TabBottom;

        // Track 0's tab rhythm stays strictly above Track 1's standard staff.
        double maxTab0RhythmY = 0.0;
        for (const LineItem& line : system.lines) {
            if (line.role == Role::Stem && line.from.y > system.staves[1].y &&
                line.from.y < t0TabBottom) {
                maxTab0RhythmY = std::max({maxTab0RhythmY, line.from.y, line.to.y});
            }
        }
        CHECK(maxTab0RhythmY > system.staves[1].y + system.staves[1].height);
        CHECK(maxTab0RhythmY + 1.0 <= t1StdTop + kEpsilon);

        // Track 1's tablature has no rhythm.
        CHECK(countRoleWhere(system.lines, Role::Stem, [t1TabTop](const LineItem& item) {
                  return item.from.y >= t1TabTop;
              }) == 0);

        // Paged layout and PDF export succeed without any layout issues.
        const auto options = pageOptions(kA4, 1.75);
        const auto pages = layoutPages(song, staves, bravura(), options);
        CHECK(layoutIssues(pages, bravura(), options).empty());
        const auto fitted = layoutView(song, staves, bravura(), LayoutSettings{});
        CHECK(layoutIssues(fitted.pages, bravura(), fitted.options).empty());
        const std::string pdf = toPdf(pages, bravuraOutlines(), PdfOptions{});
        CHECK(pdf.rfind("%PDF-", 0) == 0);
    }

    SECTION("tab alone: track 0 Hide, track 1 Show") {
        const auto staves = selectTracks(
            song, two, std::array<TrackView, 2>{TrackView::Tablature, TrackView::Tablature},
            std::array<TabRhythm, 2>{TabRhythm::Hide, TabRhythm::Show});
        const DisplayList system = layoutSystem(song, staves, bravura());
        REQUIRE(system.staves.size() == 2);
        const double tab1Y = system.staves[1].y;
        CHECK(countRoleWhere(system.lines, Role::Stem,
                             [tab1Y](const LineItem& item) { return item.from.y < tab1Y; }) == 0);
        CHECK(countRoleWhere(system.lines, Role::Stem,
                             [tab1Y](const LineItem& item) { return item.from.y > tab1Y; }) > 0);
        CHECK(countRoleWhere(system.glyphs, Role::Rest, [tab1Y](const GlyphItem& item) {
                  return item.origin.y < tab1Y;
              }) == 0);
        CHECK(countRoleWhere(system.glyphs, Role::Rest, [tab1Y](const GlyphItem& item) {
                  return item.origin.y > tab1Y;
              }) == 3);

        const auto options = pageOptions(kA4, 1.75);
        const auto pages = layoutPages(song, staves, bravura(), options);
        CHECK(layoutIssues(pages, bravura(), options).empty());
    }
}

TEST_CASE("SE-21: staff size and page cache account for tab rhythm choices",
          "[notation][tab][se21]") {
    const Song song = twoTrackRhythmSong();
    const std::array<std::size_t, 2> two{0, 1};

    const auto bothAuto = selectTracks(song, two, TrackView::Both, TabRhythm::Auto);
    const auto bothShow = selectTracks(song, two, TrackView::Both, TabRhythm::Show);
    const auto tabAuto = selectTracks(song, two, TrackView::Tablature, TabRhythm::Auto);
    const auto tabHide = selectTracks(song, two, TrackView::Tablature, TabRhythm::Hide);

    CHECK(typicalSystemHeight(song, bothShow) > typicalSystemHeight(song, bothAuto));
    CHECK(typicalSystemHeight(song, tabHide) < typicalSystemHeight(song, tabAuto));

    // Six guitars in combined view with Show shrink their staff space more than
    // with Auto so two systems still fit a page.
    Song six;
    six.appendMeasures(8);
    for (std::size_t t = 0; t < 6; ++t) {
        six.addTrack(Track("Guitar", Instrument{.name = "Guitar", .writtenOffset = 12},
                           {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
        for (std::size_t m = 0; m < 8; ++m) {
            six.track(t).staff(0).measure(m).voices[0].beats = {play(1, 0), play(2, 1), play(3, 2),
                                                                play(4, 2)};
        }
    }
    const std::array<std::size_t, 6> allSix{0, 1, 2, 3, 4, 5};
    const auto sixAuto = selectTracks(six, allSix, TrackView::Both, TabRhythm::Auto);
    const auto sixShow = selectTracks(six, allSix, TrackView::Both, TabRhythm::Show);
    CHECK(fittedStaffSpace(six, sixShow, kA4) <= fittedStaffSpace(six, sixAuto, kA4));

    // PageLayoutCache treats a TabRhythm change as a distinct selection.
    const auto shared = std::make_shared<const Song>(song);
    PageLayoutCache cache;
    const auto options = pageOptions(kA4, 1.75);
    const auto before = cache.layout(shared, bothAuto, bravura(), options);
    const auto after = cache.layout(shared, bothShow, bravura(), options);
    REQUIRE_FALSE(before.empty());
    REQUIRE_FALSE(after.empty());
    CHECK(after.front()->beams.size() > before.front()->beams.size());
}
