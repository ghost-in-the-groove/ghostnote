// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/colour.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <stdexcept>

using ghostnote::core::changeTrackColour;
using ghostnote::core::Colour;
using ghostnote::core::nextTrackColour;
using ghostnote::core::Song;
using ghostnote::core::Track;
using ghostnote::core::trackColours;

namespace {

Track guitar() {
    return Track::fromPreset(*ghostnote::core::findInstrumentPreset("electric-guitar"));
}

} // namespace

TEST_CASE("Track colours: written and read as #rrggbb (ADR-0419)") {
    const Colour orange{.red = 0xe0, .green = 0x7b, .blue = 0x24};
    CHECK(orange.hex() == "#e07b24");
    CHECK(Colour::parse("#e07b24") == orange);
    CHECK(Colour::parse("E07B24") == orange);
    CHECK(Colour::parse("#000000") == Colour{});
    for (const char* wrong : {"", "#", "#e07b2", "#e07b245", "#e07b2g", "e07b24 ", "#-07b24"}) {
        CAPTURE(wrong);
        CHECK_FALSE(Colour::parse(wrong));
    }
}

TEST_CASE("Track colours: each track added takes a colour no other track has (ADR-0419)") {
    Song song;
    const auto colours = trackColours();
    REQUIRE(colours.size() == 12);
    CHECK_FALSE(guitar().hasColour());
    CHECK(guitar().colour() == colours[0]);

    song.addTrack(guitar());
    song.addTrack(guitar());
    CHECK(song.track(0).colour() == colours[0]);
    CHECK(song.track(1).colour() == colours[1]);
    CHECK(song.track(0).hasColour());

    // A track that has one keeps it, and the next takes the first free one.
    Track blue = guitar();
    blue.setColour(colours[4]);
    song.insertTrack(0, std::move(blue));
    CHECK(song.track(0).colour() == colours[4]);
    CHECK(nextTrackColour(song) == colours[2]);

    // Once every colour is taken, they come round again by the count.
    while (song.trackCount() < colours.size()) {
        song.addTrack(guitar());
    }
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (std::size_t other = t + 1; other < song.trackCount(); ++other) {
            CHECK(song.track(t).colour() != song.track(other).colour());
        }
    }
    CHECK(nextTrackColour(song) == colours[0]);
    song.addTrack(guitar());
    CHECK(nextTrackColour(song) == colours[1]);

    // A copy of a track keeps its colour.
    song.addTrack(song.track(3));
    CHECK(song.track(song.trackCount() - 1).colour() == song.track(3).colour());
}

TEST_CASE("Track colours: a colour change is one undo step (ADR-0419)") {
    Song song;
    song.addTrack(guitar());
    const Colour before = song.track(0).colour();
    const Colour violet{.red = 0x8a, .green = 0x62, .blue = 0xc9};

    CHECK(changeTrackColour(song, 0, before) == nullptr);
    CHECK_THROWS_AS(changeTrackColour(song, 1, violet), std::out_of_range);

    const auto change = changeTrackColour(song, 0, violet);
    REQUIRE(change != nullptr);
    CHECK(change->name() == "Change track colour");
    change->apply(song);
    CHECK(song.track(0).colour() == violet);
    // Neither the page nor the sound changes.
    CHECK_FALSE(change->changes().notation);
    CHECK_FALSE(change->changes().sound);
    change->revert(song);
    CHECK(song.track(0).colour() == before);
    change->apply(song);
    CHECK(song.track(0).colour() == violet);
}
