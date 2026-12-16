// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song_templates.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace {

using ghostnote::core::builtInSongTemplate;
using ghostnote::core::builtInSongTemplateIds;
using ghostnote::core::builtInSongTemplateSummaries;
using ghostnote::core::Clef;
using ghostnote::core::createSongFromBuiltInTemplate;
using ghostnote::core::InstrumentKind;
using ghostnote::core::malformation;
using ghostnote::core::Song;
using ghostnote::core::SongTemplate;
using ghostnote::core::Tuning;
using ghostnote::core::validateSongTemplate;

} // namespace

TEST_CASE("All 11 built-in song templates are valid and previewable", "[song_templates][core]") {
    const auto ids = builtInSongTemplateIds();
    REQUIRE(ids.size() == 11);

    const std::vector<std::string_view> expected{
        "blank-score", "solo-guitar", "classical-guitar", "guitar-and-voice",
        "bass",        "piano",       "guitar-duo",       "rock-band",
        "metal-band",  "jazz-trio",   "string-quartet",
    };
    for (const std::string_view expectedId : expected) {
        REQUIRE(std::ranges::find(ids, expectedId) != ids.end());
    }

    const auto summaries = builtInSongTemplateSummaries();
    REQUIRE(summaries.size() == ids.size());

    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto tmpl = builtInSongTemplate(ids[i]);
        CAPTURE(ids[i]);
        REQUIRE(tmpl.has_value());
        REQUIRE(validateSongTemplate(*tmpl) == std::nullopt);
        REQUIRE(malformation(tmpl->song) == std::nullopt);
        REQUIRE(summaries[i].id == ids[i]);
        REQUIRE(summaries[i].trackCount == tmpl->song.trackCount());
        REQUIRE(summaries[i].measureCount == tmpl->song.measureCount());
    }
    REQUIRE(!builtInSongTemplate("non-existent-template").has_value());
}

TEST_CASE("Built-in song templates match instrumentation, tunings, sections and independence",
          "[song_templates][core]") {
    SECTION("Rock band sections sum across the full structure") {
        const auto rock = builtInSongTemplate("rock-band");
        REQUIRE(rock.has_value());
        const auto summary = summarizeSongTemplate(*rock);
        REQUIRE(summary.trackCount == 4);
        REQUIRE(summary.measureCount == 32);
        REQUIRE(summary.sections.size() == 5);
        REQUIRE(summary.sections[0].name == "Intro");
        REQUIRE(summary.sections[0].measureCount == 4);
        REQUIRE(summary.sections[1].name == "Verse");
        REQUIRE(summary.sections[1].measureCount == 8);
        REQUIRE(rock->song.track(3).instrument().kind == InstrumentKind::Percussion);
    }

    SECTION("Metal band uses drop D and 5-string bass") {
        const auto metal = createSongFromBuiltInTemplate("metal-band");
        REQUIRE(metal.has_value());
        REQUIRE(metal->trackCount() == 4);
        REQUIRE(metal->track(0).staff(0).tuning() == Tuning::preset("guitar-drop-d"));
        REQUIRE(metal->track(2).staff(0).tuning() == Tuning::preset("bass-5"));
    }

    SECTION("Piano has a grand staff and classical guitar keeps treble-8vb 3/4") {
        const auto piano = createSongFromBuiltInTemplate("piano");
        REQUIRE(piano.has_value());
        REQUIRE(piano->track(0).staffCount() == 2);
        REQUIRE(piano->track(0).staff(0).clef() == Clef::Treble);
        REQUIRE(piano->track(0).staff(1).clef() == Clef::Bass);

        const auto classical = createSongFromBuiltInTemplate("classical-guitar");
        REQUIRE(classical.has_value());
        REQUIRE(classical->measureHeader(0).timeSignature.toString() == "3/4");
    }

    SECTION("Instantiated songs have no document identity and edits do not mutate presets") {
        std::optional<Song> first = createSongFromBuiltInTemplate("guitar-duo");
        REQUIRE(first.has_value());
        REQUIRE(first->info().title.empty());
        REQUIRE(first->info().artist.empty());
        first->info().title = "Custom Draft";
        first->track(0).setName("Renamed Track");

        const auto second = createSongFromBuiltInTemplate("guitar-duo");
        REQUIRE(second.has_value());
        REQUIRE(second->info().title.empty());
        REQUIRE(second->track(0).name() == "Lead Guitar");
    }
}
