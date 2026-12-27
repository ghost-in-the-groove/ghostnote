// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/audio/track_sound.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/performance.hpp>

#include "../temporary_path.hpp"
#include "test_soundfont.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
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

// A tenth of a second of `instrument` struck at `level`, left and then right.
std::vector<float> playedAt(const SoundBank& bank, const Instrument& instrument, float level) {
    const auto sound = bank.make(instrument, 48'000.0, true);
    sound->setLevel(level);
    sound->noteOn(ghostnote::audio::NoteStrike(38, 100));
    sound->noteOn(ghostnote::audio::NoteStrike(45, 100));
    std::vector<float> out(9'600);
    sound->renderStereo(std::span(out).first(4'800), std::span(out).last(4'800));
    return out;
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
    CHECK(stacked->choose(kGuitar).title() == "lead");
    CHECK(stacked->choose(kBass).title() == builtinBank()->choose(kBass).title());
    CHECK(stacked->choose(kPiano).title() == builtinBank()->choose(kPiano).title());
    CHECK(stacked->choose(kDrums).title() == builtinBank()->choose(kDrums).title());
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
    CHECK(mixed->choose(kGuitar).title() == "guitar");
    CHECK(mixed->choose(kBass).title() == "bass");
    CHECK(mixed->choose(kPiano).title() == "Test Piano");
    CHECK(mixed->choose(kDrums).title() == "Test Kit");

    // Overlapping track claims: later layer takes precedence over earlier ones.
    const SfzLayer overlapping[] = {{*guitarSfz, SfzTracks::Pitched},
                                    {*leadSfz, SfzTracks::Guitars}};
    const auto overridden = stackSoundBanks(*sf2, overlapping);
    REQUIRE(overridden != nullptr);
    CHECK(overridden->choose(kGuitar).title() == "lead");
    CHECK(overridden->choose(kBass).title() == "guitar");
    CHECK(overridden->choose(kPiano).title() == "guitar");
    CHECK(overridden->choose(kDrums).title() == "Test Kit");
}

TEST_CASE("Sound bank chain: every sound plays at the level it is given", "[audio][sfz]") {
    // ADR-0506: driven ones too, whose drive the level must not push.
    const TempFolder folder("sound_bank_chain_level");
    const auto sf2Path = folder.path / "test.sf2";
    ghostnote::audio::test::writeTestSoundFont(sf2Path,
                                               ghostnote::audio::test::defaultTestPresets());
    const auto sf2 = SoundFont::open(sf2Path);
    REQUIRE(sf2.has_value());
    const auto sfzPath = folder.path / "clean.sfz";
    writeTestSfzFile(sfzPath, "clean.wav", 220.0);
    const auto sfz = SfzBank::open(sfzPath);
    REQUIRE(sfz.has_value());

    const Instrument driven{.name = "Lead", .kind = InstrumentKind::Fretted, .midiProgram = 30};
    Instrument panned = kDrums;
    ghostnote::core::DrumKit kit;
    kit.levels.fill({.volume = 80, .pan = -50});
    panned.kit = ghostnote::core::SharedOptional<ghostnote::core::DrumKit>(kit);
    const std::shared_ptr<const SoundBank> banks[] = {builtinBank(), *sf2, *sfz};
    for (const auto& bank : banks) {
        for (const Instrument& instrument : {kPiano, kGuitar, kBass, kDrums, driven, panned}) {
            CAPTURE(bank->choose(instrument).title(), instrument.name);
            const std::vector<float> own = playedAt(*bank, instrument, 1.0f);
            const std::vector<float> half = playedAt(*bank, instrument, 0.5f);
            float peak = 0.0f;
            float off = 0.0f;
            for (std::size_t i = 0; i < own.size(); ++i) {
                peak = std::max(peak, std::abs(own[i]));
                off = std::max(off, std::abs(half[i] - (0.5f * own[i])));
            }
            CHECK(peak > 0.001f);
            CHECK(off < 1e-5f);
        }
    }
}

TEST_CASE("Sound bank chain: a track is told the bank that plays it, with its techniques",
          "[audio][sfz]") {
    const TempFolder folder("sound_bank_chain_choice");
    const auto keyed = folder.path / "keyed.sfz";
    std::ofstream(keyed, std::ios::binary)
        << "<global> sw_lokey=24 sw_hikey=25 sw_default=24\n"
           "<group> sw_last=24 sw_label=Sustain\n<region> sample=*sine\n"
           "<region> sample=missing.wav\n"
           "<group> sw_last=25 sw_label=Palm Mute\n<region> sample=*sine\n";
    const auto guitars = SfzBank::open(keyed);
    REQUIRE(guitars.has_value());
    const SfzLayer layers[] = {{*guitars, SfzTracks::Guitars}};
    const auto stacked = stackSoundBanks(nullptr, layers);

    const auto guitar = stacked->choose(kGuitar);
    CHECK(guitar.origin == ghostnote::audio::SoundOrigin::Library);
    CHECK(guitar.library == "keyed");
    CHECK(guitar.missingSamples == 1);
    CHECK(guitar.techniques.of(ghostnote::core::Technique::PalmMute).keyswitch == 25);

    // The guitars' instrument says nothing of a piano.
    const auto piano = stacked->choose(kPiano);
    CHECK(piano.origin == ghostnote::audio::SoundOrigin::Builtin);
    CHECK(piano.library.empty());
    CHECK(piano.missingSamples == 0);
    CHECK_FALSE(piano.techniques.any());
    CHECK(piano.sources == builtinBank()->choose(kPiano).sources);
}

TEST_CASE("Sound bank chain: a drum kit plays the percussion alone", "[audio][sfz]") {
    ghostnote::audio::SfzProgram program;
    program.percussion = true;
    ghostnote::audio::SfzRegion hit;
    hit.sample = "*sine";
    program.regions.push_back(std::move(hit));
    const auto kit = SfzBank::load(std::move(program), {}, "kit");
    REQUIRE(kit.has_value());
    const SfzLayer layers[] = {{*kit, SfzTracks::Pitched}};
    const auto stacked = stackSoundBanks(nullptr, layers);
    CHECK(stacked->choose(kDrums).name == "kit");
    CHECK(stacked->choose(kGuitar).name == "guitar");
}

TEST_CASE("Sound bank chain: openSoundBankChain opens its layers and reports errors",
          "[audio][sfz]") {
    ghostnote::audio::BankLoader loader;
    const auto open = [&loader](const std::filesystem::path& path) {
        return loader.openSfz(path);
    };
    const auto fallback = openSoundBankChain(nullptr, {}, open);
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
    const auto opened = openSoundBankChain(*sf2, specs, open);
    REQUIRE(opened.has_value());
    CHECK((*opened)->choose(kGuitar).title() == "shared");
    CHECK((*opened)->choose(kGuitar).sources == (*opened)->choose(kBass).sources); // read once
    CHECK((*opened)->choose(kBass).title() == "shared");
    CHECK((*opened)->choose(kPiano).title() == "Test Piano");
    CHECK((*opened)->choose(kDrums).title() == "Test Kit");

    const SfzLayerSpec missing[] = {{folder.path / "missing.sfz", SfzTracks::Pitched}};
    CHECK_FALSE(openSoundBankChain(*sf2, missing, open).has_value());
}
