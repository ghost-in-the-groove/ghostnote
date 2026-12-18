// SPDX-License-Identifier: AGPL-3.0-or-later
// Unified SFZ region bounds, SfzTarget clamping, and loading budgets.
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/instrument.hpp>

#include "../temporary_path.hpp"
#include "audio_budgets.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

using ghostnote::audio::clampRegionBounds;
using ghostnote::audio::clampTargetDepth;
using ghostnote::audio::clampTargetValue;
using ghostnote::audio::parseSfz;
using ghostnote::audio::SfzBank;
using ghostnote::audio::SfzProgram;
using ghostnote::audio::SfzRegion;
using ghostnote::audio::SfzTarget;
using ghostnote::audio::SfzTracks;
using ghostnote::audio::Touch;
using ghostnote::audio::detail::loadSfzBankBounded;
using ghostnote::audio::detail::openSfzBankBounded;
using ghostnote::audio::detail::SfzBankBudget;
using ghostnote::audio::detail::SfzBudget;
using ghostnote::audio::detail::SfzParseBudget;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;

namespace {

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
};

void writeText(const std::filesystem::path& file, std::string_view text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    REQUIRE(out.good());
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    REQUIRE(out.good());
}

void writeSineWav(const std::filesystem::path& file, double hz, double seconds,
                  std::uint32_t rate) {
    std::filesystem::create_directories(file.parent_path());
    const auto count = static_cast<std::size_t>(seconds * rate);
    std::vector<float> frames(count);
    for (std::size_t i = 0; i < count; ++i) {
        frames[i] = static_cast<float>(
            0.3 * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate));
    }
    REQUIRE(ghostnote::audio::writeWavPcm16(file, frames, {.sampleRate = rate, .channels = 1}));
}

std::expected<std::string, std::string> noIncludes(std::string_view) {
    return std::unexpected(std::string("no includes"));
}

} // namespace

TEST_CASE("SFZ bounds: loadSfzBankBounded and openSfzBankBounded honor custom maxRegions",
          "[audio][sfz]") {
    SfzProgram program;
    for (int i = 0; i < 4; ++i) {
        SfzRegion region;
        region.sample = "*sine";
        region.loKey = 60 + i;
        region.hiKey = 60 + i;
        program.regions.push_back(std::move(region));
    }

    SfzBankBudget tight;
    tight.maxRegions = 3;
    const auto rejected =
        loadSfzBankBounded(program, {}, "too-many-regions", nullptr, SfzTracks::Pitched, tight);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().find("3 region limit") != std::string::npos);

    SfzBankBudget exact;
    exact.maxRegions = 4;
    const auto accepted =
        loadSfzBankBounded(program, {}, "exact-regions", nullptr, SfzTracks::Pitched, exact);
    REQUIRE(accepted.has_value());
    CHECK((*accepted)->program().regions.size() == 4);

    // Unified SfzBudget also applies to openSfzBankBounded.
    const TempFolder folder("ghostnote-sfz-open-budget");
    writeText(folder.path / "four.sfz", "<region> sample=*sine key=60\n"
                                        "<region> sample=*sine key=61\n"
                                        "<region> sample=*sine key=62\n"
                                        "<region> sample=*sine key=63\n");
    static_assert(std::is_same_v<SfzParseBudget, SfzBankBudget>);
    static_assert(std::is_same_v<SfzBudget, SfzBankBudget>);

    const auto openRejected =
        openSfzBankBounded(folder.path / "four.sfz", nullptr, SfzTracks::Pitched, tight);
    REQUIRE_FALSE(openRejected.has_value());
    CHECK(openRejected.error().find("3 region limit") != std::string::npos);

    const auto openAccepted =
        openSfzBankBounded(folder.path / "four.sfz", nullptr, SfzTracks::Pitched, exact);
    REQUIRE(openAccepted.has_value());
    CHECK((*openAccepted)->program().regions.size() == 4);
}

TEST_CASE("SFZ bounds: parseSfz, clampRegionBounds and SfzBank::load clamp region and target "
          "bounds identically",
          "[audio][sfz]") {
    const auto parsed = parseSfz(
        "<region> sample=*sine lovel=999 hivel=-5 tune=999999 transpose=999 pitch_keytrack=9999 "
        "volume=999 amplitude=99999 amp_veltrack=999 amp_keytrack=999 amp_velcurve_64=5.0 "
        "ampeg_delay=999 ampeg_attack=999 ampeg_hold=999 ampeg_decay=999 ampeg_sustain=999 "
        "ampeg_release=999 seq_length=9999 seq_position=9999 lorand=5.0 hirand=5.0 "
        "locc1=999 hicc1=-5 group=9999999999 off_by=9999999999 loop_start=9999999999 "
        "loop_end=9999999999 offset=9999999999 end=9999999999 rt_decay=9999 "
        "amplitude_oncc1=99999 volume_oncc2=999 tune_oncc3=99999 ampeg_delay_oncc4=999 "
        "ampeg_attack_oncc5=999 ampeg_hold_oncc6=999 ampeg_decay_oncc7=999 "
        "ampeg_sustain_oncc8=999 ampeg_release_oncc9=999\n"
        "<region> sample=*sine lovel=-9 hivel=-9 tune=-999999 transpose=-999 "
        "pitch_keytrack=-9999 volume=-999 amplitude=-50 amp_veltrack=-999 amp_keytrack=-999 "
        "amp_velcurve_64=-2.0 ampeg_delay=-5 ampeg_attack=-5 ampeg_hold=-5 ampeg_decay=-5 "
        "ampeg_sustain=-5 ampeg_release=-5 seq_length=0 seq_position=-3 lorand=-1.0 hirand=-1.0 "
        "group=-5 off_by=-5 loop_start=-99 loop_end=-99 offset=-99 end=-99 rt_decay=-5 "
        "amplitude_oncc1=-99999 volume_oncc2=-999 tune_oncc3=-99999 ampeg_delay_oncc4=-999 "
        "ampeg_attack_oncc5=-999 ampeg_hold_oncc6=-999 ampeg_decay_oncc7=-999 "
        "ampeg_sustain_oncc8=-999 ampeg_release_oncc9=-999\n",
        noIncludes);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->regions.size() == 2);

    SfzProgram manual;
    {
        SfzRegion hi;
        hi.sample = "*sine";
        hi.loVel = 999;
        hi.hiVel = -5;
        hi.tune = 999999.0;
        hi.transpose = 999;
        hi.pitchKeytrack = 9999.0;
        hi.volume = 999.0;
        hi.amplitude = 99999.0;
        hi.ampVeltrack = 999.0;
        hi.ampKeytrack = 999.0;
        hi.ampVelcurve = {{64, 5.0}};
        hi.ampegDelay = 999.0;
        hi.ampegAttack = 999.0;
        hi.ampegHold = 999.0;
        hi.ampegDecay = 999.0;
        hi.ampegSustain = 999.0;
        hi.ampegRelease = 999.0;
        hi.seqLength = 9999;
        hi.seqPosition = 9999;
        hi.loRand = 5.0;
        hi.hiRand = 5.0;
        hi.ccRanges = {{.cc = 1, .lo = 999, .hi = -5}};
        hi.group = 9'999'999'999LL;
        hi.offBy = 9'999'999'999LL;
        hi.loopStart = 9'999'999'999LL;
        hi.loopEnd = 9'999'999'999LL;
        hi.offset = 9'999'999'999LL;
        hi.end = 9'999'999'999LL;
        hi.rtDecay = 9999.0;
        hi.ccModulations = {
            {.target = SfzTarget::Amplitude, .cc = 1, .depth = 99999.0},
            {.target = SfzTarget::Volume, .cc = 2, .depth = 999.0},
            {.target = SfzTarget::Tune, .cc = 3, .depth = 99999.0},
            {.target = SfzTarget::AmpegDelay, .cc = 4, .depth = 999.0},
            {.target = SfzTarget::AmpegAttack, .cc = 5, .depth = 999.0},
            {.target = SfzTarget::AmpegHold, .cc = 6, .depth = 999.0},
            {.target = SfzTarget::AmpegDecay, .cc = 7, .depth = 999.0},
            {.target = SfzTarget::AmpegSustain, .cc = 8, .depth = 999.0},
            {.target = SfzTarget::AmpegRelease, .cc = 9, .depth = 999.0},
        };
        manual.regions.push_back(std::move(hi));
    }
    {
        SfzRegion lo;
        lo.sample = "*sine";
        lo.loVel = -9;
        lo.hiVel = -9;
        lo.tune = -999999.0;
        lo.transpose = -999;
        lo.pitchKeytrack = -9999.0;
        lo.volume = -999.0;
        lo.amplitude = -50.0;
        lo.ampVeltrack = -999.0;
        lo.ampKeytrack = -999.0;
        lo.ampVelcurve = {{64, -2.0}};
        lo.ampegDelay = -5.0;
        lo.ampegAttack = -5.0;
        lo.ampegHold = -5.0;
        lo.ampegDecay = -5.0;
        lo.ampegSustain = -5.0;
        lo.ampegRelease = -5.0;
        lo.seqLength = 0;
        lo.seqPosition = -3;
        lo.loRand = -1.0;
        lo.hiRand = -1.0;
        lo.group = -5;
        lo.offBy = -5;
        lo.loopStart = -99;
        lo.loopEnd = -99;
        lo.offset = -99;
        lo.end = -99;
        lo.rtDecay = -5.0;
        lo.ccModulations = {
            {.target = SfzTarget::Amplitude, .cc = 1, .depth = -99999.0},
            {.target = SfzTarget::Volume, .cc = 2, .depth = -999.0},
            {.target = SfzTarget::Tune, .cc = 3, .depth = -99999.0},
            {.target = SfzTarget::AmpegDelay, .cc = 4, .depth = -999.0},
            {.target = SfzTarget::AmpegAttack, .cc = 5, .depth = -999.0},
            {.target = SfzTarget::AmpegHold, .cc = 6, .depth = -999.0},
            {.target = SfzTarget::AmpegDecay, .cc = 7, .depth = -999.0},
            {.target = SfzTarget::AmpegSustain, .cc = 8, .depth = -999.0},
            {.target = SfzTarget::AmpegRelease, .cc = 9, .depth = -999.0},
        };
        manual.regions.push_back(std::move(lo));
    }

    SfzProgram clamped = manual;
    for (SfzRegion& region : clamped.regions) {
        clampRegionBounds(region);
    }
    CHECK(clamped.regions[0] == parsed->regions[0]);
    CHECK(clamped.regions[1] == parsed->regions[1]);

    for (int cc = 1; cc <= 9; ++cc) {
        manual.ccDefaults[static_cast<std::size_t>(cc)] = 127;
    }
    const auto bank = SfzBank::load(manual, {}, "clamped");
    REQUIRE(bank.has_value());
    REQUIRE((*bank)->program().regions.size() == 2);
    CHECK((*bank)->program().regions[0] == parsed->regions[0]);
    CHECK((*bank)->program().regions[1] == parsed->regions[1]);

    // Every SfzTarget clamps non-finite and out-of-range values consistently.
    const double qnan = std::numeric_limits<double>::quiet_NaN();
    const double pinf = std::numeric_limits<double>::infinity();
    const double ninf = -std::numeric_limits<double>::infinity();
    for (const SfzTarget target :
         {SfzTarget::Amplitude, SfzTarget::Volume, SfzTarget::Tune, SfzTarget::AmpegDelay,
          SfzTarget::AmpegAttack, SfzTarget::AmpegHold, SfzTarget::AmpegDecay,
          SfzTarget::AmpegSustain, SfzTarget::AmpegRelease}) {
        CHECK(std::isfinite(clampTargetValue(target, qnan)));
        CHECK(std::isfinite(clampTargetValue(target, pinf)));
        CHECK(std::isfinite(clampTargetValue(target, ninf)));
        CHECK(std::isfinite(clampTargetDepth(target, qnan)));
        CHECK(std::isfinite(clampTargetDepth(target, pinf)));
        CHECK(std::isfinite(clampTargetDepth(target, ninf)));
    }
    CHECK(clampTargetValue(SfzTarget::AmpegSustain, qnan) == 100.0);
    CHECK(clampTargetValue(SfzTarget::AmpegRelease, qnan) == 0.001);

    // Modulated playback remains finite even with saturated modulation depths.
    const Instrument guitar{.name = "Guitar", .kind = InstrumentKind::Fretted, .midiProgram = 25};
    const auto sound = (*bank)->sound(guitar, 48000.0);
    sound->noteOn(60, 100, Touch::Normal);
    std::vector<float> out(512, 0.0f);
    sound->render(out);
    CHECK(std::ranges::all_of(out, [](float sample) { return std::isfinite(sample); }));
}

TEST_CASE("SFZ bounds: SfzBank::open opens cleanly with single root canonicalization",
          "[audio][sfz]") {
    const TempFolder root("ghostnote-sfz-single-root");
    const auto bankDir = root.path / "instrument";
    writeSineWav(root.path / "shared_parent.wav", 440.0, 0.05, 48000);
    writeSineWav(bankDir / "local.wav", 330.0, 0.05, 48000);
    writeText(root.path / "shared_defs.sfz", "#define $ROOT_KEY 60\n");
    writeText(bankDir / "instrument.sfz", "#include \"../shared_defs.sfz\"\n"
                                          "<region> sample=../shared_parent.wav key=$ROOT_KEY\n"
                                          "<region> sample=local.wav key=62\n");

    const auto bank = SfzBank::open(bankDir / "instrument.sfz");
    REQUIRE(bank.has_value());
    CHECK((*bank)->sampleCount() == 2);
    CHECK((*bank)->program().regions.size() == 2);

    // Generator-only SFZ also opens cleanly from disk.
    writeText(bankDir / "generator_only.sfz", "<region> sample=*sine key=60\n");
    const auto genBank = SfzBank::open(bankDir / "generator_only.sfz");
    REQUIRE(genBank.has_value());
    CHECK((*genBank)->program().regions.size() == 1);
}
