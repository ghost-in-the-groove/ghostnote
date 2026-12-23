// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/gp_bank.hpp>
#include <ghostnote/audio/gp_resolver.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/core/instrument.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {
namespace audio = ghostnote::audio;
namespace fs = std::filesystem;

void appendNumber(std::string& data, std::size_t n, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) {
        data.push_back(static_cast<char>(n & 255U));
        n >>= 8U;
    }
}

std::string archive(const std::string& xml, const std::string& audioData) {
    std::string header = "AMARCHIVE";
    const std::string mapName = "Samples.xml";
    const std::string sample = "note.ogg";
    const auto indexBytes = 26 + mapName.size() + sample.size();
    appendNumber(header, 1, 4);
    appendNumber(header, 2, 4);
    appendNumber(header, indexBytes, 4);
    appendNumber(header, 25, 4);
    appendNumber(header, 25 + indexBytes, 8);
    appendNumber(header, xml.size(), 4);
    header += mapName + '\0';
    appendNumber(header, 25 + indexBytes + xml.size(), 8);
    appendNumber(header, audioData.size(), 4);
    return header + sample + '\0' + xml + audioData;
}

const std::string kMap = R"(<SoundBank tuning="40 45"><SamplesTree>
<Node class="pick"><Node class="sustain"><Node class="down"><Samples>
<Sample midi="45" string="2" dynamic="p"><Wave file="note.ogg" pickup="bridge" gain="-3"/></Sample>
<Sample midi="45" string="2" dynamic="f"><Wave file="note.ogg" pickup="bridge" gain="-1"/></Sample>
<Sample midi="40" string="1" dynamic="f"><Wave file="note.ogg" pickup="bridge"/></Sample>
</Samples></Node></Node></Node></SamplesTree></SoundBank>)";

void put(const fs::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(out.good());
}

TEST_CASE("GP bank: a local instrument plays without extracting or keeping its files open",
          "[audio][gpbank]") {
    const auto folder = ghostnote::testing::temporaryPath("gp-local");
    const ghostnote::testing::RemovedAfter cleanup(folder);
    fs::create_directories(folder);
    const auto ogg = folder / "generated.ogg";
    {
        auto sink = audio::createAudioFile(
            ogg, {.format = audio::AudioFileFormat::OggVorbis, .sampleRate = 44100, .channels = 1},
            4410);
        REQUIRE(sink);
        std::array<float, 4410> wave{};
        for (std::size_t i = 0; i < wave.size(); ++i) {
            wave[i] = static_cast<float>(std::sin(static_cast<double>(i) * 0.07) * 0.25);
        }
        REQUIRE((*sink)->write(wave));
        REQUIRE((*sink)->finish());
    }
    const auto path = folder / "Original.GP7BANK";
    std::string recording;
    {
        std::ifstream in(ogg, std::ios::binary);
        recording.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>{});
    }
    fs::remove(ogg);
    SECTION("A kick drum uses the pedal hit at every pitch") {
        put(path, archive(R"(<SoundBank type="kickDrum"><SamplesTree>
<Node class="pedal"><Node class="hit"><Samples>
<Sample midi="-1"><Wave file="note.ogg"/></Sample>
</Samples></Node></Node></SamplesTree></SoundBank>)",
                          recording));
        const auto kick = audio::openSampleBank(path);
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
        auto kit = catalog.open(choice);
        REQUIRE(kit);
        CHECK((*kit)->sampleCount() == 1);
        CHECK((*kit)->program().regions.size() == 2);
        auto voice = (*kit)->sound(drums, 44100);
        voice->noteOn(36, 100, audio::Touch::Normal);
        std::array<float, 256> left{}, right{};
        voice->renderStereo(left, right);
        CHECK(std::ranges::any_of(left, [](float v) { return std::abs(v) > 0.001f; }));
        CHECK(left == right);
        ghostnote::core::Song song;
        song.addTrack(ghostnote::core::Track(
            "Kit", drums, {ghostnote::core::Staff(ghostnote::core::Clef::Percussion)}));
        auto assigned = audio::resolveGpSounds(song, scan, {});
        REQUIRE(assigned.sampleBytes == (*kit)->sampleBytes());
        auto part = assigned.bank->sound(drums, 44100);
        part->noteOn(38, 100, audio::Touch::Normal);
        std::array<float, 256> snare{};
        part->render(snare);
        CHECK(std::ranges::any_of(snare, [](float v) { return std::abs(v) > 0.001f; }));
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
        const auto kit = catalog.open(choice);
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
        auto bank = audio::openSampleBank(path);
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
        const auto bank = audio::openSampleBank(path);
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
            sound->noteOnString(45, 96, audio::Touch::Normal, string);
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

TEST_CASE("GP bank: MIDI export keeps the layer without parsing it as SFZ", "[audio][gpbank]") {
    const std::array layers{
        audio::SfzLayerSpec{.path = "absent.GP7BANK", .tracks = audio::SfzTracks::Guitars}};
    const auto libraries = audio::readSfzLibraries(layers);
    REQUIRE(libraries);
    REQUIRE(libraries->size() == 1);
    CHECK(libraries->front().tracks == audio::SfzTracks::Guitars);
    CHECK(libraries->front().techniques.plain.keyswitch == -1);
}

TEST_CASE("GP bank: unsupported or broken archives never read external samples",
          "[audio][gpbank]") {
    const auto path = ghostnote::testing::temporaryPath("invalid.gp7bank");
    const ghostnote::testing::RemovedAfter cleanup(path);
    auto invalid = archive(kMap, "OggS");
    invalid[9] = static_cast<char>(2);
    put(path, invalid);
    CHECK_FALSE(audio::openSampleBank(path));
    put(path, archive(kMap, "OggS"));
    CHECK_FALSE(audio::openSampleBank(path));
    put(path, archive("<SoundBank/>", "OggS"));
    CHECK_FALSE(audio::openSampleBank(path));
    invalid = archive(kMap, "OggS");
    invalid[25] = 0;
    put(path, invalid);
    CHECK_FALSE(audio::openSampleBank(path));
    put(path, archive(R"(<SoundBank><SamplesTree><Node class="key"><Samples>
<Sample midi="60"><Wave file="../note.ogg"/></Sample></Samples></Node></SamplesTree></SoundBank>)",
                      "OggS"));
    CHECK_FALSE(audio::openSampleBank(path));
}
} // namespace
