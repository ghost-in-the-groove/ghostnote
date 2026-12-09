// SPDX-License-Identifier: AGPL-3.0-or-later
// Stored system and page breaks in the page layout, and locking them (ADR-0152).
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/layout_issues.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "../common/portable_random.hpp"
#include "shared_pages.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <random>
#include <span>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Break;
using ghostnote::core::changeBreaks;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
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
using ghostnote::core::unlockBreaks;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::LayoutIssueKind;
using ghostnote::notation::layoutIssues;
using ghostnote::notation::layoutPages;
using ghostnote::notation::layoutScope;
using ghostnote::notation::lockedBreaks;
using ghostnote::notation::PageLayoutCache;
using ghostnote::notation::PageLayoutOptions;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::SystemBox;
using ghostnote::notation::test::values;

namespace {

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

std::vector<Beat> quarters(int from) {
    std::vector<Beat> beats;
    for (int i = 0; i < 4; ++i) {
        beats.push_back(Beat{.duration = Duration(NoteValue::Quarter),
                             .notes = {Note{.pitch = Pitch::fromMidi(60 + (from + i) % 12)}}});
    }
    return beats;
}

// `count` measures of quarter notes on each of `tracks` one-staff tracks.
Song song(std::size_t count, std::size_t tracks = 1) {
    Song made;
    made.appendMeasures(count);
    for (std::size_t t = 0; t < tracks; ++t) {
        made.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
        for (std::size_t m = 0; m < count; ++m) {
            made.track(t).staff(0).measure(m).voices[0].beats = quarters(static_cast<int>(m));
        }
    }
    return made;
}

// `song` with `kind` before each of `measures` in `scope`.
Song withBreaks(Song song, LayoutScope scope, std::initializer_list<std::size_t> measures,
                Break kind = Break::System) {
    const MeasureLayouts& stored = song.measureLayouts(scope);
    std::vector<MeasureLayout> layouts =
        stored ? *stored : std::vector<MeasureLayout>(song.measureCount());
    for (const std::size_t m : measures) {
        layouts[m].breakBefore = kind;
    }
    song.setMeasureLayouts(scope, MeasureLayouts(std::move(layouts)));
    return song;
}

std::vector<StaffSelection> firstTrack() {
    return {StaffSelection{.track = 0}};
}

std::vector<StaffSelection> bothTracks() {
    return {StaffSelection{.track = 0}, StaffSelection{.track = 1}};
}

PageLayoutOptions plainOptions() {
    PageLayoutOptions options;
    options.credits = false;
    return options;
}

std::vector<SystemBox> systemsOf(const std::vector<DisplayList>& pages) {
    std::vector<SystemBox> systems;
    for (const DisplayList& page : pages) {
        systems.insert(systems.end(), page.systems.begin(), page.systems.end());
    }
    return systems;
}

std::vector<std::size_t> startsOf(const std::vector<DisplayList>& pages) {
    std::vector<std::size_t> starts;
    for (const SystemBox& system : systemsOf(pages)) {
        starts.push_back(system.firstMeasure);
    }
    return starts;
}

bool startsAt(const std::vector<DisplayList>& pages, std::size_t measure) {
    const std::vector<std::size_t> starts = startsOf(pages);
    return std::ranges::find(starts, measure) != starts.end();
}

// The first measure from `from` on that no system starts at.
std::size_t notAStart(const std::vector<DisplayList>& pages, std::size_t from = 2) {
    std::size_t m = from;
    while (startsAt(pages, m)) {
        ++m;
    }
    return m;
}

std::vector<DisplayList> laidOut(const Song& song, std::span<const StaffSelection> staves,
                                 const PageLayoutOptions& options = plainOptions()) {
    return layoutPages(song, staves, bravura(), options);
}

// `song` with the breaks of its first track's systems locked in the track's
// measure layouts.
Song locked(const Song& song) {
    const LayoutScope scope = LayoutScope::ofTrack(0);
    const MeasureLayouts& current = song.measureLayouts(scope);
    const auto breaks =
        lockedBreaks(laidOut(song, firstTrack()), 0, song.measureCount(),
                     current ? std::span(*current) : std::span<const MeasureLayout>{});
    auto lock = changeBreaks(song, scope, breaks, "Lock system breaks");
    REQUIRE(lock);
    Song result = song;
    lock->apply(result);
    return result;
}

// `song` with measure `m` of its first track holding `count` notes of `value`.
Song withNotes(Song song, std::size_t m, int count, NoteValue value) {
    auto& beats = song.track(0).staff(0).measure(m).voices[0].beats;
    beats.clear();
    for (int i = 0; i < count; ++i) {
        beats.push_back(Beat{.duration = Duration(value),
                             .notes = {Note{.pitch = Pitch::fromMidi(60 + i % 12)}}});
    }
    return song;
}

} // namespace

TEST_CASE("The layout scope is the track's when one track is shown", "[notation][breaks]") {
    const std::vector<StaffSelection> grand{StaffSelection{.track = 2, .staff = 0},
                                            StaffSelection{.track = 2, .staff = 1}};
    CHECK(layoutScope(grand) == LayoutScope::ofTrack(2));
    CHECK(layoutScope(bothTracks()) == LayoutScope::song());
    CHECK(layoutScope({}) == LayoutScope::song());
}

TEST_CASE("A stored system break starts a system", "[notation][breaks]") {
    const Song plain = song(40);
    const auto before = laidOut(plain, firstTrack());
    const std::size_t m = notAStart(before);
    REQUIRE(m < 30);
    const auto after = laidOut(withBreaks(plain, LayoutScope::ofTrack(0), {m}), firstTrack());
    CHECK(startsAt(after, m));
    // The systems before it end there, and the one ending at the break is not
    // stretched when short, as a short last system is not.
    const auto systems = systemsOf(after);
    const auto ending = std::ranges::find_if(
        systems, [&](const SystemBox& box) { return box.firstMeasure + box.measureCount == m; });
    REQUIRE(ending != systems.end());
    CHECK(ending->width <= systems.front().width + 1e-9);
}

TEST_CASE("A forced short system keeps its natural width", "[notation][breaks]") {
    const Song plain = song(20);
    const auto after = laidOut(withBreaks(plain, LayoutScope::ofTrack(0), {2}), firstTrack());
    const auto systems = systemsOf(after);
    REQUIRE(systems.size() >= 3);
    CHECK(systems[0].measureCount == 2);
    CHECK(systems[0].width < systems[1].width * 0.6);
}

TEST_CASE("A stored page break starts a page, and a system on an endless page",
          "[notation][breaks]") {
    const Song plain = song(30);
    const auto before = laidOut(plain, firstTrack());
    REQUIRE(before.size() == 1);
    const std::size_t m = systemsOf(before)[2].firstMeasure;
    const Song paged = withBreaks(plain, LayoutScope::ofTrack(0), {m}, Break::Page);
    const auto after = laidOut(paged, firstTrack());
    REQUIRE(after.size() == 2);
    CHECK(after[1].systems.front().firstMeasure == m);
    CHECK(after[0].systems.size() == 2);

    PageLayoutOptions endless = plainOptions();
    endless.height = 0.0;
    const auto scroll = laidOut(paged, firstTrack(), endless);
    REQUIRE(scroll.size() == 1);
    CHECK(startsAt(scroll, m));
}

TEST_CASE("Measures per system win over stored breaks", "[notation][breaks]") {
    PageLayoutOptions options = plainOptions();
    options.measuresPerSystem = 4;
    const auto pages =
        laidOut(withBreaks(song(16), LayoutScope::ofTrack(0), {5}), firstTrack(), options);
    CHECK(startsOf(pages) == std::vector<std::size_t>{0, 4, 8, 12});
}

TEST_CASE("A track's breaks apply when it is shown alone, the song's when tracks are together",
          "[notation][breaks]") {
    // A8.
    const Song plain = song(40, 2);
    const std::size_t alone = notAStart(laidOut(plain, firstTrack()));
    const std::size_t together = notAStart(laidOut(plain, bothTracks()), alone + 3);
    Song marked = withBreaks(plain, LayoutScope::ofTrack(0), {alone});
    marked = withBreaks(std::move(marked), LayoutScope::song(), {together});
    CHECK(startsAt(laidOut(marked, firstTrack()), alone));
    CHECK(startsAt(laidOut(marked, bothTracks()), together));
    const bool trackBreakShown = startsAt(laidOut(marked, bothTracks()), alone) &&
                                 !startsAt(laidOut(plain, bothTracks()), alone);
    CHECK_FALSE(trackBreakShown);
    // The second track alone reads its own, which hold nothing.
    const std::vector<StaffSelection> second{StaffSelection{.track = 1}};
    CHECK(laidOut(marked, second) == laidOut(plain, second));
}

TEST_CASE("Between stored breaks the systems depend only on the measures between them",
          "[notation][breaks]") {
    // A6: edits between two system breaks leave every system outside them as
    // it was.
    const Song base = withBreaks(song(48), LayoutScope::ofTrack(0), {12, 30});
    const auto outside = [](const std::vector<DisplayList>& pages) {
        std::vector<SystemBox> kept;
        for (const SystemBox& system : systemsOf(pages)) {
            if (system.firstMeasure < 12 || system.firstMeasure >= 30) {
                kept.push_back(system);
            }
        }
        return kept;
    };
    PageLayoutOptions endless = plainOptions();
    endless.height = 0.0; // pages do not move the systems after the edits
    const auto before = outside(laidOut(base, firstTrack(), endless));
    std::mt19937 random(11);
    Song edited = base;
    for (int step = 0; step < 20; ++step) {
        CAPTURE(step);
        const std::size_t m = 12 + ghostnote::test::pick(random, 18);
        auto& beats = edited.track(0).staff(0).measure(m).voices[0].beats;
        switch (ghostnote::test::pick(random, 3)) {
        case 0: // eighths: a wider measure
            beats.clear();
            for (int i = 0; i < 8; ++i) {
                beats.push_back(Beat{.duration = Duration(NoteValue::Eighth),
                                     .notes = {Note{.pitch = Pitch::fromMidi(61 + i)}}});
            }
            break;
        case 1: // a whole note: a narrower one
            beats = {Beat{.duration = Duration(NoteValue::Whole),
                          .notes = {Note{.pitch = Pitch::fromMidi(64)}}}};
            break;
        default:
            beats = quarters(static_cast<int>(m));
            break;
        }
        const auto after = outside(laidOut(edited, firstTrack(), endless));
        REQUIRE(after.size() == before.size());
        for (std::size_t s = 0; s < after.size(); ++s) {
            CHECK(after[s].firstMeasure == before[s].firstMeasure);
            CHECK(after[s].measureCount == before[s].measureCount);
            CHECK(after[s].width == before[s].width);
        }
    }
}

TEST_CASE("A kept measure starts a system only when keeping it would overfill one",
          "[notation][breaks]") {
    // A7.
    const Song plain = song(40);
    const auto before = laidOut(plain, firstTrack());
    const std::size_t m = systemsOf(before)[1].firstMeasure;
    const Song kept = withBreaks(plain, LayoutScope::ofTrack(0), {m}, Break::Keep);
    const auto after = laidOut(kept, firstTrack());
    CHECK_FALSE(startsAt(after, m));
    const auto& layouts = *kept.measureLayouts(LayoutScope::ofTrack(0));
    for (const auto& issue : layoutIssues(after, bravura(), plainOptions(), layouts)) {
        CHECK(issue.kind != LayoutIssueKind::KeepBroken);
    }

    // Every measure kept: as few systems as fit, and each start but the first
    // is a broken keep, named by its measure.
    Song everywhere = plain;
    std::vector<MeasureLayout> keepAll(40, MeasureLayout{.breakBefore = Break::Keep});
    everywhere.setMeasureLayouts(LayoutScope::ofTrack(0), MeasureLayouts(keepAll));
    const auto packed = laidOut(everywhere, firstTrack());
    CHECK(systemsOf(packed).size() <= systemsOf(before).size());
    std::vector<std::size_t> broken;
    for (const auto& issue : layoutIssues(packed, bravura(), plainOptions(), keepAll)) {
        if (issue.kind == LayoutIssueKind::KeepBroken) {
            broken.push_back(issue.measure);
        }
    }
    std::vector<std::size_t> starts = startsOf(packed);
    starts.erase(starts.begin());
    CHECK(broken == starts);
}

TEST_CASE("A change of breaks measures nothing again", "[notation][breaks][incremental]") {
    const auto plain = std::make_shared<const Song>(song(60));
    const std::vector<StaffSelection> staves = firstTrack();
    const PageLayoutOptions options = plainOptions();
    PageLayoutCache cache;
    (void)cache.layout(plain, staves, bravura(), options);
    const std::size_t m = notAStart(layoutPages(*plain, staves, bravura(), options));
    auto broken = std::make_shared<const Song>(withBreaks(*plain, LayoutScope::ofTrack(0), {m}));
    CHECK(values(cache.layout(broken, staves, bravura(), options)) ==
          layoutPages(*broken, staves, bravura(), options));
    CHECK(cache.lastReuse().measured == 0);
    CHECK(values(cache.layout(plain, staves, bravura(), options)) ==
          layoutPages(*plain, staves, bravura(), options));
    CHECK(cache.lastReuse().measured == 0);
}

TEST_CASE("Locked breaks start each system where it starts and keep every other measure",
          "[notation][breaks][lock]") {
    const Song plain = song(40);
    const auto pages = laidOut(plain, firstTrack());
    const auto breaks = lockedBreaks(pages, 0, 40);
    REQUIRE(breaks.size() == 39); // all but measure 0
    for (const auto& [m, kind] : breaks) {
        CAPTURE(m);
        CHECK(m > 0);
        CHECK(kind == (startsAt(pages, m) ? Break::System : Break::Keep));
    }
    // A range locks only its own measures.
    const auto range = lockedBreaks(pages, 10, 20);
    CHECK(range.size() == 10);
    for (const auto& [m, kind] : range) {
        CHECK(m >= 10);
        CHECK(m < 20);
    }
    // A page break stays a page break.
    std::vector<MeasureLayout> current(40);
    current[12].breakBefore = Break::Page;
    const auto paged = lockedBreaks(pages, 0, 40, current);
    CHECK(paged.size() == 38);
    for (const auto& [m, kind] : paged) {
        CHECK(m != 12);
    }
}

TEST_CASE("Locked systems stay as they are through edits that fit", "[notation][breaks][lock]") {
    // A7, locked.
    const Song plain = song(40);
    const Song fixed = locked(plain);
    // Locking changes nothing while every system fills more than the last
    // system's fill.
    CHECK(laidOut(fixed, firstTrack()) == laidOut(plain, firstTrack()));
    const auto before = startsOf(laidOut(fixed, firstTrack()));
    const std::size_t inside = systemsOf(laidOut(plain, firstTrack()))[1].firstMeasure + 1;
    // A whole note in place of four quarters makes a measure narrower: with the
    // lock no system takes a measure from the next.
    const Song narrower = withNotes(fixed, inside, 1, NoteValue::Whole);
    const auto after = laidOut(narrower, firstTrack());
    CHECK(startsOf(after) == before);
    const auto& layouts = *narrower.measureLayouts(LayoutScope::ofTrack(0));
    for (const auto& issue : layoutIssues(after, bravura(), plainOptions(), layouts)) {
        CHECK(issue.kind != LayoutIssueKind::KeepBroken);
    }
}

TEST_CASE("An edit that overfills a locked system breaks a keep, and the issues say where",
          "[notation][breaks][lock]") {
    const Song plain = song(40);
    const Song fixed = locked(plain);
    const SystemBox second = systemsOf(laidOut(plain, firstTrack()))[1];
    REQUIRE(second.measureCount >= 2);
    const std::size_t end = second.firstMeasure + second.measureCount;
    Song crowded = fixed;
    for (std::size_t m = second.firstMeasure; m < end; ++m) {
        crowded = withNotes(std::move(crowded), m, 32, NoteValue::ThirtySecond);
    }
    const auto after = laidOut(crowded, firstTrack());
    const auto& layouts = *crowded.measureLayouts(LayoutScope::ofTrack(0));
    std::size_t broken = 0;
    for (const auto& issue : layoutIssues(after, bravura(), plainOptions(), layouts)) {
        if (issue.kind == LayoutIssueKind::KeepBroken) {
            ++broken;
            CHECK(issue.measure > second.firstMeasure);
            CHECK(issue.measure < end);
        }
    }
    CHECK(broken >= 1);
    // The system before it stays as it was, and the one after starts where it did.
    const auto lockedSystems = systemsOf(laidOut(fixed, firstTrack()));
    CHECK(systemsOf(after)[0].measureCount == lockedSystems[0].measureCount);
    CHECK(systemsOf(after)[0].width == lockedSystems[0].width);
    CHECK(startsAt(after, end));
}

TEST_CASE("Unlocking gives back the layout the breaks were locked from",
          "[notation][breaks][lock]") {
    const Song plain = withBreaks(song(40), LayoutScope::ofTrack(0), {25}, Break::Page);
    Song fixed = locked(plain);
    CHECK(fixed.measureLayout(LayoutScope::ofTrack(0), 25).breakBefore == Break::Page);
    auto unlock = unlockBreaks(fixed, LayoutScope::ofTrack(0), 0, 40);
    REQUIRE(unlock);
    unlock->apply(fixed);
    CHECK(laidOut(fixed, firstTrack()) == laidOut(plain, firstTrack()));
    CHECK(fixed.measureLayout(LayoutScope::ofTrack(0), 25).breakBefore == Break::Page);
}

TEST_CASE("After a lock an edit that fits lays out one system again",
          "[notation][breaks][lock][incremental]") {
    const auto fixed = std::make_shared<const Song>(locked(song(60)));
    const std::vector<StaffSelection> staves = firstTrack();
    const PageLayoutOptions options = plainOptions();
    PageLayoutCache cache;
    (void)cache.layout(fixed, staves, bravura(), options);
    const std::size_t inside =
        systemsOf(layoutPages(*fixed, staves, bravura(), options))[2].firstMeasure + 1;
    const auto narrower =
        std::make_shared<const Song>(withNotes(*fixed, inside, 1, NoteValue::Whole));
    CHECK(values(cache.layout(narrower, staves, bravura(), options)) ==
          layoutPages(*narrower, staves, bravura(), options));
    CHECK(cache.lastReuse().measured == 2); // the edited measure and the one after
    CHECK(cache.lastReuse().laidOut == 1);
}
