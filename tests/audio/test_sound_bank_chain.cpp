// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/instrument.hpp>

#include "../temporary_path.hpp"
#include "test_soundfont.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

using ghostnote::audio::builtinBank;
using ghostnote::audio::openSoundBankChain;
using ghostnote::audio::SfzBank;
using ghostnote::audio::SfzLayer;
using ghostnote::audio::SfzLayerSpec;
using ghostnote::audio::SfzTracks;
using ghostnote::audio::SoundBank;
using ghostnote::audio::SoundFont;
using ghostnote::audio::stackSoundBanks;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;

const Instrument kPiano{.name = "Piano", .kind = InstrumentKind::Keyboard, .midiProgram = 0};
const Instrument kGuitar{.name = "Guitar", .kind = InstrumentKind::Fretted, .midiProgram = 25};
const Instrument kBass{.name = "Bass", .kind = InstrumentKind::Fretted, .midiProgram = 33};
const Instrument kDrums{.name = "Drums", .kind = InstrumentKind::Percussion};

struct TempFolder {
    std::filesystem::path path;
    explicit TempFolder(std::string_view name) : path(ghostnote::testing::temporaryPath(name)) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
};

void writeTestSfzFile(const std::filesystem::path& sfzPath, const std::string& sampleName,
                      double frequency) {
    constexpr std::uint32_t kRate = 22050;
    std::vector<float> samples(kRate / 10);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(
            0.3 * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(i) / kRate));
    }
    REQUIRE(ghostnote::audio::writeWavPcm16(sfzPath.parent_path() / sampleName, samples,
                                            {.sampleRate = kRate})
                .has_value());
    std::ofstream out(sfzPath, std::ios::binary);
    out << "<region> sample=" << sampleName << "\n";
    REQUIRE(static_cast<bool>(out));
}

} // namespace

TEST_CASE("Sound bank chain: null and base preservation", "[audio][sfz]") {
    const SfzLayer nullLayers[] = {{nullptr, SfzTracks::Basses}, {nullptr, SfzTracks::Guitars}};
    CHECK(stackSoundBanks(nullptr, {}) == nullptr);
    CHECK(stackSoundBanks(nullptr, nullLayers) == nullptr);

    const TempFolder folder("sound_bank_chain_base");
    const auto sf2Path = folder.path / "test.sf2";
    ghostnote::audio::test::writeTestSoundFont(sf2Path,
                                               ghostnote::audio::test::defaultTestPresets());
    auto sf2 = SoundFont::open(sf2Path);
    REQUIRE(sf2.has_value());

    CHECK(stackSoundBanks(*sf2, nullLayers) == *sf2);

    const auto guitarPath = folder.path / "lead.sfz";
    writeTestSfzFile(guitarPath, "lead.wav", 220.0);
    auto guitarSfz = SfzBank::open(guitarPath);
    REQUIRE(guitarSfz.has_value());

    // Null base falls back to built-in synthesizer once an SFZ layer is present.
    const SfzLayer withNullBase[] = {{*guitarSfz, SfzTracks::Guitars}};
    const auto stacked = stackSoundBanks(nullptr, withNullBase);
    REQUIRE(stacked != nullptr);
    CHECK(stacked->soundName(kGuitar) == "lead");
    CHECK(stacked->soundName(kBass) == builtinBank()->soundName(kBass));
    CHECK(stacked->soundName(kPiano) == builtinBank()->soundName(kPiano));
    CHECK(stacked->soundName(kDrums) == builtinBank()->soundName(kDrums));
}

TEST_CASE("Sound bank chain: stacks SoundFont and SFZ layers with later precedence",
          "[audio][sfz]") {
    const TempFolder folder("sound_bank_chain_stack");
    const auto sf2Path = folder.path / "test.sf2";
    ghostnote::audio::test::writeTestSoundFont(sf2Path,
                                               ghostnote::audio::test::defaultTestPresets());
    auto sf2 = SoundFont::open(sf2Path);
    REQUIRE(sf2.has_value());

    const auto bassPath = folder.path / "bass.sfz";
    const auto guitarPath = folder.path / "guitar.sfz";
    const auto leadPath = folder.path / "lead.sfz";
    writeTestSfzFile(bassPath, "bass.wav", 110.0);
    writeTestSfzFile(guitarPath, "guitar.wav", 220.0);
    writeTestSfzFile(leadPath, "lead.wav", 440.0);

    auto bassSfz = SfzBank::open(bassPath);
    auto guitarSfz = SfzBank::open(guitarPath);
    auto leadSfz = SfzBank::open(leadPath);
    REQUIRE(bassSfz.has_value());
    REQUIRE(guitarSfz.has_value());
    REQUIRE(leadSfz.has_value());

    // Distinct SFZ layers over a SoundFont: guitars/basses override the SoundFont;
    // piano and percussion stay on the SoundFont.
    const SfzLayer appOrder[] = {{*bassSfz, SfzTracks::Basses}, {*guitarSfz, SfzTracks::Guitars}};
    const auto mixed = stackSoundBanks(*sf2, appOrder);
    REQUIRE(mixed != nullptr);
    CHECK(mixed->soundName(kGuitar) == "guitar");
    CHECK(mixed->soundName(kBass) == "bass");
    CHECK(mixed->soundName(kPiano) == "Test Piano");
    CHECK(mixed->soundName(kDrums) == "Test Kit");

    // Overlapping track claims: later layer takes precedence over earlier ones.
    const SfzLayer overlapping[] = {{*guitarSfz, SfzTracks::Pitched},
                                    {*leadSfz, SfzTracks::Guitars}};
    const auto overridden = stackSoundBanks(*sf2, overlapping);
    REQUIRE(overridden != nullptr);
    CHECK(overridden->soundName(kGuitar) == "lead");
    CHECK(overridden->soundName(kBass) == "guitar");
    CHECK(overridden->soundName(kPiano) == "guitar");
    CHECK(overridden->soundName(kDrums) == "Test Kit");
}

TEST_CASE("Sound bank chain: openSoundBankChain deduplicates paths and reports errors",
          "[audio][sfz]") {
    const auto fallback = openSoundBankChain(nullptr, {});
    REQUIRE(fallback.has_value());
    CHECK(*fallback == builtinBank());

    const TempFolder folder("sound_bank_chain_open");
    const auto sf2Path = folder.path / "test.sf2";
    ghostnote::audio::test::writeTestSoundFont(sf2Path,
                                               ghostnote::audio::test::defaultTestPresets());
    auto sf2 = SoundFont::open(sf2Path);
    REQUIRE(sf2.has_value());

    const auto sharedPath = folder.path / "shared.sfz";
    writeTestSfzFile(sharedPath, "shared.wav", 330.0);

    const SfzLayerSpec specs[] = {{sharedPath, SfzTracks::Guitars},
                                  {sharedPath, SfzTracks::Basses}};
    const auto opened = openSoundBankChain(*sf2, specs);
    REQUIRE(opened.has_value());
    CHECK((*opened)->soundName(kGuitar) == "shared");
    CHECK((*opened)->soundName(kBass) == "shared");
    CHECK((*opened)->soundName(kPiano) == "Test Piano");
    CHECK((*opened)->soundName(kDrums) == "Test Kit");

    const SfzLayerSpec missing[] = {{folder.path / "missing.sfz", SfzTracks::Pitched}};
    CHECK_FALSE(openSoundBankChain(*sf2, missing).has_value());
}
