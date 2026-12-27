// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/layout_settings.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Instrument;
using ghostnote::core::LayoutSettings;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::kA4;
using ghostnote::notation::layoutPages;
using ghostnote::notation::PageLayoutOptions;
using ghostnote::notation::pageOptions;
using ghostnote::notation::StaffBox;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::SystemBox;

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

// `count` measures of eighth notes on each of `staves` treble staves of one
// track: music that fills several systems of an A4 page.
Song eighths(std::size_t count, std::size_t staves = 1) {
    Song song;
    song.appendMeasures(count);
    song.addTrack(
        Track("Part", Instrument{.name = "Part"}, std::vector<Staff>(staves, Staff(Clef::Treble))));
    for (std::size_t s = 0; s < staves; ++s) {
        for (std::size_t m = 0; m < count; ++m) {
            auto& beats = song.track(0).staff(s).measure(m).voices[0].beats;
            for (int i = 0; i < 8; ++i) {
                beats.push_back(Beat{.duration = Duration(NoteValue::Eighth),
                                     .notes = {Note{.pitch = Pitch::fromMidi(60 + (i % 5) * 2)}}});
            }
        }
    }
    return song;
}

std::vector<StaffSelection> allStaves(const Song& song) {
    std::vector<StaffSelection> staves;
    for (std::size_t s = 0; s < song.track(0).staffCount(); ++s) {
        staves.push_back(StaffSelection{.track = 0, .staff = s});
    }
    return staves;
}

std::vector<DisplayList> laidOut(const Song& song, const LayoutSettings& settings) {
    PageLayoutOptions options = pageOptions(settings);
    options.credits = false;
    return layoutPages(song, allStaves(song), bravura(), options);
}

std::vector<SystemBox> systemsOf(const std::vector<DisplayList>& pages) {
    std::vector<SystemBox> systems;
    for (const DisplayList& page : pages) {
        systems.insert(systems.end(), page.systems.begin(), page.systems.end());
    }
    return systems;
}

// The natural width of the music: every system's measures at stretch 0 add up
// to it, so it is read from a page as wide as it takes.
double naturalWidth(const Song& song, const LayoutSettings& settings) {
    PageLayoutOptions options = pageOptions(settings);
    options.credits = false;
    options.width = 100000.0;
    options.height = 0.0;
    options.lastSystemFill = 1.0; // left at its natural width
    const auto pages = layoutPages(song, allStaves(song), bravura(), options);
    REQUIRE(pages.front().systems.size() == 1);
    return pages.front().systems.front().width;
}

} // namespace

TEST_CASE("Layout settings: the defaults are the page options as they were", "[notation]") {
    // A15: a song without settings lays out as before, but for the width of
    // its measures (ADR-0505).
    PageLayoutOptions before = pageOptions(kA4, 1.75, 15.0);
    before.density = 4.0 / 3.0;
    CHECK(pageOptions(LayoutSettings{}) == before);
    const Song song = eighths(24);
    before.credits = false;
    CHECK(laidOut(song, LayoutSettings{}) == layoutPages(song, allStaves(song), bravura(), before));
}

TEST_CASE("Layout settings: paper, staff space and margin give the page in staff spaces",
          "[notation]") {
    const PageLayoutOptions options = pageOptions(LayoutSettings{
        .paperWidth = 300.0, .paperHeight = 200.0, .staffSpace = 2.0, .margin = 10.0});
    CHECK_THAT(options.width, WithinAbs(150.0, 1e-9));
    CHECK_THAT(options.height, WithinAbs(100.0, 1e-9));
    CHECK_THAT(options.margin, WithinAbs(5.0, 1e-9));

    // A wider margin: systems start further in and are narrower.
    const Song song = eighths(24);
    const auto wide = systemsOf(laidOut(song, LayoutSettings{.margin = 30.0}));
    const auto usual = systemsOf(laidOut(song, LayoutSettings{}));
    CHECK_THAT(wide.front().x, WithinAbs(30.0 / 1.75, 1e-9));
    CHECK(wide.front().width < usual.front().width);
    CHECK(wide.size() >= usual.size());
}

TEST_CASE("Layout settings: density widens or narrows the ideal spaces, never under the ink",
          "[notation]") {
    const Song song = eighths(4);
    const double usual = naturalWidth(song, LayoutSettings{});
    const double loose = naturalWidth(song, LayoutSettings{.density = 150});
    const double tight = naturalWidth(song, LayoutSettings{.density = 70});
    CHECK(loose > usual);
    // None set is 100 %, where a quarter note, 3 staff spaces ideally, has 4
    // (ADR-0505).
    CHECK(naturalWidth(song, LayoutSettings{.density = 100}) == usual);
    CHECK_THAT(pageOptions(LayoutSettings{}).density * 3.0, WithinAbs(4.0, 1e-9));
    CHECK(tight < usual);

    // However tight, noteheads keep apart: each column of a measure starts
    // after the one before ends.
    PageLayoutOptions options = pageOptions(LayoutSettings{.density = 70});
    options.credits = false;
    const auto pages = layoutPages(song, allStaves(song), bravura(), options);
    const SystemBox& first = pages.front().systems.front();
    std::vector<double> heads;
    for (const auto& glyph : pages.front().glyphs) {
        if (glyph.role == ghostnote::notation::Role::Notehead &&
            glyph.measure < first.measureCount) {
            heads.push_back(glyph.origin.x);
        }
    }
    REQUIRE(heads.size() >= 8);
    std::ranges::sort(heads);
    for (std::size_t i = 1; i < heads.size(); ++i) {
        CHECK(heads[i] - heads[i - 1] > 1.0); // a notehead is about 1.2 spaces wide
    }
}

TEST_CASE("Layout settings: the least distances between staves and systems", "[notation]") {
    const Song song = eighths(24, 2);
    const auto staffGap = [](const std::vector<DisplayList>& pages) {
        const auto& staves = pages.front().staves;
        REQUIRE(staves.size() >= 2);
        return staves[1].y - staves[0].y;
    };
    const auto systemGap = [](const std::vector<DisplayList>& pages) {
        const auto& systems = pages.front().systems;
        REQUIRE(systems.size() >= 2);
        return systems[1].y - systems[0].y;
    };
    // On a page as long as the music, nothing spreads the systems.
    const auto endless = [&](LayoutSettings settings) {
        PageLayoutOptions options = pageOptions(settings);
        options.credits = false;
        options.height = 0.0;
        return layoutPages(song, allStaves(song), bravura(), options);
    };
    const auto usual = endless(LayoutSettings{});
    const auto apart = endless(LayoutSettings{.staffDistance = 12.0, .systemDistance = 16.0});
    CHECK(staffGap(apart) >= 4.0 + 12.0 - 1e-9);
    CHECK(staffGap(apart) > staffGap(usual));
    CHECK(systemGap(apart) > systemGap(usual) + 8.0);

    // The ink gaps keep ink apart however close the lines may come.
    const auto inked = endless(LayoutSettings{.staffDistance = 0.0, .staffInkGap = 6.0});
    CHECK(staffGap(inked) > staffGap(endless(LayoutSettings{.staffDistance = 0.0})));
}

TEST_CASE("Layout settings: the last system's fill", "[notation]") {
    const Song song = eighths(13);
    const auto last = [&](double fill) {
        return systemsOf(laidOut(song, LayoutSettings{.lastSystemFill = fill})).back();
    };
    const auto first = systemsOf(laidOut(song, LayoutSettings{})).front();
    CHECK_THAT(last(0.0).width, WithinAbs(first.width, 1e-6)); // always stretched
    CHECK(last(1.0).width < first.width);                      // never stretched
}

TEST_CASE("Layout settings: a density that is not more than 0 is rejected", "[notation]") {
    const Song song = eighths(2);
    PageLayoutOptions options = pageOptions(kA4);
    options.density = 0.0;
    CHECK_THROWS_AS(layoutPages(song, allStaves(song), bravura(), options), std::invalid_argument);
}
