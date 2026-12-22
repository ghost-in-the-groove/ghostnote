// SPDX-License-Identifier: AGPL-3.0-or-later
// The views kept laid out (ADR-0175) are bounded by the bytes their geometry
// holds, besides their number (ADR-0242), a page shared by a view's layout and
// its pages counted once (ADR-0244); a layout through them gives back what did
// not change, and the lists of issues found before.
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/staff_size.hpp>

#include "layout_memories.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <utility>
#include <vector>

using ghostnote::app::LayoutMemories;
using ghostnote::app::LayoutMemory;
using ghostnote::notation::DisplayList;
using ghostnote::notation::GlyphItem;
using View = LayoutMemories::View;

namespace {

constexpr std::size_t kMiB = std::size_t{1} << 20U;

// The memory of `view` given pages that hold about `bytes`, as a layout of
// that view would, then trimmed as after one.
void layOut(LayoutMemories& memories, const View& view, std::size_t bytes) {
    LayoutMemory& memory = memories.of(view);
    DisplayList page;
    page.glyphs.reserve(bytes / sizeof(GlyphItem));
    memory.pages = std::make_shared<const ghostnote::notation::SharedPages>(
        ghostnote::notation::SharedPages{std::make_shared<const DisplayList>(std::move(page))});
    memories.trim();
}

} // namespace

TEST_CASE("layout memories: the views used longest ago go once those kept hold more than the "
          "budget") {
    LayoutMemories memories(10 * kMiB);
    const View a{.track = 0};
    const View b{.track = 1};
    const View c{.track = 2};
    const View d{.track = 3};
    layOut(memories, a, 3 * kMiB);
    layOut(memories, b, 3 * kMiB);
    layOut(memories, c, 3 * kMiB);
    CHECK(memories.size() == 3);
    CHECK(memories.heldBytes() >= 9 * kMiB);
    CHECK(memories.heldBytes() <= 10 * kMiB);

    // A fourth view of as much: the one used longest ago goes.
    layOut(memories, d, 3 * kMiB);
    CHECK(memories.size() == 3);
    CHECK_FALSE(memories.keeps(a));
    CHECK(memories.keeps(b));
    CHECK(memories.heldBytes() <= 10 * kMiB);

    // A view kept and shown again is the one used last, so the next to go is
    // the one after it.
    (void)memories.of(b);
    layOut(memories, a, 3 * kMiB);
    CHECK(memories.keeps(b));
    CHECK_FALSE(memories.keeps(c));
    CHECK(memories.keeps(d));
}

TEST_CASE("layout memories: the view shown last stays, however large") {
    LayoutMemories memories(10 * kMiB);
    const View pages{.track = 0};
    const View score{.track = -1, .views = {ghostnote::notation::TrackView::Standard}};
    layOut(memories, pages, 3 * kMiB);
    layOut(memories, score, 30 * kMiB);
    CHECK(memories.size() == 1);
    CHECK(memories.keeps(score));
    CHECK(memories.heldBytes() >= 30 * kMiB);

    // Back to the smaller view: the large one goes, laid out again if shown.
    layOut(memories, pages, 3 * kMiB);
    CHECK(memories.size() == 1);
    CHECK(memories.keeps(pages));
}

TEST_CASE("layout memories: no more than six views are kept, however small") {
    LayoutMemories memories;
    for (int track = 0; track < 8; ++track) {
        layOut(memories, {.track = track}, 1024);
    }
    CHECK(memories.size() == LayoutMemories::kMost);
    CHECK_FALSE(memories.keeps({.track = 0}));
    CHECK_FALSE(memories.keeps({.track = 1}));
    CHECK(memories.keeps({.track = 2}));
    CHECK(memories.keeps({.track = 7}));

    memories.clear();
    CHECK(memories.size() == 0);
    CHECK(memories.heldBytes() == 0);
}

TEST_CASE("layout memories: a memory holds its pages once, its layout keeping them") {
    using ghostnote::core::Song;
    auto loaded = ghostnote::notation::EngravingFont::fromMetadataFile(
        std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.json");
    REQUIRE(loaded.has_value());
    Song song;
    song.addTrack(ghostnote::core::Track("Lead", {}, {ghostnote::core::Staff{}}));
    song.appendMeasures(24);
    const auto shared = std::make_shared<const Song>(std::move(song));
    const std::array<std::size_t, 1> tracks{0};
    const auto staves =
        ghostnote::notation::selectTracks(*shared, tracks, ghostnote::notation::TrackView::Both);

    LayoutMemories memories;
    LayoutMemory& memory = memories.of({});
    const std::size_t empty = memory.heldBytes();
    CHECK(empty == sizeof(LayoutMemory));
    ghostnote::notation::ViewPages laidOut =
        memory.layout.layout(shared, staves, *loaded, ghostnote::core::LayoutSettings{});
    memory.pages =
        std::make_shared<const ghostnote::notation::SharedPages>(std::move(laidOut.pages));
    // The layout keeps the pages shown for the next edit: they count once.
    CHECK(memory.layout.heldBytes() > ghostnote::notation::heldBytes(std::span(*memory.pages)));
    CHECK(memory.heldBytes() == empty + memory.layout.heldBytes());
    memories.trim();
    CHECK(memories.heldBytes() == memory.heldBytes());
}

namespace {

const ghostnote::notation::EngravingFont& bravura() {
    static const ghostnote::notation::EngravingFont font = [] {
        auto loaded = ghostnote::notation::EngravingFont::fromMetadataFile(
            std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.json");
        REQUIRE(loaded.has_value());
        return std::move(*loaded);
    }();
    return font;
}

// One track of `measures` measures of four quarter notes, but for the second:
// 128 sixteenths with accidentals in 32/4, wider than the page (as the smoke
// test's), so that the first page has a layout issue. The staves shrink to fit
// it as far as they go (ADR-0176), so the paper is small enough for a page to
// hold a few measures.
ghostnote::core::Song songWithAWideMeasure(std::size_t measures) {
    using namespace ghostnote::core;
    Song song;
    song.setLayoutSettings({.paperWidth = 50.0, .paperHeight = 70.0, .margin = 5.0});
    song.appendMeasures(measures);
    song.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
    for (std::size_t m = 0; m < measures; ++m) {
        auto& beats = song.track(0).staff(0).measure(m).voices[0].beats;
        if (m == 1) {
            song.measureHeader(1).timeSignature = TimeSignature(32, 4);
            for (int b = 0; b < 128; ++b) {
                beats.push_back(
                    Beat{.duration = Duration(NoteValue::Sixteenth),
                         .notes = {Note{.pitch = Pitch::fromMidi(b % 2 == 0 ? 73 : 63)}}});
            }
            continue;
        }
        for (int b = 0; b < 4; ++b) {
            beats.push_back(Beat{.duration = Duration(NoteValue::Quarter),
                                 .notes = {Note{.pitch = Pitch::fromMidi(60 + b)}}});
        }
    }
    return song;
}

} // namespace

TEST_CASE("layout memories: a view laid out again for the same song gives the pages it kept") {
    using ghostnote::core::Song;
    const auto song = std::make_shared<const Song>(songWithAWideMeasure(120));
    LayoutMemories memories;
    const auto first = memories.layOut(song, {.track = 0}, bravura());
    REQUIRE(first.has_value());
    CHECK_FALSE(first->kept);
    REQUIRE(first->pages->size() > 1);
    REQUIRE(first->issues.size() == first->pages->size());
    CHECK_FALSE(first->issues.front()->empty());
    CHECK(first->issueCount >= 1);
    REQUIRE(first->measureIssues != nullptr);
    CHECK(first->measureIssues->empty());

    const auto again = memories.layOut(song, {.track = 0}, bravura());
    REQUIRE(again.has_value());
    CHECK(again->kept);
    CHECK(again->pages == first->pages);
    CHECK(again->issues == first->issues);
    CHECK(again->issueCount == first->issueCount);
    CHECK(again->measureIssues == first->measureIssues);
    CHECK(again->staffSpace == first->staffSpace);
    CHECK(memories.size() == 1);
}

TEST_CASE("layout memories: a view with its symbols drawn another way is another view") {
    using ghostnote::core::Song;
    const auto song = std::make_shared<const Song>(songWithAWideMeasure(4));
    LayoutMemories memories;
    const auto first = memories.layOut(song, {.track = 0}, bravura());
    REQUIRE(first.has_value());
    View arrows{.track = 0};
    REQUIRE(arrows.drawings.choose("stroke", "arrows"));
    const auto other = memories.layOut(song, arrows, bravura());
    REQUIRE(other.has_value());
    CHECK_FALSE(other->kept);
    const auto back = memories.layOut(song, {.track = 0}, bravura());
    REQUIRE(back.has_value());
    CHECK(back->kept);
    CHECK(back->pages == first->pages);
}

TEST_CASE("layout memories: an edit checks again only what it changed and keeps the lists that "
          "stay the same") {
    using ghostnote::core::Song;
    Song song = songWithAWideMeasure(120);
    const auto before = std::make_shared<const Song>(song);
    LayoutMemories memories;
    const auto first = memories.layOut(before, {.track = 0}, bravura());
    REQUIRE(first.has_value());

    // The last measure loses a beat: only the last page changes, and the
    // measure no longer fills its time.
    song.track(0).staff(0).measure(119).voices[0].beats.pop_back();
    const auto shorter = std::make_shared<const Song>(song);
    const auto second = memories.layOut(shorter, {.track = 0}, bravura());
    REQUIRE(second.has_value());
    CHECK_FALSE(second->kept);
    REQUIRE(second->pages->size() == first->pages->size());
    // The first page is the same, so is the list of its issues, not found again.
    CHECK((*second->pages)[0] == (*first->pages)[0]);
    CHECK(second->issues[0] == first->issues[0]);
    CHECK(second->issueCount == first->issueCount);
    REQUIRE(second->measureIssues != nullptr);
    CHECK(second->measureIssues != first->measureIssues);
    CHECK(second->measureIssues->size() == 1);

    // Another edit leaves every voice as long as it was: the same list of
    // measure issues, so that the window sees no change.
    song.track(0).staff(0).measure(60).voices[0].beats[0].notes[0].pitch =
        ghostnote::core::Pitch::fromMidi(67);
    const auto third =
        memories.layOut(std::make_shared<const Song>(std::move(song)), {.track = 0}, bravura());
    REQUIRE(third.has_value());
    CHECK(third->measureIssues == second->measureIssues);
    CHECK(third->issues[0] == first->issues[0]);
}

TEST_CASE("layout memories: a layout that fails says why and keeps no song's pages") {
    using ghostnote::core::Song;
    const auto song = std::make_shared<const Song>(songWithAWideMeasure(4));
    LayoutMemories memories;
    // There is no fourth track.
    const auto missing = memories.layOut(song, {.track = 3}, bravura());
    REQUIRE_FALSE(missing.has_value());
    CHECK_FALSE(missing.error().empty());
    CHECK_FALSE(memories.layOut(song, {.track = 3}, bravura()).has_value());
    // Every track of the song, as the window shows them all.
    const auto all = memories.layOut(song, {.track = LayoutMemories::kAllTracks}, bravura());
    REQUIRE(all.has_value());
    CHECK(all->pages->size() == 1);
}

TEST_CASE("layout memories: multitrack visibility subsets are cached separately") {
    using ghostnote::core::Song;
    Song song;
    song.addTrack(ghostnote::core::Track("Lead", {}, {ghostnote::core::Staff{}}));
    song.addTrack(ghostnote::core::Track("Rhythm", {}, {ghostnote::core::Staff{}}));
    song.addTrack(ghostnote::core::Track("Bass", {}, {ghostnote::core::Staff{}}));
    song.appendMeasures(4);
    const auto shared = std::make_shared<const Song>(std::move(song));

    const std::array<std::size_t, 1> hideMiddle{1};
    CHECK(ghostnote::app::shownTracks(*shared, LayoutMemories::kAllTracks, hideMiddle) ==
          std::vector<std::size_t>{0, 2});
    const std::array<std::size_t, 3> hideAll{0, 1, 2};
    CHECK(ghostnote::app::shownTracks(*shared, LayoutMemories::kAllTracks, hideAll) ==
          std::vector<std::size_t>{0});

    LayoutMemories memories;
    const View all{.track = LayoutMemories::kAllTracks};
    const View noMiddle{.track = LayoutMemories::kAllTracks, .hiddenTracks = {1}};
    const auto firstAll = memories.layOut(shared, all, bravura());
    REQUIRE(firstAll.has_value());
    CHECK_FALSE(firstAll->kept);
    const auto firstNoMiddle = memories.layOut(shared, noMiddle, bravura());
    REQUIRE(firstNoMiddle.has_value());
    CHECK_FALSE(firstNoMiddle->kept);
    CHECK(memories.keeps(all));
    CHECK(memories.keeps(noMiddle));

    const auto againAll = memories.layOut(shared, all, bravura());
    REQUIRE(againAll.has_value());
    CHECK(againAll->kept);
    CHECK(againAll->pages == firstAll->pages);
}

TEST_CASE("layout memories: each track's view keeps a memory of its own (ADR-0418)") {
    using ghostnote::notation::TrackView;
    const std::array<TrackView, 2> views{TrackView::Tablature, TrackView::Standard};
    const std::array<std::size_t, 3> tracks{1, 0, 4};
    // A track past the views given shows both.
    CHECK(ghostnote::app::viewsOf(tracks, views) ==
          std::vector<TrackView>{TrackView::Standard, TrackView::Tablature, TrackView::Both});

    const auto song = std::make_shared<const ghostnote::core::Song>(songWithAWideMeasure(4));
    LayoutMemories memories;
    const View both{.track = LayoutMemories::kAllTracks};
    const View tablature{.track = LayoutMemories::kAllTracks, .views = {TrackView::Tablature}};
    REQUIRE(memories.layOut(song, both, bravura()).has_value());
    const auto first = memories.layOut(song, tablature, bravura());
    REQUIRE(first.has_value());
    CHECK_FALSE(first->kept);
    CHECK(memories.keeps(both));
    CHECK(memories.keeps(tablature));
    const auto again = memories.layOut(song, tablature, bravura());
    REQUIRE(again.has_value());
    CHECK(again->kept);
}

TEST_CASE("Layout memories benchmarks", "[!benchmark][app][.]") {
    using ghostnote::core::Song;
    Song song = songWithAWideMeasure(120);
    const auto before = std::make_shared<const Song>(song);
    song.track(0).staff(0).measure(119).voices[0].beats.pop_back();
    const auto after = std::make_shared<const Song>(std::move(song));
    LayoutMemories memories;
    REQUIRE(memories.layOut(before, {}, bravura()).has_value());

    BENCHMARK("a view of 120 measures shown again: its pages kept") {
        return memories.layOut(before, {}, bravura())->kept;
    };
    bool edited = false;
    BENCHMARK("an edit to the last of 120 measures: its page laid out and checked again") {
        edited = !edited;
        return memories.layOut(edited ? after : before, {}, bravura())->pages->size();
    };
    BENCHMARK("a view of 120 measures laid out for the first time") {
        LayoutMemories fresh;
        return fresh.layOut(before, {}, bravura())->pages->size();
    };
}
