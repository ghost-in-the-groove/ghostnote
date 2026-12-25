// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "restacked.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::FretPosition;
using ghostnote::core::Instrument;
using ghostnote::core::KeyMode;
using ghostnote::core::KeySignature;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::CurveItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutPages;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::PageLayoutOptions;
using ghostnote::notation::Role;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::SystemBox;
using ghostnote::notation::TextItem;
using ghostnote::notation::test::restacked;
using ghostnote::notation::test::snappedTo;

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

Beat note(std::string_view text, NoteValue value = NoteValue::Quarter, bool tied = false) {
    const auto pitch = Pitch::parse(text);
    REQUIRE(pitch.has_value());
    Beat beat{.duration = Duration(value), .notes = {Note{.pitch = *pitch}}};
    beat.notes.front().effects.tiedFromPrevious = tied;
    return beat;
}

// `count` measures of four quarter notes on one treble staff.
Song quarters(std::size_t count, KeySignature key = {}) {
    Song song;
    song.appendMeasures(count);
    for (std::size_t m = 0; m < count; ++m) {
        song.measureHeader(m).keySignature = key;
    }
    song.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
    for (std::size_t m = 0; m < count; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {note("C5"), note("D5"), note("E5"),
                                                             note("F5")};
    }
    return song;
}

constexpr StaffSelection kStandard{};

std::vector<DisplayList> pages(const Song& song, PageLayoutOptions options) {
    return layoutPages(song, std::span(&kStandard, 1), bravura(), options);
}

PageLayoutOptions narrow() {
    return PageLayoutOptions{.width = 60.0, .height = 0.0, .margin = 5.0, .credits = false};
}

std::vector<SystemBox> systemsOf(const std::vector<DisplayList>& all) {
    std::vector<SystemBox> systems;
    for (const DisplayList& page : all) {
        systems.insert(systems.end(), page.systems.begin(), page.systems.end());
    }
    return systems;
}

template <typename Item>
std::vector<Item> inSystem(const std::vector<Item>& items, const SystemBox& system, Role role) {
    std::vector<Item> found;
    for (const Item& item : items) {
        if (item.role == role && item.measure >= system.firstMeasure &&
            item.measure < system.firstMeasure + system.measureCount) {
            found.push_back(item);
        }
    }
    return found;
}

std::vector<TextItem> textsWithRole(const DisplayList& page, Role role) {
    std::vector<TextItem> found;
    std::ranges::copy_if(page.texts, std::back_inserter(found),
                         [role](const TextItem& text) { return text.role == role; });
    return found;
}

} // namespace

TEST_CASE("Page layout: systems fill the width between the margins", "[notation]") {
    const auto all = pages(quarters(16), narrow());
    REQUIRE(all.size() == 1);
    const DisplayList& page = all.front();
    CHECK(page.width == 60.0);
    CHECK(page.top == 0.0);
    const auto& systems = page.systems;
    REQUIRE(systems.size() >= 3);
    std::size_t next = 0;
    for (std::size_t s = 0; s < systems.size(); ++s) {
        const SystemBox& system = systems[s];
        CHECK(system.firstMeasure == next);
        CHECK(system.measureCount >= 1);
        next += system.measureCount;
        CHECK_THAT(system.x, WithinAbs(5.0, kEpsilon));
        if (s + 1 < systems.size()) {
            CHECK_THAT(system.width, WithinAbs(50.0, kEpsilon));
            CHECK(system.bottom < systems[s + 1].top);
        }
        CHECK(system.top >= 5.0 - kEpsilon);
    }
    CHECK(next == 16);
    // Every measure once, in order, inside its system.
    REQUIRE(page.measures.size() == 16);
    for (std::size_t m = 0; m < 16; ++m) {
        CHECK(page.measures[m].index == m);
    }
    // Every staff line spans its system.
    for (const auto& staff : page.staves) {
        CHECK_THAT(staff.x, WithinAbs(5.0, kEpsilon));
    }
    CHECK(page.staves.size() == systems.size());
}

TEST_CASE("Page layout: stretched systems keep the rhythm even", "[notation]") {
    const auto all = pages(quarters(16), narrow());
    const DisplayList& page = all.front();
    const SystemBox& system = page.systems.front();
    const auto heads = inSystem(page.glyphs, system, Role::Notehead);
    REQUIRE(heads.size() == 4 * system.measureCount);
    const double step = heads[1].origin.x - heads[0].origin.x;
    for (std::size_t i = 1; i < 4; ++i) {
        CHECK_THAT(heads[i].origin.x - heads[i - 1].origin.x, WithinAbs(step, kEpsilon));
    }
    // Wider than the natural spacing of layoutSystem().
    const auto line = layoutSystem(quarters(16), std::span(&kStandard, 1), bravura());
    const auto natural = std::ranges::find(line.glyphs, Role::Notehead, &GlyphItem::role);
    CHECK(step > (natural + 1)->origin.x - natural->origin.x);
}

TEST_CASE("Page layout: later systems repeat clef and key but not the time signature",
          "[notation]") {
    const auto all = pages(quarters(16, KeySignature(2, KeyMode::Major)), narrow());
    const auto systems = systemsOf(all);
    REQUIRE(systems.size() >= 2);
    const DisplayList& page = all.front();
    for (std::size_t s = 0; s < systems.size(); ++s) {
        INFO("system " << s);
        CHECK(inSystem(page.glyphs, systems[s], Role::Clef).size() == 1);
        CHECK(inSystem(page.glyphs, systems[s], Role::KeySignature).size() == 2);
        CHECK(inSystem(page.glyphs, systems[s], Role::TimeSignature).size() == (s == 0 ? 2 : 0));
    }
}

TEST_CASE("Page layout: a time change at a system's start goes in its header", "[notation]") {
    Song song = quarters(16);
    PageLayoutOptions options = narrow();
    options.measuresPerSystem = 4;
    for (std::size_t m = 4; m < 16; ++m) {
        song.measureHeader(m).timeSignature = TimeSignature(3, 4);
        song.track(0).staff(0).measure(m).voices[0].beats.pop_back();
    }
    const auto all = pages(song, options);
    const auto systems = systemsOf(all);
    REQUIRE(systems.size() == 4);
    const DisplayList& page = all.front();
    CHECK(inSystem(page.glyphs, systems[1], Role::TimeSignature).size() == 2);
    CHECK(inSystem(page.glyphs, systems[2], Role::TimeSignature).empty());
    // In the header: before the first note of the system.
    const auto time = inSystem(page.glyphs, systems[1], Role::TimeSignature).front();
    const auto head = inSystem(page.glyphs, systems[1], Role::Notehead).front();
    CHECK(time.origin.x < head.origin.x);
}

TEST_CASE("Page layout: ties across systems are drawn in two halves", "[notation]") {
    Song song = quarters(8);
    for (std::size_t m = 0; m + 1 < 8; ++m) {
        auto& beats = song.track(0).staff(0).measure(m + 1).voices[0].beats;
        beats.front() = note("F5", NoteValue::Quarter, true);
    }
    PageLayoutOptions options = narrow();
    options.measuresPerSystem = 4;
    const auto all = pages(song, options);
    const auto systems = systemsOf(all);
    REQUIRE(systems.size() == 2);
    const DisplayList& page = all.front();
    std::vector<CurveItem> first = inSystem(page.curves, systems[0], Role::Tie);
    std::vector<CurveItem> second = inSystem(page.curves, systems[1], Role::Tie);
    // Three ties inside each system plus one half at the end of the first and
    // one at the start of the second.
    REQUIRE(first.size() == 4);
    REQUIRE(second.size() == 4);
    const auto& out =
        *std::ranges::max_element(first, {}, [](const CurveItem& c) { return c.to.x; });
    const auto& in =
        *std::ranges::min_element(second, {}, [](const CurveItem& c) { return c.from.x; });
    CHECK(out.to.x <= systems[0].x + systems[0].width + kEpsilon);
    CHECK(out.to.x > systems[0].x + systems[0].width - 2.0);
    const auto clef = inSystem(page.glyphs, systems[1], Role::Clef).front();
    const auto head = inSystem(page.glyphs, systems[1], Role::Notehead).front();
    CHECK(in.from.x > clef.origin.x);
    CHECK(in.to.x < head.origin.x);
    CHECK_THAT(in.from.y, WithinAbs(in.to.y, kEpsilon));
}

TEST_CASE("Page layout: an octave line at a line's start keeps the tie into it", "[notation]") {
    Song song = quarters(8);
    song.track(0).staff(0).measure(4).voices[0].beats.front() =
        note("F5", NoteValue::Quarter, true);
    song.track(0).staff(0).measure(4).voices[0].beats.front().effects.ottava =
        ghostnote::core::Ottava::Alta;
    PageLayoutOptions options = narrow();
    options.measuresPerSystem = 4;
    const auto all = pages(song, options);
    const auto systems = systemsOf(all);
    REQUIRE(systems.size() == 2);
    CHECK(inSystem(all.front().curves, systems[0], Role::Tie).size() == 1);
    CHECK(inSystem(all.front().curves, systems[1], Role::Tie).size() == 1);
}

TEST_CASE("Page layout: a tie that continues nothing has no half on either system", "[notation]") {
    Song song = quarters(8);
    song.track(0).staff(0).measure(4).voices[0].beats.front() =
        note("F#5", NoteValue::Quarter, true);
    PageLayoutOptions options = narrow();
    options.measuresPerSystem = 4;
    const auto all = pages(song, options);
    REQUIRE(systemsOf(all).size() == 2);
    CHECK(std::ranges::count(all.front().curves, Role::Tie, &CurveItem::role) == 0);
    // The sharp, and the natural that takes it back on the last F.
    CHECK(std::ranges::count(all.front().glyphs, Role::Accidental, &GlyphItem::role) == 2);
}

TEST_CASE("Page layout: systems after the first show their measure number", "[notation]") {
    const auto all = pages(quarters(16), narrow());
    const DisplayList& page = all.front();
    const auto numbers = textsWithRole(page, Role::MeasureNumber);
    REQUIRE(numbers.size() == page.systems.size() - 1);
    for (std::size_t s = 1; s < page.systems.size(); ++s) {
        const SystemBox& system = page.systems[s];
        const TextItem& number = numbers[s - 1];
        CHECK(number.text == std::to_string(system.firstMeasure + 1));
        CHECK(number.measure == system.firstMeasure);
        CHECK(number.origin.y < system.y);
        CHECK(number.origin.y > system.top);
    }
}

TEST_CASE("Page layout: systems are stacked on pages inside the margins", "[notation]") {
    PageLayoutOptions options = narrow();
    options.height = 60.0;
    options.credits = true;
    const auto all = pages(quarters(64), options);
    REQUIRE(all.size() >= 3);
    std::size_t next = 0;
    for (std::size_t p = 0; p < all.size(); ++p) {
        INFO("page " << p);
        const DisplayList& page = all[p];
        CHECK(page.width == 60.0);
        CHECK(page.top == 0.0);
        CHECK(page.bottom == 60.0);
        REQUIRE_FALSE(page.systems.empty());
        for (const SystemBox& system : page.systems) {
            CHECK(system.firstMeasure == next);
            next += system.measureCount;
            CHECK(system.top >= 5.0 - kEpsilon);
            CHECK(system.bottom <= 55.0 + kEpsilon);
        }
        for (const GlyphItem& glyph : page.glyphs) {
            CHECK(glyph.origin.y > 0.0);
            CHECK(glyph.origin.y < 60.0);
        }
        // Page numbers from the second page on.
        const auto credits = textsWithRole(page, Role::Credit);
        if (p > 0) {
            REQUIRE(credits.size() == 1);
            CHECK(credits.front().text == std::to_string(p + 1));
            CHECK(credits.front().origin.y > page.systems.back().bottom);
        }
    }
    CHECK(next == 64);
}

TEST_CASE("Page layout: the first page shows the title and credits", "[notation]") {
    Song song = quarters(8);
    song.info().title = "Night Train";
    song.info().subtitle = "Live";
    song.info().artist = "The Examples";
    song.info().music = "A. Composer";
    PageLayoutOptions options = narrow();
    options.height = 100.0;
    options.credits = true;
    const auto all = pages(song, options);
    const DisplayList& page = all.front();
    const auto credits = textsWithRole(page, Role::Credit);
    std::vector<std::string> texts;
    for (const TextItem& text : credits) {
        texts.push_back(text.text);
        CHECK(text.origin.y < page.systems.front().top);
        CHECK(text.origin.y > 5.0);
    }
    CHECK(texts ==
          std::vector<std::string>{"Night Train", "Live", "The Examples", "Music by A. Composer"});
    CHECK_THAT(credits[0].origin.x, WithinAbs(30.0, kEpsilon));
    CHECK(credits[0].size > credits[1].size);
    CHECK(credits[3].align == ghostnote::notation::TextAlign::Right);
    // Without credits, the first system starts at the top margin.
    const auto bare = pages(song, narrow());
    CHECK(textsWithRole(bare.front(), Role::Credit).empty());
    CHECK(bare.front().systems.front().top < page.systems.front().top);
}

TEST_CASE("Page layout: a fixed number of measures per system", "[notation]") {
    PageLayoutOptions options = narrow();
    options.measuresPerSystem = 3;
    const auto systems = systemsOf(pages(quarters(10), options));
    REQUIRE(systems.size() == 4);
    CHECK(systems[0].measureCount == 3);
    CHECK(systems[2].measureCount == 3);
    CHECK(systems[3].measureCount == 1);
}

TEST_CASE("Page layout: systems tighten their spacing rather than leave a measure out",
          "[notation]") {
    // Four measures need slightly more than the width at their natural spacing.
    const Song song = quarters(8);
    StaffSelection selection;
    const auto natural = layoutSystem(song, std::span(&selection, 1), bravura(),
                                      {.firstMeasure = 0, .measureCount = 4});
    PageLayoutOptions options = narrow();
    options.width = 10.0 + natural.width * 0.97;
    const auto all = pages(song, options);
    const auto systems = systemsOf(all);
    REQUIRE(systems.size() == 2);
    CHECK(systems[0].measureCount == 4);
    CHECK_THAT(systems[0].width, WithinAbs(natural.width * 0.97, kEpsilon));
}

TEST_CASE("Page layout: a measure wider than the page gets a system of its own", "[notation]") {
    PageLayoutOptions options = narrow();
    options.width = 22.0;
    const auto systems = systemsOf(pages(quarters(3), options));
    REQUIRE(systems.size() == 3);
    for (const SystemBox& system : systems) {
        CHECK(system.measureCount == 1);
        CHECK(system.width > 12.0);
    }
}

TEST_CASE("Page layout: a short last system keeps its natural width", "[notation]") {
    PageLayoutOptions options = narrow();
    options.measuresPerSystem = 4;
    const auto systems = systemsOf(pages(quarters(5), options));
    REQUIRE(systems.size() == 2);
    CHECK(systems[1].width < 25.0);
    options.lastSystemFill = 0.0;
    const auto filled = systemsOf(pages(quarters(5), options));
    CHECK_THAT(filled[1].width, WithinAbs(50.0, kEpsilon));
}

TEST_CASE("Page layout: notation and tablature systems stay together", "[notation]") {
    Song song;
    song.appendMeasures(12);
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    for (std::size_t m = 0; m < 12; ++m) {
        auto& beats = song.track(0).staff(0).measure(m).voices[0].beats;
        for (int fret = 0; fret < 4; ++fret) {
            beats.push_back(Beat{
                .duration = Duration(NoteValue::Quarter),
                .notes = {Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(2, fret)),
                               .position = FretPosition{.string = 2,
                                                        .fret = static_cast<std::int8_t>(fret)}}}});
        }
    }
    const std::array<StaffSelection, 2> both{StaffSelection{.view = StaffView::Standard},
                                             StaffSelection{.view = StaffView::Tablature}};
    PageLayoutOptions options = narrow();
    options.height = 70.0;
    const auto all = layoutPages(song, both, bravura(), options);
    for (const DisplayList& page : all) {
        REQUIRE(page.staves.size() == 2 * page.systems.size());
        for (std::size_t s = 0; s < page.systems.size(); ++s) {
            CHECK(page.staves[2 * s].view == StaffView::Standard);
            CHECK(page.staves[2 * s + 1].view == StaffView::Tablature);
            CHECK(page.staves[2 * s + 1].y > page.staves[2 * s].y);
            CHECK_THAT(page.staves[2 * s].width, WithinAbs(page.systems[s].width, kEpsilon));
        }
        // A line joins the staves of every system at its start.
        const auto joins =
            std::ranges::count_if(page.lines, [&](const ghostnote::notation::LineItem& line) {
                return line.role == Role::Barline && std::abs(line.from.x - 5.0) < 0.2 &&
                       line.to.y - line.from.y > 8.0;
            });
        CHECK(static_cast<std::size_t>(joins) == page.systems.size());
    }
}

TEST_CASE("Page layout: the first system of several tracks names them", "[notation]") {
    Song song = quarters(16);
    song.addTrack(Track("Bass", Instrument{.name = "Bass"}, {Staff(Clef::Bass)}));
    for (std::size_t m = 0; m < 16; ++m) {
        song.track(1).staff(0).measure(m).voices[0].beats = {note("C3", NoteValue::Whole)};
    }
    const std::array<StaffSelection, 2> staves{StaffSelection{.track = 0},
                                               StaffSelection{.track = 1}};
    const auto all = layoutPages(song, staves, bravura(), narrow());
    const DisplayList& page = all.front();
    REQUIRE(page.systems.size() >= 2);
    const auto names = textsWithRole(page, Role::TrackName);
    REQUIRE(names.size() == 2);
    CHECK(names[0].text == "Part");
    CHECK(names[1].text == "Bass");
    // Left of the staves of the first system, each centred on its staff.
    const auto& first = page.staves[0];
    const auto& second = page.staves[1];
    CHECK(first.x > 5.0 + ghostnote::notation::textWidth("Part", names[0].size));
    CHECK(second.x == first.x);
    CHECK(names[0].align == ghostnote::notation::TextAlign::Right);
    CHECK(names[0].origin.x <= first.x);
    CHECK(names[0].origin.x >= 5.0 + ghostnote::notation::textWidth("Part", names[0].size));
    CHECK(names[0].origin.y > first.y);
    CHECK(names[0].origin.y < first.y + first.height + 1.0);
    CHECK(names[1].origin.y > second.y);
    // The first system still ends at the right margin; later ones start at it.
    CHECK_THAT(page.systems[0].x + page.systems[0].width, WithinAbs(55.0, kEpsilon));
    CHECK_THAT(page.staves[0].x + page.staves[0].width, WithinAbs(55.0, kEpsilon));
    CHECK_THAT(page.staves[2].x, WithinAbs(5.0, kEpsilon));
    // A single track goes unnamed.
    CHECK(textsWithRole(pages(song, narrow()).front(), Role::TrackName).empty());
}

namespace {

// A piano: `count` measures of quarters on a treble and a bass staff.
Song piano(std::size_t count) {
    Song song;
    song.appendMeasures(count);
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano"}, {Staff(Clef::Treble), Staff(Clef::Bass)}));
    for (std::size_t m = 0; m < count; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {note("C5"), note("D5"), note("E5"),
                                                             note("F5")};
        song.track(0).staff(1).measure(m).voices[0].beats = {note("C3", NoteValue::Half),
                                                             note("G2", NoteValue::Half)};
    }
    return song;
}

} // namespace

TEST_CASE("Page layout: a brace and the barlines join a piano's staves", "[notation]") {
    const Song song = piano(16);
    const std::array<StaffSelection, 2> staves{StaffSelection{.track = 0, .staff = 0},
                                               StaffSelection{.track = 0, .staff = 1}};
    const auto all = layoutPages(song, staves, bravura(), narrow());
    const DisplayList& page = all.front();
    REQUIRE(page.systems.size() >= 2);
    REQUIRE(page.staves.size() == 2 * page.systems.size());
    const auto braces = std::ranges::count_if(
        page.glyphs, [](const GlyphItem& item) { return item.role == Role::Brace; });
    CHECK(static_cast<std::size_t>(braces) == page.systems.size());
    const double braceWidth = bravura().metrics(Glyph::Brace).box.northEast.x;
    for (std::size_t s = 0; s < page.systems.size(); ++s) {
        const auto& upper = page.staves[2 * s];
        const auto& lower = page.staves[2 * s + 1];
        const double top = upper.y;
        const double bottom = lower.y + lower.height;
        // The brace, left of the staves inside the margin, as high as both.
        const auto brace = std::ranges::find_if(page.glyphs, [&](const GlyphItem& item) {
            return item.role == Role::Brace && item.origin.y > top && item.origin.y <= bottom + 0.1;
        });
        REQUIRE(brace != page.glyphs.end());
        CHECK(brace->glyph == Glyph::Brace);
        CHECK_THAT(brace->origin.y, WithinAbs(bottom, 0.05));
        CHECK_THAT(4.0 * brace->scale, WithinAbs(bottom - top, 0.05));
        CHECK(brace->origin.x >= 5.0);
        CHECK(brace->origin.x + braceWidth * brace->scale < upper.x);
        // Every barline of the treble staff goes on down to the bass staff.
        std::size_t barlines = 0;
        std::size_t joined = 0;
        for (const auto& line : page.lines) {
            if (line.role != Role::Barline || line.from.x < upper.x + 0.5) {
                continue; // the line at the start of the system
            }
            if (std::abs(line.from.y - top) < kEpsilon &&
                std::abs(line.to.y - (upper.y + upper.height)) < kEpsilon) {
                ++barlines;
            }
            if (std::abs(line.from.y - (upper.y + upper.height)) < kEpsilon &&
                std::abs(line.to.y - lower.y) < kEpsilon) {
                ++joined;
            }
        }
        CHECK(barlines >= page.systems[s].measureCount);
        CHECK(joined == barlines);
    }
    // The systems still end at the right margin.
    CHECK_THAT(page.staves[0].x + page.staves[0].width, WithinAbs(55.0, kEpsilon));
    // Two tracks get no brace, nor a single staff.
    Song two = quarters(4);
    two.addTrack(Track("Bass", Instrument{.name = "Bass"}, {Staff(Clef::Bass)}));
    const std::array<StaffSelection, 2> tracks{StaffSelection{.track = 0},
                                               StaffSelection{.track = 1}};
    for (const auto& list : layoutPages(two, tracks, bravura(), narrow())) {
        CHECK(std::ranges::none_of(list.glyphs,
                                   [](const GlyphItem& item) { return item.role == Role::Brace; }));
    }
    const StaffSelection upperOnly{.track = 0, .staff = 0};
    for (const auto& list : layoutPages(song, std::span(&upperOnly, 1), bravura(), narrow())) {
        CHECK(std::ranges::none_of(list.glyphs,
                                   [](const GlyphItem& item) { return item.role == Role::Brace; }));
    }
}

TEST_CASE("Page layout: one thread or many give the same pages", "[notation]") {
    PageLayoutOptions options = narrow();
    options.height = 80.0;
    const Song song = quarters(96, KeySignature(-3, KeyMode::Major));
    options.threads = 1;
    const auto serial = pages(song, options);
    options.threads = 4;
    const auto parallel = pages(song, options);
    CHECK(serial == parallel);
}

TEST_CASE("Page layout: rejected options", "[notation]") {
    const Song song = quarters(4);
    PageLayoutOptions options = narrow();
    options.width = 10.0;
    CHECK_THROWS_AS(pages(song, options), std::invalid_argument);
    options = narrow();
    options.firstMeasure = 4;
    CHECK_THROWS_AS(pages(song, options), std::out_of_range);
    CHECK_THROWS_AS(layoutPages(song, {}, bravura(), narrow()), std::invalid_argument);
}

TEST_CASE("Page layout: the bytes a display list holds, its vectors by capacity", "[notation]") {
    using ghostnote::notation::heldBytes;
    using ghostnote::notation::MeasureBox;
    using ghostnote::notation::PolygonItem;
    DisplayList list;
    CHECK(heldBytes(list) == sizeof(DisplayList));
    list.glyphs.reserve(10);
    std::size_t expected = sizeof(DisplayList) + list.glyphs.capacity() * sizeof(GlyphItem);
    CHECK(heldBytes(list) == expected);

    // A text too long for the string's own room holds it besides; a short
    // one holds nothing more. So do a measure's onsets and a polygon's points.
    list.texts.emplace_back().text = "5";
    list.texts.emplace_back().text = std::string(100, 'x');
    expected += list.texts.capacity() * sizeof(TextItem) + list.texts.back().text.capacity() + 1;
    CHECK(heldBytes(list) == expected);
    list.measures.push_back(MeasureBox{.onsets = {{.at = 0.0, .x = 1.0}, {.at = 0.5, .x = 2.0}}});
    list.polygons.push_back(PolygonItem{.points = {{0.0, 0.0}, {1.0, 0.0}, {0.5, 1.0}}});
    expected += list.measures.capacity() * sizeof(MeasureBox) +
                list.measures.front().onsets.capacity() * sizeof(list.measures.front().onsets[0]) +
                list.polygons.capacity() * sizeof(PolygonItem) +
                list.polygons.front().points.capacity() * sizeof(list.polygons.front().points[0]);
    CHECK(heldBytes(list) == expected);

    // Pages hold what each of them holds.
    PageLayoutOptions options = narrow();
    options.height = 80.0;
    const auto all = pages(quarters(64), options);
    REQUIRE(all.size() > 1);
    std::size_t sum = 0;
    for (const DisplayList& page : all) {
        sum += heldBytes(page);
    }
    CHECK(heldBytes(std::span<const DisplayList>(all)) == sum);
    CHECK(sum > all.size() * sizeof(DisplayList));
}

TEST_CASE("Page layout: paper sizes in staff spaces", "[notation]") {
    const PageLayoutOptions a4 =
        ghostnote::notation::pageOptions(ghostnote::notation::kA4, 2.0, 10.0);
    CHECK_THAT(a4.width, WithinAbs(105.0, kEpsilon));
    CHECK_THAT(a4.height, WithinAbs(148.5, kEpsilon));
    CHECK_THAT(a4.margin, WithinAbs(5.0, kEpsilon));
}

TEST_CASE("Page layout: strips stacked straight, cut between their systems", "[notation]") {
    Song song = quarters(64);
    song.info().title = "Strips";
    song.info().copyright = "Nobody";
    PageLayoutOptions options = narrow();
    options.credits = true;
    const auto tall = pages(song, options);
    REQUIRE(tall.size() == 1);
    const DisplayList& page = tall.front();
    constexpr double kHeight = 40.0;
    PageLayoutOptions cut = options;
    cut.stripHeight = kHeight;
    const auto strips = pages(song, cut);
    REQUIRE(strips.size() >= 3);

    double top = 0.0; // of each strip on the page
    std::size_t next = 0;
    for (std::size_t s = 0; s < strips.size(); ++s) {
        INFO("strip " << s);
        const DisplayList& strip = strips[s];
        CHECK(strip.width == page.width);
        CHECK(strip.top == 0.0);
        CHECK(strip.bottom <= kHeight + kEpsilon);
        REQUIRE_FALSE(strip.systems.empty());
        for (const SystemBox& system : strip.systems) {
            // Whole systems, in order, where they were on the page.
            CHECK(system.firstMeasure == next);
            next += system.measureCount;
            CHECK(system.top >= 0.0);
            CHECK(system.bottom <= strip.bottom);
            const auto original =
                std::ranges::find(page.systems, system.firstMeasure, &SystemBox::firstMeasure);
            REQUIRE(original != page.systems.end());
            CHECK_THAT(system.y + top, WithinAbs(original->y, kEpsilon));
        }
        for (const GlyphItem& glyph : strip.glyphs) {
            CHECK(glyph.origin.y > 0.0);
            CHECK(glyph.origin.y < strip.bottom);
        }
        top += strip.bottom;
    }
    CHECK(next == 64);
    // Stacked without gaps, the strips are the page, to the rounding of the
    // sums: nothing lost, doubled or moved.
    const DisplayList again = restacked(strips);
    CHECK_THAT(again.bottom, WithinAbs(page.bottom, kEpsilon));
    CHECK(snappedTo(again, page) == page);
    // The title stays at the top of the first strip, the copyright at the
    // bottom of the last.
    const auto first = textsWithRole(strips.front(), Role::Credit);
    REQUIRE_FALSE(first.empty());
    CHECK(first.front().text == "Strips");
    const auto last = textsWithRole(strips.back(), Role::Credit);
    REQUIRE(last.size() == 1);
    CHECK(last.front().text == "Nobody");

    // A strip lower than a system holds that system alone; one as high as the
    // page is the page; strips need a height, and only an endless page has
    // them.
    cut.stripHeight = 1.0;
    CHECK(pages(song, cut).size() == page.systems.size());
    cut.stripHeight = page.bottom;
    CHECK(pages(song, cut) == tall);
    cut.stripHeight = -1.0;
    CHECK_THROWS_AS(pages(song, cut), std::invalid_argument);
    PageLayoutOptions paged = cut;
    paged.height = 169.7;
    paged.stripHeight = kHeight;
    CHECK_THROWS_AS(pages(song, paged), std::invalid_argument);
}

// Size guards for packed display-list items (64-bit layout; std::string and
// std::vector vary by standard library ABI and MSVC iterator debug level).
static_assert(sizeof(GlyphItem) == 40);
static_assert(sizeof(ghostnote::notation::LineItem) == 56);
static_assert(sizeof(ghostnote::notation::BeamItem) == 48);
static_assert(sizeof(TextItem) == sizeof(std::string) + 40);
static_assert(sizeof(CurveItem) == 88);
static_assert(sizeof(ghostnote::notation::PolygonItem) ==
              sizeof(std::vector<ghostnote::notation::Point>) + 8);
#if !defined(_ITERATOR_DEBUG_LEVEL) || _ITERATOR_DEBUG_LEVEL == 0
static_assert(sizeof(TextItem) <= 72);
static_assert(sizeof(ghostnote::notation::PolygonItem) == 32);
#endif

TEST_CASE("Page layout: an endless page has its heading on one line", "[notation]") {
    Song song = quarters(8);
    song.info().title = "Night Train";
    song.info().subtitle = "Live";
    song.info().artist = "Us";
    song.info().words = "A. Poet";
    song.info().music = "B";
    PageLayoutOptions options = narrow();
    options.width = 90.0;
    options.credits = true;
    const DisplayList page = pages(song, options).front();
    const auto credits = textsWithRole(page, Role::Credit);
    std::vector<std::string> found;
    for (std::size_t i = 0; i < credits.size(); ++i) {
        found.push_back(credits[i].text);
        CHECK(credits[i].origin.y == credits[0].origin.y);
        CHECK(credits[i].origin.y < page.systems.front().top);
        if (i > 0) { // in the order of the fields, clear of each other
            CHECK(credits[i].origin.x >
                  credits[i - 1].origin.x + ghostnote::notation::textWidth(credits[i - 1]) + 1.0);
        }
    }
    CHECK(found ==
          std::vector<std::string>{"Night Train", "Live", "Us", "Words by A. Poet", "Music by B"});
    CHECK_THAT(credits.front().origin.x, WithinAbs(options.margin, kEpsilon));
    CHECK_THAT(credits.back().origin.x + ghostnote::notation::textWidth(credits.back()),
               WithinAbs(options.width - options.margin, kEpsilon));

    // The music starts higher than on a page of paper, whose heading stays.
    PageLayoutOptions paper = options;
    paper.height = 100.0;
    const DisplayList printed = pages(song, paper).front();
    CHECK(page.systems.front().top < printed.systems.front().top - 5.0);
    CHECK_THAT(textsWithRole(printed, Role::Credit).front().origin.x, WithinAbs(45.0, kEpsilon));

    // Too long for one line: as on paper.
    song.info().subtitle = std::string(80, 'n');
    const auto wide = textsWithRole(pages(song, options).front(), Role::Credit);
    REQUIRE(wide.size() == 5);
    CHECK(wide[1].origin.y > wide[0].origin.y);
}

TEST_CASE("notation.credit lines leave the score below the longest column") {
    Song song = quarters(8);
    song.info().title = "First\nSecond";
    song.info().words = "A\nB";
    song.info().music = "C";
    auto options = narrow();
    options.credits = true;
    const auto all = pages(song, options);
    const auto texts = textsWithRole(all.front(), Role::Credit);
    REQUIRE(texts.size() == 5);
    CHECK(texts[1].text == "Second");
    CHECK(texts[3].text == "B");
    CHECK(texts[2].origin.y == texts[4].origin.y);
    CHECK(texts[3].origin.y < all.front().systems.front().top);
}

TEST_CASE("notation.credits: a heading too long for the page stays inside its margins",
          "[notation]") {
    Song song = quarters(8);
    song.info().title = "A title with many more words than the width of a narrow page can hold";
    song.info().artist = std::string(80, 'n');
    song.info().words = "Somebody With A Long Name And Another";
    song.info().music = "Somebody Else With A Longer Name And Others";
    song.info().copyright = "Copyright of somebody with very much to say about who may copy this";
    PageLayoutOptions options = narrow();
    options.height = 100.0;
    options.credits = true;
    const DisplayList page = pages(song, options).front();
    const auto credits = textsWithRole(page, Role::Credit);
    std::string title;
    std::size_t rows = 0;
    for (const TextItem& item : credits) {
        CAPTURE(item.text);
        const double from = ghostnote::notation::textLeft(item);
        CHECK(from >= options.margin - kEpsilon);
        CHECK(from + ghostnote::notation::textWidth(item) <=
              options.width - options.margin + kEpsilon);
        if (item.symbol == 1) { // the title's lines
            title += (title.empty() ? "" : " ") + item.text;
            ++rows;
        }
        for (const TextItem& other : credits) { // no two on one line overlap
            if (&other != &item && other.origin.y == item.origin.y) {
                const double left = ghostnote::notation::textLeft(other);
                const bool apart = left > from + ghostnote::notation::textWidth(item) ||
                                   left + ghostnote::notation::textWidth(other) < from;
                CHECK(apart);
            }
        }
    }
    CHECK(rows > 1);
    CHECK(title == song.info().title);
}
