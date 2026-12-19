// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/personal_templates.hpp>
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

TEST_CASE("PersonalTemplateLibrary manages personal templates beside read-only built-ins",
          "[song_templates][personal_templates][core]") {
    using ghostnote::core::Asset;
    using ghostnote::core::AssetAbout;
    using ghostnote::core::AssetKind;
    using ghostnote::core::builtinRigs;
    using ghostnote::core::Colour;
    using ghostnote::core::findBuiltinRig;
    using ghostnote::core::findInstrumentPreset;
    using ghostnote::core::MeasureRepeat;
    using ghostnote::core::PersonalLibraryError;
    using ghostnote::core::PersonalTemplateLibrary;
    using ghostnote::core::Rig;
    using ghostnote::core::RigBlock;
    using ghostnote::core::SongTemplateOptions;
    using ghostnote::core::TemplateReadingDirection;
    using ghostnote::core::TemplateViewHints;
    using ghostnote::core::TemplateViewMode;
    using ghostnote::core::Track;

    Song source;
    source.info().title = "Walkthrough Song";
    source.info().artist = "Player";
    Track lead = Track::fromPreset(*findInstrumentPreset("electric-guitar"));
    lead.setName("Lead Drop D");
    lead.setColour(Colour{0x33, 0x66, 0x99});
    lead.staff(0).setTuning(Tuning::preset("guitar-drop-d"), 0);
    Rig rig = builtinRigs()[*findBuiltinRig("clean")].rig;
    rig.id = 1;
    const auto customIr = Asset::make({1, 2, 3, 4}, AssetAbout{.kind = AssetKind::ImpulseResponse,
                                                               .extension = "wav",
                                                               .name = "Studio 4x12 IR",
                                                               .author = "Player",
                                                               .licence = "CC0-1.0"});
    rig.blocks.push_back(
        RigBlock{.id = rig.nextBlock++,
                 .effect = ghostnote::core::Effect::of(ghostnote::core::EffectKind::Cabinet),
                 .files = {customIr}});
    source.addTrack(std::move(lead));
    Track bass = Track::fromPreset(*findInstrumentPreset("electric-bass"));
    bass.setName("Bass");
    source.addTrack(std::move(bass));
    source.setRigs(0, {rig});
    source.appendMeasures(7);
    source.measureHeader(0).section = "Intro";
    source.measureHeader(4).section = "Verse";

    // Add music that should stay in `source` when includeMusic == false.
    source.track(0).staff(0).measure(0).voices[0].beats.push_back(ghostnote::core::Beat{
        .duration = ghostnote::core::Duration(ghostnote::core::NoteValue::Quarter),
        .notes = {ghostnote::core::Note{
            .pitch = ghostnote::core::Pitch(ghostnote::core::Step::D, 0, 2)}}});

    PersonalTemplateLibrary library;
    const SongTemplateOptions opts{.includeEnsemble = true,
                                   .includeScoreSetup = true,
                                   .includeStructure = true,
                                   .includeSound = true,
                                   .includeMusic = false};
    const TemplateViewHints hints{.viewMode = TemplateViewMode::Continuous,
                                  .readingDirection = TemplateReadingDirection::Horizontal,
                                  .showNotation = false,
                                  .showTablature = true};

    const auto saved =
        library.saveFromSong(source, "Drop D Rig Setup", opts, hints, "Guitars + bass");
    REQUIRE(saved.ok);
    REQUIRE(saved.entry.has_value());
    REQUIRE(!saved.entry->warnings.empty());
    REQUIRE(!saved.entry->tmpl.missingSounds.empty());
    REQUIRE(source.info().title == "Walkthrough Song");
    REQUIRE(!source.track(0).staff(0).measure(0).isEmpty());

    const std::string savedId = saved.entry->tmpl.id;
    REQUIRE(library.allSummaries().size() == 12);
    REQUIRE(library.personalSummaries().size() == 1);
    REQUIRE(!library.personalSummaries().front().builtIn);

    // Duplicate a built-in template into an editable personal template.
    const auto dup = library.duplicate("rock-band");
    REQUIRE(dup.ok);
    REQUIRE(dup.entry.has_value());
    REQUIRE(dup.entry->tmpl.name == "Rock Band (Copy)");
    REQUIRE(library.personalTemplates().size() == 2);

    // Built-in templates remain read-only.
    REQUIRE(library.rename("rock-band", "Custom Rock").error ==
            PersonalLibraryError::BuiltInReadOnly);
    REQUIRE(library.remove("rock-band").error == PersonalLibraryError::BuiltInReadOnly);
    REQUIRE(library.replaceFromSong("rock-band", source, opts, hints, "", true).error ==
            PersonalLibraryError::BuiltInReadOnly);
    REQUIRE(library.saveFromSong(source, "Rock Band").error ==
            PersonalLibraryError::BuiltInReadOnly);

    // Overwriting by name requires confirmation.
    const auto needsConfirm =
        library.saveFromSong(source, "Drop D Rig Setup", opts, hints, "Updated", false);
    REQUIRE(!needsConfirm.ok);
    REQUIRE(needsConfirm.error == PersonalLibraryError::ConfirmationRequired);
    REQUIRE(needsConfirm.conflictingId == savedId);

    const auto confirmed =
        library.saveFromSong(source, "Drop D Rig Setup", opts, hints, "Updated", true);
    REQUIRE(confirmed.ok);
    REQUIRE(confirmed.entry->tmpl.id == savedId);
    REQUIRE(confirmed.entry->tmpl.description == "Updated");

    // Rename, instantiate two independent songs, mutate one, verify the other + template intact.
    const auto renamed = library.rename(savedId, "Drop D Studio");
    REQUIRE(renamed.ok);
    REQUIRE(renamed.entry->tmpl.name == "Drop D Studio");

    auto songA = library.instantiate(savedId);
    auto songB = library.instantiate(savedId);
    REQUIRE(songA.has_value());
    REQUIRE(songB.has_value());
    songA->info().title = "Mutated Song A";
    songA->track(0).setName("Changed Track");
    songA->track(0).staff(0).setTuning(Tuning::standardGuitar(), 0);

    REQUIRE(songB->info().title.empty());
    REQUIRE(songB->track(0).name() == "Lead Drop D");
    REQUIRE(songB->track(0).staff(0).tuning() == Tuning::preset("guitar-drop-d"));
    const auto stored = library.findPersonalById(savedId);
    REQUIRE(stored.has_value());
    REQUIRE(stored->tmpl.song.track(0).name() == "Lead Drop D");

    // Remove the duplicated copy and original personal template.
    REQUIRE(library.remove(dup.entry->tmpl.id).ok);
    REQUIRE(library.remove(savedId).ok);
    REQUIRE(library.personalTemplates().empty());
}
