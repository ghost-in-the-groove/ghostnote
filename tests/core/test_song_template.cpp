// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/song_template.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace {

using namespace ghostnote::core;

Song makeRichSourceSong() {
    Song song;
    song.info() = SongInfo{
        .title = "Private Title",
        .subtitle = "Draft",
        .artist = "Example Artist",
        .album = "Private Album",
        .words = "Words",
        .music = "Music",
        .copyright = "Copyright",
        .transcriber = "Transcriber",
        .notes = "Notes",
    };
    song.setStartTempo(Tempo(132.0));
    LayoutSettings layout = song.layoutSettings();
    layout.margin = 20.0;
    song.setLayoutSettings(layout);

    Track guitar = Track::fromPreset(*findInstrumentPreset("electric-guitar"));
    guitar.setName("Lead Guitar");
    guitar.setShortName("Ld Gtr");
    guitar.setIcon("acoustic-guitar");
    guitar.setColour(Colour{0x22, 0x44, 0x88});
    guitar.setMix(TrackMix{.volume = 0.72, .pan = -0.35, .mute = false, .solo = true});
    guitar.setSends(TrackSends{.reverb = 0.25, .delay = 0.15});

    Track bass = Track::fromPreset(*findInstrumentPreset("electric-bass"));
    bass.setName("Fingered Bass");

    song.addTrack(guitar);
    song.addTrack(bass);
    song.appendMeasures(3);
    song.setRecording(RecordingAttachment{
        .path = "/Users/private/take1.wav",
        .volume = 0.85,
        .muted = false,
        .referenceA4Hz = 440.0,
        .syncPoints = {{.measure = 0, .recordingSeconds = 0.0},
                       {.measure = 2, .recordingSeconds = 4.0}},
    });

    song.measureHeader(0).keySignature = KeySignature(1, KeyMode::Major);
    song.measureHeader(0).timeSignature = TimeSignature(3, 4);
    song.measureHeader(0).section = "Intro";
    song.measureHeader(1).section = "Verse";
    song.measureHeader(1).tempoChanges = {{.offset = Fraction(0), .tempo = Tempo(140.0)}};
    song.measureHeader(2).timeSignature = TimeSignature(4, 4);

    song.setLoops({NamedLoop{.name = "Intro Loop", .first = 0, .last = 1}});
    song.setMeasureLayouts(LayoutScope::song(),
                           MeasureLayouts({MeasureLayout{.breakBefore = Break::System},
                                           MeasureLayout{}, MeasureLayout{}}));

    // Written music + repeat + mix/effect/rig automation extending to measure 2.
    Measure& g0 = song.track(0).staff(0).measure(0);
    g0.voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Quarter),
             .notes = {Note{.pitch = Pitch(Step::E, 0, 2), .position = FretPosition{6, 0}}},
             .chord = SharedOptional<ChordSymbol>(ChordSymbol{.name = "Em"})},
        Beat{.duration = Duration(NoteValue::Half),
             .notes = {Note{.pitch = Pitch(Step::B, 0, 2), .position = FretPosition{5, 2}}}},
    };
    song.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;
    song.track(0).staff(0).measure(2).clef = Clef::Treble;

    song.setMixChanges(
        0,
        {MixChange{
            .measure = 2, .offset = Fraction(0), .parameter = MixParameter::Volume, .value = 0.6}});

    Effect comp = Effect::of(EffectKind::Compressor);
    comp.changes = {{.measure = 2,
                     .offset = Fraction(0),
                     .parameter = CompressorParameter::kThreshold,
                     .value = -12.0}};
    song.setEffects(ChainPlace::ofTrack(0), {comp});

    Effect rev = Effect::of(EffectKind::Reverb);
    rev.changes = {
        {.measure = 2, .offset = Fraction(0), .parameter = ReverbParameter::kMix, .value = 50.0}};
    song.setEffects(ChainPlace::ofBus(Bus::Reverb), {rev});

    Rig rig = builtinRigs()[*findBuiltinRig("clean")].rig;
    rig.id = 1;
    const auto irAsset = Asset::make({1, 2, 3, 4}, AssetAbout{.kind = AssetKind::ImpulseResponse,
                                                              .extension = "wav",
                                                              .name = "Private Cabinet IR",
                                                              .author = "Owner",
                                                              .licence = "MIT"});
    rig.blocks.push_back(RigBlock{
        .id = rig.nextBlock++,
        .effect = Effect::of(EffectKind::Cabinet),
        .files = {irAsset},
    });
    rig.blocks.back().effect.changes = {{.measure = 2,
                                         .offset = Fraction(0),
                                         .parameter = CabinetParameter::kBlend,
                                         .value = 50.0}};
    song.setRigs(0, {rig});
    song.setRigChanges(0,
                       {RigChange{.measure = 2, .offset = Fraction(0), .rig = 1, .snapshot = 0}});

    return song;
}

} // namespace

TEST_CASE("Song template default extraction keeps setup and structure without identity or music",
          "[core][template]") {
    const Song source = makeRichSourceSong();
    const TemplateViewHints hints{.viewMode = TemplateViewMode::Continuous,
                                  .readingDirection = TemplateReadingDirection::Horizontal,
                                  .showNotation = false,
                                  .showTablature = true};

    const SongTemplate tmpl =
        extractSongTemplate(source, SongTemplateOptions{}, hints, "Rock Setup", "Standard band");

    CHECK(tmpl.formatVersion == kSongTemplateVersion);
    CHECK(tmpl.name == "Rock Setup");
    CHECK(tmpl.description == "Standard band");
    CHECK(tmpl.viewHints == hints);
    CHECK(validateSongTemplate(tmpl) == std::nullopt);
    CHECK(malformation(tmpl.song) == std::nullopt);

    // Document identity excluded.
    CHECK(tmpl.song.info() == SongInfo{});
    CHECK_FALSE(tmpl.song.recording().has_value());

    // Ensemble & score setup & structure preserved.
    REQUIRE(tmpl.song.trackCount() == 2);
    CHECK(tmpl.song.track(0).name() == "Lead Guitar");
    CHECK(tmpl.song.track(0).colour() == Colour{0x22, 0x44, 0x88});
    CHECK(tmpl.song.track(0).shortName() == "Ld Gtr");
    CHECK(tmpl.song.track(0).icon() == "acoustic-guitar");
    CHECK(tmpl.song.measureCount() == 3);
    CHECK(tmpl.song.startTempo().bpm() == 132.0);
    CHECK(tmpl.song.layoutSettings().margin == 20.0);
    CHECK(tmpl.song.measureHeader(0).section == "Intro");
    CHECK(tmpl.song.measureHeader(1).section == "Verse");
    CHECK(tmpl.song.measureHeader(0).timeSignature == TimeSignature(3, 4));
    CHECK(tmpl.song.loops().size() == 1);

    // Music and sound excluded by default.
    CHECK(tmpl.song.track(0).staff(0).measure(0).isEmpty());
    CHECK(tmpl.song.track(0).staff(0).measure(1).repeat == MeasureRepeat::None);
    CHECK(tmpl.song.track(0).effects().empty());
    CHECK(tmpl.song.track(0).rigs().empty());
    CHECK(tmpl.song.effects(ChainPlace::ofBus(Bus::Reverb)).empty());

    // Instantiation yields an independent valid song without mutating view hints.
    Song instance = instantiateSongTemplate(tmpl);
    CHECK(malformation(instance) == std::nullopt);
    instance.info().title = "My New Song";
    CHECK(tmpl.song.info() == SongInfo{});
    CHECK(tmpl.viewHints == hints);
}

TEST_CASE("Song template resolves dangling references across all 32 inclusion combinations",
          "[core][template]") {
    const Song source = makeRichSourceSong();
    const TemplateViewHints hints{.viewMode = TemplateViewMode::Continuous};

    for (unsigned mask = 0; mask < 32U; ++mask) {
        const SongTemplateOptions opts{
            .includeEnsemble = (mask & 1U) != 0U,
            .includeScoreSetup = (mask & 2U) != 0U,
            .includeStructure = (mask & 4U) != 0U,
            .includeSound = (mask & 8U) != 0U,
            .includeMusic = (mask & 16U) != 0U,
        };
        INFO("mask=" << mask);
        const SongTemplate tmpl = extractSongTemplate(source, opts, hints);
        CHECK(validateSongTemplate(tmpl) == std::nullopt);
        CHECK(malformation(tmpl.song) == std::nullopt);

        const Song instance = instantiateSongTemplate(tmpl);
        CHECK(malformation(instance) == std::nullopt);
        CHECK(instance.info() == SongInfo{});
        CHECK_FALSE(instance.recording().has_value());

        if (!opts.includeEnsemble) {
            CHECK(tmpl.song.trackCount() == 0);
        } else {
            CHECK(tmpl.song.trackCount() == 2);
            for (const Rig& rig : tmpl.song.track(0).rigs()) {
                for (const RigBlock& block : rig.blocks) {
                    for (const AssetRef& file : block.files) {
                        CHECK((!file || builtinCabinetOf(*file)));
                    }
                }
            }
        }
        if (!opts.includeStructure) {
            CHECK(tmpl.song.measureCount() == 1);
            CHECK(tmpl.song.loops().empty());
            if (opts.includeEnsemble) {
                CHECK(tmpl.song.track(0).mixChanges().empty());
                CHECK(tmpl.song.track(0).rigChanges().empty());
            }
        }
        if (!opts.includeScoreSetup) {
            CHECK(tmpl.viewHints == TemplateViewHints{});
            CHECK(tmpl.song.startTempo() == Tempo{});
        }
    }
}

TEST_CASE("Song template without score setup drops a tempo change past its 4/4 first measure",
          "[core][template]") {
    Song source = makeRichSourceSong();
    source.measureHeader(0).timeSignature = TimeSignature(7, 4);
    source.measureHeader(0).tempoChanges = {{.offset = Fraction(1, 2), .tempo = Tempo(90.0)},
                                            {.offset = Fraction(3, 2), .tempo = Tempo(80.0)}};
    const SongTemplate tmpl =
        extractSongTemplate(source, {.includeScoreSetup = false, .includeStructure = true});
    CHECK(validateSongTemplate(tmpl) == std::nullopt);
    CHECK(tmpl.song.measureHeader(0).tempoChanges.size() == 1);
}

TEST_CASE("Song template validation rejects wrong version, identity leaks, and rig files",
          "[core][template]") {
    const Song source = makeRichSourceSong();
    SongTemplate valid = extractSongTemplate(source);
    REQUIRE(validateSongTemplate(valid) == std::nullopt);

    {
        SongTemplate badVersion = valid;
        badVersion.formatVersion = 99;
        CHECK(validateSongTemplate(badVersion).has_value());
    }
    {
        SongTemplate leakyInfo = valid;
        leakyInfo.song.info().title = "Leaked Title";
        CHECK(validateSongTemplate(leakyInfo).has_value());
    }
    {
        SongTemplate leakyRec = valid;
        leakyRec.song.setRecording(RecordingAttachment{.path = "/private/take.wav"});
        CHECK(validateSongTemplate(leakyRec).has_value());
    }
    {
        SongTemplate withFiles =
            extractSongTemplate(source, {.includeEnsemble = true, .includeSound = true});
        REQUIRE_FALSE(withFiles.song.track(0).rigs().empty());
        // The cabinet block's file was stripped and the block bypassed.
        const Rig& rig = withFiles.song.track(0).rigs().front();
        CHECK(rig.blocks.back().files.empty());
        CHECK(rig.blocks.back().effect.bypassed);

        // Manually re-attaching a file fails template validation.
        const auto irAsset =
            Asset::make({1, 2, 3, 4}, AssetAbout{.kind = AssetKind::ImpulseResponse,
                                                 .extension = "wav",
                                                 .name = "Manual IR",
                                                 .author = "Owner",
                                                 .licence = "MIT"});
        std::vector<Rig> modified = withFiles.song.track(0).rigs();
        modified[0].blocks.back().files = {irAsset};
        withFiles.song.setRigs(0, std::move(modified));
        CHECK(validateSongTemplate(withFiles).has_value());
    }
}
