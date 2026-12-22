// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/gp_bank.hpp>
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
