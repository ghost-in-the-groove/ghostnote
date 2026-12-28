// SPDX-License-Identifier: AGPL-3.0-or-later
// A measure's own spacing in the page layout (ADR-0152).
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "../common/bravura.hpp"
#include "shared_pages.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::changeMeasureSpacing;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Instrument;
using ghostnote::core::LayoutScope;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::notation::DisplayList;
using ghostnote::notation::layoutPages;
using ghostnote::notation::MeasureBox;
using ghostnote::notation::PageLayoutCache;
using ghostnote::notation::PageLayoutOptions;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::SystemBox;
using ghostnote::notation::test::values;
using ghostnote::test::bravura;

namespace {

// `count` 4/4 measures of `perMeasure` notes of `value` on each of `tracks`
// one-staff tracks.
Song filled(std::size_t count, std::size_t tracks, NoteValue value, int perMeasure) {
    Song song;
    song.appendMeasures(count);
    for (std::size_t t = 0; t < tracks; ++t) {
        song.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
        for (std::size_t m = 0; m < count; ++m) {
            auto& beats = song.track(t).staff(0).measure(m).voices[0].beats;
            for (int i = 0; i < perMeasure; ++i) {
                beats.push_back(Beat{.duration = Duration(value),
                                     .notes = {Note{.pitch = Pitch::fromMidi(60 + (i % 5) * 2)}}});
            }
        }
    }
    return song;
}

Song eighths(std::size_t count, std::size_t tracks = 1) {
    return filled(count, tracks, NoteValue::Eighth, 8);
}

// `song` with `spacing` for each of `measures` in `scope`.
Song withSpacing(Song song, LayoutScope scope, std::initializer_list<std::size_t> measures,
                 std::uint8_t spacing) {
    std::vector<std::pair<std::size_t, std::uint8_t>> spacings;
    for (const std::size_t m : measures) {
        spacings.emplace_back(m, spacing);
    }
    auto change = changeMeasureSpacing(song, scope, spacings);
    REQUIRE(change);
    change->apply(song);
    return song;
}

const std::vector<StaffSelection> kFirstTrack{StaffSelection{.track = 0}};
const std::vector<StaffSelection> kBothTracks{StaffSelection{.track = 0},
                                              StaffSelection{.track = 1}};

PageLayoutOptions plainOptions() {
    PageLayoutOptions options;
    options.credits = false;
    return options;
}

// The measures at their natural widths: on one page as wide as the music,
// whose one system is not stretched.
std::vector<MeasureBox> naturalMeasures(const Song& song, std::span<const StaffSelection> staves) {
    PageLayoutOptions options = plainOptions();
    options.width = 100000.0;
    options.height = 0.0;
    options.lastSystemFill = 1.0;
    const auto pages = layoutPages(song, staves, bravura(), options);
    REQUIRE(pages.size() == 1);
    REQUIRE(pages.front().systems.size() == 1);
    return pages.front().measures;
}

// The space between the first two notes of a measure.
double firstGap(const MeasureBox& measure) {
    REQUIRE(measure.onsets.size() >= 2);
    return measure.onsets[1].x - measure.onsets[0].x;
}

std::vector<SystemBox> systemsOf(const std::vector<DisplayList>& pages) {
    std::vector<SystemBox> systems;
    for (const DisplayList& page : pages) {
        systems.insert(systems.end(), page.systems.begin(), page.systems.end());
    }
    return systems;
}

} // namespace

TEST_CASE("A measure's spacing widens or narrows its ideal spaces, never under the ink",
          "[notation][spacing]") {
    const Song plain = eighths(6);
    const auto usual = naturalMeasures(plain, kFirstTrack);
    const auto loose =
        naturalMeasures(withSpacing(plain, LayoutScope::ofTrack(0), {2}, 200), kFirstTrack);
    const auto tight =
        naturalMeasures(withSpacing(plain, LayoutScope::ofTrack(0), {2}, 50), kFirstTrack);

    // Twice the ideal space between eighths, which their ink does not need.
    CHECK_THAT(firstGap(loose[2]), WithinAbs(2.0 * firstGap(usual[2]), 1e-9));
    CHECK(loose[2].width > usual[2].width * 1.5);
    CHECK(firstGap(tight[2]) < firstGap(usual[2]));
    CHECK(tight[2].width < usual[2].width);
    // However tight, its notes keep apart: a notehead is about 1.2 spaces wide.
    for (std::size_t i = 1; i < tight[2].onsets.size(); ++i) {
        CHECK(tight[2].onsets[i].x - tight[2].onsets[i - 1].x > 1.0);
    }
    // The other measures keep their widths.
    for (const std::size_t m : {0U, 1U, 3U, 4U, 5U}) {
        CAPTURE(m);
        CHECK_THAT(loose[m].width, WithinAbs(usual[m].width, 1e-9));
        CHECK_THAT(tight[m].width, WithinAbs(usual[m].width, 1e-9));
    }
}

TEST_CASE("Looser measures take fewer to a system", "[notation][spacing]") {
    const Song plain = eighths(40);
    const auto before = systemsOf(layoutPages(plain, kFirstTrack, bravura(), plainOptions()));
    REQUIRE(before.size() >= 3);
    const std::size_t count = before.front().measureCount;
    REQUIRE(count >= 2);
    Song loose = plain;
    for (std::size_t m = 0; m < count; ++m) {
        loose = withSpacing(std::move(loose), LayoutScope::ofTrack(0), {m}, 200);
    }
    const auto after = systemsOf(layoutPages(loose, kFirstTrack, bravura(), plainOptions()));
    CHECK(after.front().measureCount < count);

    // Tighter ones take more, where their ink leaves room: half notes.
    const Song halves = filled(40, 1, NoteValue::Half, 2);
    const std::size_t wide =
        systemsOf(layoutPages(halves, kFirstTrack, bravura(), plainOptions())).front().measureCount;
    Song tight = halves;
    for (std::size_t m = 0; m < wide * 2; ++m) {
        tight = withSpacing(std::move(tight), LayoutScope::ofTrack(0), {m}, 50);
    }
    const auto packed = systemsOf(layoutPages(tight, kFirstTrack, bravura(), plainOptions()));
    CHECK(packed.front().measureCount > wide);
}

TEST_CASE("A track's spacing applies when it is shown alone, the song's when tracks are together",
          "[notation][spacing]") {
    // A8.
    const Song plain = eighths(4, 2);
    Song spaced = withSpacing(plain, LayoutScope::ofTrack(0), {1}, 200);
    spaced = withSpacing(std::move(spaced), LayoutScope::song(), {2}, 150);

    const auto alone = naturalMeasures(spaced, kFirstTrack);
    const auto aloneBefore = naturalMeasures(plain, kFirstTrack);
    CHECK(alone[1].width > aloneBefore[1].width);
    CHECK_THAT(alone[2].width, WithinAbs(aloneBefore[2].width, 1e-9));

    const auto together = naturalMeasures(spaced, kBothTracks);
    const auto togetherBefore = naturalMeasures(plain, kBothTracks);
    CHECK_THAT(together[1].width, WithinAbs(togetherBefore[1].width, 1e-9));
    CHECK(together[2].width > togetherBefore[2].width);

    // The second track alone reads its own, which hold nothing.
    const std::vector<StaffSelection> second{StaffSelection{.track = 1}};
    CHECK(naturalMeasures(spaced, second) == naturalMeasures(plain, second));
}

TEST_CASE("A change of spacing measures again the measure it changes",
          "[notation][spacing][incremental]") {
    const auto plain = std::make_shared<const Song>(eighths(60));
    const PageLayoutOptions options = plainOptions();
    PageLayoutCache cache;
    (void)cache.layout(plain, kFirstTrack, bravura(), options);

    const auto spaced =
        std::make_shared<const Song>(withSpacing(*plain, LayoutScope::ofTrack(0), {30}, 170));
    CHECK(values(cache.layout(spaced, kFirstTrack, bravura(), options)) ==
          layoutPages(*spaced, kFirstTrack, bravura(), options));
    CHECK(cache.lastReuse().measured == 2); // the measure and the one after
    CHECK(values(cache.layout(plain, kFirstTrack, bravura(), options)) ==
          layoutPages(*plain, kFirstTrack, bravura(), options));
    CHECK(cache.lastReuse().measured == 2);

    // Spacing in a scope the staves do not read measures nothing again.
    const auto elsewhere =
        std::make_shared<const Song>(withSpacing(*plain, LayoutScope::song(), {30}, 170));
    CHECK(values(cache.layout(elsewhere, kFirstTrack, bravura(), options)) ==
          layoutPages(*plain, kFirstTrack, bravura(), options));
    CHECK(cache.lastReuse().measured == 0);
}
