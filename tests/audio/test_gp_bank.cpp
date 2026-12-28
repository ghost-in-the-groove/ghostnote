// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/gp_bank.hpp>
#include <ghostnote/audio/gp_resolver.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/audio/sound_level.hpp>
#include <ghostnote/core/instrument.hpp>

#include "../temporary_path.hpp"
#include "gp_archive.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace {
namespace audio = ghostnote::audio;
namespace fs = std::filesystem;
using audio::test::archive;
using audio::test::kMap;
using audio::test::put;
using audio::test::recordedNote;

// A bank whose every sound is mono: a steady level while a key is held.
class SteadyBank final : public audio::SoundBank {
public:
    [[nodiscard]] std::unique_ptr<audio::TrackSound>
    make(const ghostnote::core::Instrument& /*instrument*/, double /*rate*/,
         bool /*driven*/) const override {
        return std::make_unique<Steady>();
    }
    [[nodiscard]] audio::SoundChoice
    choose(const ghostnote::core::Instrument& /*instrument*/) const override {
        return {.name = "steady", .sources = {this}};
    }

private:
    class Steady final : public audio::InstrumentSound {
    public:
        void noteOn(audio::NoteStrike /*note*/) noexcept override { ++held_; }
        void noteOff(audio::NoteRef /*note*/) noexcept override { held_ = std::max(held_ - 1, 0); }
        void glide(audio::NoteRef /*note*/, double /*cents*/,
                   double /*seconds*/) noexcept override {}
        void releaseAll() noexcept override { held_ = 0; }
        void reset() noexcept override { held_ = 0; }
        void setLevel(float /*gain*/) noexcept override {}
        void render(std::span<float> out) noexcept override {
            for (float& sample : out) {
                sample += 0.5f * static_cast<float>(held_);
            }
        }
        [[nodiscard]] std::size_t activeVoices() const noexcept override {
            return static_cast<std::size_t>(held_);
        }

    private:
        int held_ = 0;
    };
};

TEST_CASE("GP bank: a local instrument plays without extracting or keeping its files open",
          "[audio][gpbank]") {
    audio::BankLoader loader;
    const auto folder = ghostnote::testing::temporaryPath("gp-local");
    const ghostnote::testing::RemovedAfter cleanup(folder);
    fs::create_directories(folder);
    const auto path = folder / "Original.GP7BANK";
    const std::string recording = recordedNote(folder);
    SECTION("A kick drum uses the pedal hit at every pitch") {
        put(path, archive(R"(<SoundBank type="kickDrum"><SamplesTree>
<Node class="pedal"><Node class="hit"><Samples>
<Sample midi="-1"><Wave file="note.ogg"/></Sample>
</Samples></Node></Node></SamplesTree></SoundBank>)",
                          recording));
        const auto kick = audio::openSampleBank(path, loader);
        REQUIRE(kick);
        const auto& hits = (*kick)->program().regions;
        REQUIRE(hits.size() == 1);
        CHECK(hits.front().loopMode == audio::SfzLoopMode::OneShot);
        CHECK(hits.front().pitchKeytrack == 0);
        CHECK(hits.front().loKey == 0);
        CHECK(hits.front().hiKey == 127);
        const auto set = folder / "kit.json";
        put(set,
            R"({"id":"Drumkit-Master","soundbanks":[{"element":"Kick Drum","soundbank":"Original"},{"element":"Snare","soundbank":"../external"}]})");
        audio::LibraryScan scan;
        scan.entries.push_back({path, "gp7bank"});
        scan.sets.push_back(set);
        const audio::GpCatalog catalog(scan);
        const ghostnote::core::Instrument drums{.kind =
                                                    ghostnote::core::InstrumentKind::Percussion};
        const auto choice = catalog.choose(drums);
        REQUIRE(choice.kit);
        auto kit = catalog.open(choice, loader);
        REQUIRE(kit);
        CHECK((*kit)->sampleCount() == 1);
        CHECK((*kit)->program().regions.size() == 2);
        auto voice = (*kit)->sound(drums, 44100);
        voice->noteOn({36, 100});
        std::array<float, 256> left{}, right{};
        voice->renderStereo(left, right);
        CHECK(std::ranges::any_of(left, [](float v) { return std::abs(v) > 0.001f; }));
        CHECK(left == right);
        ghostnote::core::Song song;
        song.addTrack(ghostnote::core::Track(
            "Kit", drums, {ghostnote::core::Staff(ghostnote::core::Clef::Percussion)}));
        auto assigned = audio::resolveGpSounds(song, scan, {}, loader);
        REQUIRE(assigned.sampleBytes == (*kit)->sampleBytes());
        // What to keep while another song plays: the instrument, not a copy.
        REQUIRE(assigned.instruments.size() == 1);
        CHECK(assigned.instruments.front() == *kit);
        // The kit plays it, with what a hit it has no recording of goes to.
        const audio::SoundChoice played = assigned.bank->choose(drums);
        CHECK(played.reason == audio::SoundReason::Own);
        CHECK(played.name == (*kit)->name());
        CHECK(played.sources.size() > 1);
        // As loud with levels of the track's own: they are not measured, and
        // the kit is still the one it plays.
        const auto peakOf = [&](const ghostnote::core::Instrument& instrument) {
            ghostnote::core::Song one;
            one.addTrack(ghostnote::core::Track(
                "Kit", instrument, {ghostnote::core::Staff(ghostnote::core::Clef::Percussion)}));
            const auto kick =
                audio::levelledBank(audio::resolveGpSounds(one, scan, {}, loader).bank)
                    ->sound(instrument, 44100);
            kick->noteOn({36, 100});
            std::array<float, 256> l{}, r{};
            kick->renderStereo(l, r);
            return std::abs(std::ranges::max(l, {}, [](float v) { return std::abs(v); }));
        };
        const float plain = peakOf(drums);
        CHECK(plain != 0.0f);
        ghostnote::core::DrumKit own;
        own.levels.back().volume = 90;
        auto levelled = drums;
        levelled.kit = ghostnote::core::SharedOptional(own);
        CHECK(peakOf(levelled) == plain);
        // One that does not open leaves the track to the bank below, and says so.
        fs::remove(path);
        const auto without = audio::resolveGpSounds(song, scan, {}, loader).bank->choose(drums);
        CHECK(without.reason == audio::SoundReason::Unavailable);
        CHECK_FALSE(without.detail.empty());
        CHECK(without.origin == audio::SoundOrigin::Builtin);
        CHECK(without.name == "drums");
        put(path, archive(R"(<SoundBank type="kickDrum"><SamplesTree>
<Node class="pedal"><Node class="hit"><Samples>
<Sample midi="-1"><Wave file="note.ogg"/></Sample>
</Samples></Node></Node></SamplesTree></SoundBank>)",
                          recording));
        auto part = assigned.bank->sound(drums, 44100);
        part->noteOn({38, 100});
        std::array<float, 256> snare{};
        part->render(snare);
        CHECK(std::ranges::any_of(snare, [](float v) { return std::abs(v) > 0.001f; }));
        // A hit the kit leaves to a mono bank is in the middle, not on the left.
        const auto over =
            audio::resolveGpSounds(song, scan, std::make_shared<SteadyBank>(), loader);
        auto mixed = over.bank->sound(drums, 44100);
        REQUIRE(mixed->stereo());
        mixed->noteOn({38, 100});
        left.fill(0.0f);
        right.fill(0.0f);
        mixed->renderStereo(left, right);
        CHECK(std::ranges::all_of(left, [](float v) { return v == 0.25f; }));
        CHECK(left == right);
    }
    SECTION("A body tap without a set can occupy any key on its own track") {
        const auto tap = folder / "Golpe-Percu.gp7bank";
        put(tap, archive(R"(<SoundBank type="unpitched"><SamplesTree>
<Node class="thumb"><Node class="hit"><Node class="body"><Samples>
<Sample midi="-1" string="-1"><Wave file="note.ogg"/></Sample></Samples></Node></Node></Node>
</SamplesTree></SoundBank>)",
                         recording));
        audio::LibraryScan scan;
        scan.entries.push_back({tap, "gp7bank"});
        const audio::GpCatalog catalog(scan);
        const auto choice =
            catalog.choose({.name = "Golpe", .kind = ghostnote::core::InstrumentKind::Percussion});
        REQUIRE(choice.kit);
        const auto kit = catalog.open(choice, loader);
        REQUIRE(kit);
        CHECK((*kit)->sampleCount() == 1);
        CHECK((*kit)->program().regions.size() == 128);
    }
    SECTION("Duplicate set names distinguish a synth lead and a solo flute") {
        audio::LibraryScan scan;
        for (const std::string id : {"Flute-Lead", "Flute-Solo"}) {
            scan.entries.push_back({folder / (id + ".gp7bank"), "gp7bank"});
            const auto set = folder / (id + ".json");
            put(set, "{\"id\":\"" + id +
                         "\",\"name\":\"Flute\",\"soundbanks\":[{\"element\":\"Pitched\","
                         "\"soundbank\":\"" +
                         id + "\"}]}");
            scan.sets.push_back(set);
        }
        const audio::GpCatalog catalog(scan);
        CHECK(catalog.choose({.name = "Flute", .midiProgram = 73}).id == "Flute-Solo");
        CHECK(catalog.choose({.name = "Flute", .midiProgram = 83}).id == "Flute-Lead");
    }
    SECTION("Recorded attacks stay distinct even if they reuse one recording") {
        put(path, archive(R"(<SoundBank type="electricBass" tuning="40"><SamplesTree>
<Node class="finger"><Samples><Sample midi="40" string="1"><Wave file="note.ogg"/></Sample></Samples></Node>
<Node class="slap"><Samples><Sample midi="40" string="1"><Wave file="note.ogg" gain="-2"/></Sample></Samples></Node>
<Node class="pop"><Samples><Sample midi="40" string="1"><Wave file="note.ogg" gain="-3"/></Sample></Samples></Node>
<Node class="harmonic"><Samples><Sample midi="52" string="1"><Wave file="note.ogg" gain="-4"/></Sample></Samples></Node>
</SamplesTree></SoundBank>)",
                          recording));
        auto bank = audio::openSampleBank(path, loader);
        REQUIRE(bank);
        CHECK((*bank)->sampleCount() == 1);
        CHECK((*bank)->program().regions.size() == 8);
        CHECK((*bank)->program().defaultAttack == audio::Attack::Finger);
        CHECK(std::ranges::any_of((*bank)->program().regions, [](const auto& region) {
            return region.attack == audio::Attack::Harmonic && region.keyCenter == 52;
        }));
    }
    SECTION("A fretted instrument selects just one attack for each string") {
        put(path, archive(kMap, recording));
        const auto bank = audio::openSampleBank(path, loader);
        INFO((bank ? std::string{} : bank.error()));
        REQUIRE(bank);
        CHECK((*bank)->sampleCount() == 1);
        CHECK((*bank)->name() == "Original");
        CHECK(fs::remove(path));
        CHECK(fs::is_empty(folder));
        const auto sound = (*bank)->sound(
            {.kind = ghostnote::core::InstrumentKind::Fretted, .midiProgram = 27}, 44100);
        for (const int string : {0, 1, 2, 7}) {
            sound->reset();
            sound->noteOn({45, 96, audio::Touch::Normal, string});
            std::array<float, 1024> out{};
            sound->render(out);
            CHECK(std::ranges::any_of(out, [](float x) { return std::abs(x) > 0.001f; }));
            CHECK(sound->activeVoices() == 1);
        }
        const auto& regions = (*bank)->program().regions;
        CHECK(std::ranges::any_of(regions, [](const auto& r) {
            return r.hiVel < 127 && r.volume == -3 && !r.ccRanges.empty() &&
                   r.ccRanges.front().lo == 1;
        }));
    }
}

TEST_CASE("GP bank: an instrument that did not fit beside another song's opens once those are gone",
          "[audio][gpbank]") {
    using ghostnote::core::Instrument;
    using ghostnote::core::InstrumentKind;
    const auto folder = ghostnote::testing::temporaryPath("gp-crowded");
    const ghostnote::testing::RemovedAfter cleanup(folder);
    fs::create_directories(folder);
    const std::string recording = recordedNote(folder);
    audio::LibraryScan scan;
    for (const char* name : {"Strat-Guitar.gp7bank", "Electric-Bass.gp7bank"}) {
        put(folder / name, archive(kMap, recording));
        scan.entries.push_back({folder / name, "gp7bank"});
    }
    const auto songOn = [](int program) {
        ghostnote::core::Song song;
        song.addTrack(ghostnote::core::Track(
            "Track", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = program},
            {ghostnote::core::Staff(ghostnote::core::Clef::Treble8vb,
                                    ghostnote::core::Tuning::preset("guitar"))}));
        return song;
    };
    const ghostnote::core::Song guitar = songOn(27);
    const ghostnote::core::Song bass = songOn(33);
    std::size_t bytes = 0;
    {
        audio::BankLoader loader;
        bytes = audio::resolveGpSounds(guitar, scan, {}, loader).sampleBytes;
        REQUIRE(bytes > 0);
    }

    audio::BankLoader loader(bytes + bytes / 2);
    std::optional before = audio::resolveGpSounds(guitar, scan, {}, loader);
    REQUIRE(before->sampleBytes == bytes);
    CHECK(before->crowdedBy.empty());
    auto played = before->bank->sound(guitar.track(0).instrument(), 44100);

    const auto refused = audio::resolveGpSounds(bass, scan, {}, loader);
    CHECK(refused.instruments.empty());
    REQUIRE(refused.routes.size() == 1);
    CHECK(refused.routes.front().choice.method == "fallback");
    REQUIRE(refused.crowdedBy.size() == 1);

    // A sound still made of its samples holds them, whoever let the
    // instrument go.
    before.reset();
    CHECK_FALSE(refused.crowdedBy.front().expired());
    CHECK(loader.memory().used() == bytes);
    CHECK(audio::resolveGpSounds(bass, scan, {}, loader).crowdedBy.size() == 1);
    played.reset();
    CHECK(refused.crowdedBy.front().expired());
    const auto after = audio::resolveGpSounds(bass, scan, {}, loader);
    CHECK(after.sampleBytes == bytes);
    CHECK(after.crowdedBy.empty());

    // One too large by itself waits for no one.
    audio::BankLoader small(bytes / 2);
    const auto never = audio::resolveGpSounds(bass, scan, {}, small);
    CHECK(never.instruments.empty());
    CHECK(never.crowdedBy.empty());
}

TEST_CASE("GP bank: MIDI export keeps the layer without parsing it as SFZ", "[audio][gpbank]") {
    const std::array layers{
        audio::SfzLayerSpec{.path = "absent.GP7BANK", .tracks = audio::SfzTracks::Guitars}};
    const auto libraries = audio::readSfzLibraries(layers);
    REQUIRE(libraries);
    REQUIRE(libraries->size() == 1);
    CHECK(libraries->front().tracks == audio::SfzTracks::Guitars);
    CHECK(libraries->front().techniques.of(ghostnote::core::Technique::Plain).keyswitch == -1);
}

TEST_CASE("GP bank: unsupported or broken archives never read external samples",
          "[audio][gpbank]") {
    audio::BankLoader loader;
    const auto path = ghostnote::testing::temporaryPath("invalid.gp7bank");
    const ghostnote::testing::RemovedAfter cleanup(path);
    auto invalid = archive(kMap, "OggS");
    invalid[9] = static_cast<char>(2);
    put(path, invalid);
    CHECK_FALSE(audio::openSampleBank(path, loader));
    put(path, archive(kMap, "OggS"));
    CHECK_FALSE(audio::openSampleBank(path, loader));
    put(path, archive("<SoundBank/>", "OggS"));
    CHECK_FALSE(audio::openSampleBank(path, loader));
    invalid = archive(kMap, "OggS");
    invalid[25] = 0;
    put(path, invalid);
    CHECK_FALSE(audio::openSampleBank(path, loader));
    put(path, archive(R"(<SoundBank><SamplesTree><Node class="key"><Samples>
<Sample midi="60"><Wave file="../note.ogg"/></Sample></Samples></Node></SamplesTree></SoundBank>)",
                      "OggS"));
    CHECK_FALSE(audio::openSampleBank(path, loader));
}
} // namespace
