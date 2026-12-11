// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/colour.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

using ghostnote::core::Colour;
using ghostnote::core::Song;
using ghostnote::core::Track;
using ghostnote::core::trackColours;

namespace {

Song twoGuitars() {
    Song song;
    song.appendMeasures(1);
    for (int i = 0; i < 2; ++i) {
        song.addTrack(Track::fromPreset(*ghostnote::core::findInstrumentPreset("electric-guitar")));
    }
    return song;
}

std::vector<std::string> hexes(const Song& song) {
    std::vector<std::string> colours;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        colours.push_back(song.track(t).colour().hex());
    }
    return colours;
}

Song gp(const char* name) {
    auto imported = ghostnote::io::importGuitarProFile(std::filesystem::path(GHOSTNOTE_CORPUS_DIR) /
                                                       "gp" / name);
    if (!imported) {
        FAIL(imported.error().message);
    }
    return std::move(imported->song);
}

} // namespace

TEST_CASE("Track colours: a native file keeps each track's colour (ADR-0419)") {
    Song song = twoGuitars();
    song.track(1).setColour(Colour{.red = 0x12, .green = 0x34, .blue = 0x56});
    const std::string json = ghostnote::io::songToJson(song);
    CHECK(json.find(R"("colour":"#123456")") != std::string::npos);

    const auto read = ghostnote::io::decodeNative(ghostnote::io::encodeNative(song));
    REQUIRE(read);
    CHECK(hexes(*read) == hexes(song));
    CHECK(*read == song);
}

TEST_CASE("Track colours: a native track without one takes the next free colour (ADR-0419)") {
    std::string json = ghostnote::io::songToJson(twoGuitars());
    const std::string first = std::string(R"("colour":")") + trackColours()[0].hex() + "\",";
    const std::size_t at = json.find(first);
    REQUIRE(at != std::string::npos);
    json.erase(at, first.size());
    // The second track keeps its colour; the first takes the first one free.
    const auto read = ghostnote::io::songFromJson(json);
    REQUIRE(read);
    CHECK(hexes(*read) ==
          std::vector<std::string>{trackColours()[0].hex(), trackColours()[1].hex()});
}

TEST_CASE("Track colours: a native colour that is not #rrggbb is an error (ADR-0419)") {
    std::string json = ghostnote::io::songToJson(twoGuitars());
    const std::string first = trackColours()[0].hex();
    json.replace(json.find(first), first.size(), "teal");
    const auto read = ghostnote::io::songFromJson(json);
    REQUIRE_FALSE(read);
    CHECK(read.error().message == "tracks[0].colour: not a colour: teal");
}

TEST_CASE("Track colours: Guitar Pro's colours are kept when they tell the tracks apart "
          "(ADR-0419)") {
    // The corpus band (Guitar Pro 7) and quartet (Guitar Pro 4) give each track its own.
    const std::vector<std::string> chosen{"#2878c8", "#e6a028", "#c83c3c", "#50aa5a"};
    CHECK(hexes(gp("band.gp")) == chosen);
    CHECK(hexes(gp("quartet.gp4")) == chosen);
}

TEST_CASE("Track colours: Guitar Pro's one colour for every track gives way to the added "
          "tracks' colours (ADR-0419)") {
    // Both tracks of these files have Guitar Pro's colour for a new track.
    for (const char* name : {"fermatas.gp", "duet.gpx", "channel-effects-v5.gp5"}) {
        CAPTURE(name);
        const Song song = gp(name);
        REQUIRE(song.trackCount() >= 2);
        CHECK(song.track(0).colour() == trackColours()[0]);
        CHECK(song.track(1).colour() == trackColours()[1]);
    }
}
