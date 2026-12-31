// SPDX-License-Identifier: AGPL-3.0-or-later
// SFZ instruments as text (ADR-0066).
#include <ghostnote/audio/sfz.hpp>

#include "../temporary_path.hpp"
#include "audio_budgets.hpp"
#include "sfz_path.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <expected>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

using Catch::Matchers::WithinAbs;
using ghostnote::audio::parseSfz;
using ghostnote::audio::readSfz;
using ghostnote::audio::SfzCcRange;
using ghostnote::audio::SfzIncludeReader;
using ghostnote::audio::sfzKey;
using ghostnote::audio::SfzLoopMode;
using ghostnote::audio::SfzProgram;
using ghostnote::audio::SfzTrigger;

namespace {

// Includes from a map of file names to their text.
SfzIncludeReader files(std::map<std::string, std::string> texts) {
    return [texts = std::move(texts)](
               std::string_view path) -> std::expected<std::string, std::string> {
        const auto found = texts.find(std::string(path));
        if (found == texts.end()) {
            return std::unexpected(std::string("no file ") + std::string(path));
        }
        return found->second;
    };
}

SfzProgram parse(std::string_view text, std::map<std::string, std::string> includes = {}) {
    auto program = parseSfz(text, files(std::move(includes)));
    REQUIRE(program.has_value());
    return *std::move(program);
}

void writeSfzText(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    REQUIRE(out.good());
}

} // namespace

TEST_CASE("SFZ: keys are numbers or note names with middle C as c4", "[audio][sfz]") {
    CHECK(sfzKey("60") == 60);
    CHECK(sfzKey("c4") == 60);
    CHECK(sfzKey("C4") == 60);
    CHECK(sfzKey("c#4") == 61);
    CHECK(sfzKey("db4") == 61);
    CHECK(sfzKey("a4") == 69);
    CHECK(sfzKey("e2") == 40);
    CHECK(sfzKey("c-1") == 0);
    CHECK(sfzKey("g9") == 127);
    CHECK_FALSE(sfzKey("g#9").has_value());
    CHECK_FALSE(sfzKey("h4").has_value());
    CHECK_FALSE(sfzKey("").has_value());
    CHECK_FALSE(sfzKey("128").has_value());
}

TEST_CASE("SFZ: a region takes the opcodes of the headers above it", "[audio][sfz]") {
    const SfzProgram program = parse(R"(
<global> ampeg_release=0.5 volume=-3
<group> lovel=1 hivel=64
<region> sample=soft_e2.wav key=e2
<region> sample=soft_a2.wav lokey=a2 hikey=c3 pitch_keycenter=a2 volume=-6
<group> lovel=65
<region> sample=loud_e2.wav key=40 tune=-12 transpose=12
)");
    REQUIRE(program.regions.size() == 3);
    const auto& soft = program.regions[0];
    CHECK(soft.sample == "soft_e2.wav");
    CHECK(soft.loKey == 40);
    CHECK(soft.hiKey == 40);
    CHECK(soft.keyCenter == 40);
    CHECK(soft.loVel == 1);
    CHECK(soft.hiVel == 64);
    CHECK_THAT(soft.ampegRelease, WithinAbs(0.5, 1e-12));
    CHECK_THAT(soft.volume, WithinAbs(-3.0, 1e-12));

    const auto& wide = program.regions[1];
    CHECK(wide.loKey == 45);
    CHECK(wide.hiKey == 48);
    CHECK(wide.keyCenter == 45);
    CHECK_THAT(wide.volume, WithinAbs(-6.0, 1e-12)); // the region's own wins

    const auto& loud = program.regions[2];
    CHECK(loud.loVel == 65); // a new group forgets the old one's opcodes...
    CHECK(loud.hiVel == 127);
    CHECK_THAT(loud.ampegRelease, WithinAbs(0.5, 1e-12)); // ...but not the global ones
    CHECK_THAT(loud.tune, WithinAbs(-12.0, 1e-12));
    CHECK(loud.transpose == 12);
}

TEST_CASE("SFZ: a master sits between the global header and its groups", "[audio][sfz]") {
    const SfzProgram program = parse(R"(
<global> amplitude=50
<master> hicc118=63
<group> seq_length=2
<region> sample=a.wav seq_position=1
<master> locc118=64
<region> sample=b.wav
)");
    REQUIRE(program.regions.size() == 2);
    CHECK(program.regions[0].ccRanges == std::vector<SfzCcRange>{{.cc = 118, .lo = 0, .hi = 63}});
    CHECK(program.regions[0].seqLength == 2);
    CHECK(program.regions[1].ccRanges == std::vector<SfzCcRange>{{.cc = 118, .lo = 64, .hi = 127}});
    CHECK(program.regions[1].seqLength == 1); // the new master dropped the group
    CHECK_THAT(program.regions[1].amplitude, WithinAbs(50.0, 1e-12));
}

TEST_CASE("SFZ: sample paths keep their spaces and take the default path", "[audio][sfz]") {
    const SfzProgram program = parse(R"(
<control> default_path=Samples\Clean Guitar/
<region> sample=open e\low string.wav lokey=40 hikey=44
<region>sample=*sine
)");
    REQUIRE(program.regions.size() == 2);
    CHECK(program.regions[0].sample == "Samples/Clean Guitar/open e/low string.wav");
    CHECK(program.regions[0].hiKey == 44);
    CHECK(program.regions[1].sample == "*sine"); // generators take no path
}

TEST_CASE("SFZ: comments, defines and includes", "[audio][sfz]") {
    const SfzProgram program = parse(R"(// a guitar
#define $VEL 80
/* a block
   comment <region> sample=no.wav */
<group> hivel=$VEL // soft notes
#include "maps/soft.sfz"
<region> sample=last.wav
)",
                                     {{"maps/soft.sfz", "<region> sample=../s/soft.wav key=50\n"}});
    REQUIRE(program.regions.size() == 2);
    CHECK(program.regions[0].sample == "../s/soft.wav");
    CHECK(program.regions[0].hiVel == 80);
    CHECK(program.regions[0].loKey == 50);
    CHECK(program.regions[1].sample == "last.wav");
    CHECK(program.regions[1].hiVel == 80); // the included file's region did not end the group
}

TEST_CASE("SFZ: an include that cannot be read is an error naming it", "[audio][sfz]") {
    const auto program = parseSfz("#include \"missing.sfz\"\n", files({}));
    REQUIRE_FALSE(program.has_value());
    CHECK(program.error().find("missing.sfz") != std::string::npos);
}

TEST_CASE("SFZ: a file included many times is read once and counted once", "[audio][sfz]") {
    // A full drum kit includes a few hundred maps from many more lines.
    std::string text;
    for (int i = 0; i < 600; ++i) {
        text += "#include \"map.sfz\"\n";
    }
    int reads = 0;
    const auto program =
        parseSfz(text, [&](std::string_view name) -> std::expected<std::string, std::string> {
            ++reads;
            CHECK(name == "map.sfz");
            return std::string("<region> sample=a.wav\n");
        });
    REQUIRE(program.has_value());
    CHECK(program->regions.size() == 600);
    CHECK(reads == 1);
}

TEST_CASE("SFZ: an include of itself stops instead of looping forever", "[audio][sfz]") {
    const auto program =
        parseSfz("#include \"self.sfz\"\n", files({{"self.sfz", "#include \"self.sfz\"\n"}}));
    REQUIRE_FALSE(program.has_value());
    CHECK(program.error().find("deep") != std::string::npos);
}

TEST_CASE("SFZ: envelope, loop, round robin, triggers, groups and keyswitches", "[audio][sfz]") {
    const SfzProgram program = parse(R"(
<control> set_cc70=20 set_cc1=127
<region> sample=a.wav ampeg_delay=0.1 ampeg_attack=0.01 ampeg_hold=0.2 ampeg_decay=1.5
  ampeg_sustain=40 ampeg_release=0.3 ampeg_release_tail=4 ampeg_release_tail_time=0.7 drag_follow=12 loop_mode=loop_continuous loop_start=100 loop_end=900
  offset=10 end=1000 seq_length=3 seq_position=2 group=1 off_by=2 off_mode=normal
  sw_lokey=24 sw_hikey=26 sw_last=25 sw_default=24 amp_veltrack=50 amp_velcurve_64=0.3
  amp_keytrack=-1.5 amp_keycenter=50 pitch_keytrack=0 lorand=0.25 hirand=0.5
<region> sample=rel.wav trigger=release rt_decay=6 loopmode=one_shot
<region> sample=leg.wav trigger=legato
<region> sample=first.wav trigger=first
)");
    REQUIRE(program.regions.size() == 4);
    CHECK(program.ccDefaults[70] == 20);
    CHECK(program.ccDefaults[1] == 127);
    CHECK(program.ccDefaults[2] == 0);
    const auto& a = program.regions[0];
    CHECK_THAT(a.ampegDelay, WithinAbs(0.1, 1e-12));
    CHECK_THAT(a.ampegAttack, WithinAbs(0.01, 1e-12));
    CHECK_THAT(a.ampegHold, WithinAbs(0.2, 1e-12));
    CHECK_THAT(a.ampegDecay, WithinAbs(1.5, 1e-12));
    CHECK_THAT(a.ampegSustain, WithinAbs(40.0, 1e-12));
    CHECK_THAT(a.ampegRelease, WithinAbs(0.3, 1e-12));
    CHECK_THAT(a.releaseTail, WithinAbs(4.0, 1e-12));
    CHECK_THAT(a.releaseTailTime, WithinAbs(0.7, 1e-12));
    CHECK_THAT(a.dragFollow, WithinAbs(12.0, 1e-12));
    CHECK(a.loopMode == SfzLoopMode::Continuous);
    CHECK(a.loopModeSet);
    CHECK(a.loopStart == 100);
    CHECK(a.loopEnd == 900);
    CHECK(a.offset == 10);
    CHECK(a.end == 1000);
    CHECK(a.seqLength == 3);
    CHECK(a.seqPosition == 2);
    CHECK(a.group == 1);
    CHECK(a.offBy == 2);
    CHECK_FALSE(a.offFast);
    CHECK(a.swLoKey == 24);
    CHECK(a.swHiKey == 26);
    CHECK(a.swLast == 25);
    CHECK(a.swDefault == 24);
    CHECK_THAT(a.ampVeltrack, WithinAbs(50.0, 1e-12));
    CHECK(a.ampVelcurve == std::vector<std::pair<int, double>>{{64, 0.3}});
    CHECK_THAT(a.ampKeytrack, WithinAbs(-1.5, 1e-12));
    CHECK(a.ampKeycenter == 50);
    CHECK_THAT(a.pitchKeytrack, WithinAbs(0.0, 1e-12));
    CHECK_THAT(a.loRand, WithinAbs(0.25, 1e-12));
    CHECK_THAT(a.hiRand, WithinAbs(0.5, 1e-12));
    CHECK_THAT(program.regions[1].loRand, WithinAbs(0.0, 1e-12));
    CHECK_THAT(program.regions[1].hiRand, WithinAbs(1.0, 1e-12));

    CHECK(program.regions[1].trigger == SfzTrigger::Release);
    CHECK_THAT(program.regions[1].rtDecay, WithinAbs(6.0, 1e-12));
    CHECK(program.regions[1].loopMode == SfzLoopMode::OneShot);
    CHECK(program.regions[2].trigger == SfzTrigger::Legato);
    CHECK(program.regions[3].trigger == SfzTrigger::First);
    CHECK_FALSE(program.regions[3].loopModeSet);
    CHECK(program.coverage.notPlayed.empty());
}

TEST_CASE("SFZ: opcodes Ghostnote does not play are counted by kind and region", "[audio][sfz]") {
    using ghostnote::audio::SfzIgnoredOpcode;
    using ghostnote::audio::SfzOpcodeCount;
    const SfzProgram program = parse(R"(
<control> label_cc70=Muting
<curve> curve_index=1 v000=0 v127=1
<group> fil_type=lpf_2p bend_up=200
<region> sample=a.wav lfo02_pitch_oncc113=104 lfo03_pitch_oncc113=50 pan=-20
<effect> type=fverb
<region> sample=b.wav pan=10 fil_type=hpf_1p
<group> hint_ram_based=1 amplitude_smoothcc1=10
<region> sample=c.wav region_label=Clean
<region> key=60 cutoff=500
)");
    REQUIRE(program.regions.size() == 3);
    const auto& coverage = program.coverage;
    CHECK(coverage.regions == 3);
    CHECK(coverage.playedWhole == 1); // c.wav: what it does not play is left out on purpose
    // Most regions first, then by name; a kind counts once per region, wherever
    // it is written; one written only for a region without a sample reaches none.
    CHECK(coverage.notPlayed == std::vector<SfzOpcodeCount>{{.opcode = "fil_type", .regions = 2},
                                                            {.opcode = "pan", .regions = 2},
                                                            {.opcode = "cutoff", .regions = 0}});
    // Controller 113 stands at 0, so the vibrato on it changes nothing.
    CHECK(coverage.idle ==
          std::vector<SfzOpcodeCount>{{.opcode = "lfoN_pitch_onccN", .regions = 1}});
    REQUIRE(coverage.ignored.size() == 4);
    CHECK(coverage.ignored[0].opcode == "amplitude_smoothccN");
    CHECK(coverage.ignored[1].opcode == "bend_up");
    CHECK(coverage.ignored[2].opcode == "hint_ram_based");
    CHECK(coverage.ignored[3].opcode == "region_label");
    CHECK(std::ranges::none_of(
        coverage.ignored, [](const SfzIgnoredOpcode& ignored) { return ignored.why.empty(); }));
    CHECK(program.skippedHeaders == std::vector<std::string>{"curve", "effect"});
}

TEST_CASE("SFZ: an opcode that changes nothing at the standing controller values is idle",
          "[audio][sfz]") {
    using ghostnote::audio::SfzOpcodeCount;
    const SfzProgram program = parse(R"(
<control> set_cc7=100
<region> sample=a.wav lfo01_pitch_oncc1=50 lfo01_freq=5 lfo01_wave=1
<region> sample=b.wav lfo01_pitch=30 lfo01_freq=5
<region> sample=c.wav cutoff_oncc7=1200
<region> sample=d.wav pitchlfo_depthcc1=20 pitchlfo_freq=6 pitchlfo_depthchanaft=10
<region> sample=e.wav lfo02_pitch_oncc1=40 lfo02_pitch_curvecc1=2
<region> sample=f.wav pan_oncc10=50 pan_curvecc10=4
<region> sample=g.wav pan_oncc131=100
<region> sample=h.wav eg01_pitch=0 eg01_time1=0.5 resonance=0
<region> sample=i.wav width=0
)");
    REQUIRE(program.regions.size() == 9);
    // a: a vibrato on the wheel at rest, and its speed and wave;
    // d: the same with the fixed LFO, and aftertouch, which stays at 0;
    // f: a square curve is 0 at 0; h: an envelope of no depth, and a
    // resonance of 0, which is what none written does.
    CHECK(program.coverage.playedWhole == 4);
    CHECK(program.coverage.idle ==
          std::vector<SfzOpcodeCount>{{.opcode = "egN_pitch", .regions = 1},
                                      {.opcode = "egN_timeN", .regions = 1},
                                      {.opcode = "lfoN_freq", .regions = 1},
                                      {.opcode = "lfoN_pitch_onccN", .regions = 1},
                                      {.opcode = "lfoN_wave", .regions = 1},
                                      {.opcode = "pan_curveccN", .regions = 1},
                                      {.opcode = "pan_onccN", .regions = 1},
                                      {.opcode = "pitchlfo_depthccN", .regions = 1},
                                      {.opcode = "pitchlfo_depthchanaft", .regions = 1},
                                      {.opcode = "pitchlfo_freq", .regions = 1},
                                      {.opcode = "resonance", .regions = 1}});
    // b: a vibrato always on; c: controller 7 stands at 100; e: an inverted
    // curve is whole at 0; g: 131 is the note's velocity, not a controller;
    // i: a width of 0 is mono, not the default.
    CHECK(program.coverage.notPlayed ==
          std::vector<SfzOpcodeCount>{{.opcode = "cutoff_onccN", .regions = 1},
                                      {.opcode = "lfoN_freq", .regions = 1},
                                      {.opcode = "lfoN_pitch", .regions = 1},
                                      {.opcode = "lfoN_pitch_curveccN", .regions = 1},
                                      {.opcode = "lfoN_pitch_onccN", .regions = 1},
                                      {.opcode = "pan_onccN", .regions = 1},
                                      {.opcode = "width", .regions = 1}});
}

TEST_CASE("SFZ: a controller's standing value may be written with a fraction", "[audio][sfz]") {
    const SfzProgram program = parse("<control> set_cc90=63.5 set_cc91=200 set_cc92=12\n"
                                     "<region> sample=a.wav ampeg_sustain_curvecc90=4\n");
    CHECK(program.ccDefaults[90] == 64);
    CHECK(program.ccDefaults[91] == 127);
    CHECK(program.ccDefaults[92] == 12);
    // Controller 90 does not stand at 0, so its curve plays a point of it.
    CHECK(program.coverage.playedWhole == 0);
}

TEST_CASE("SFZ: a control opcode not played reaches the regions after it", "[audio][sfz]") {
    using ghostnote::audio::SfzOpcodeCount;
    const SfzProgram program = parse(R"(
<control> hint_ram_based=1
<region> sample=a.wav
<control> octave_offset=1 note_offset=-2
<region> sample=b.wav
<region> sample=c.wav octave_offset=1
)");
    REQUIRE(program.regions.size() == 3);
    CHECK(program.coverage.playedWhole == 1);
    CHECK(program.coverage.notPlayed ==
          std::vector<SfzOpcodeCount>{{.opcode = "note_offset", .regions = 2},
                                      {.opcode = "octave_offset", .regions = 2}});
    REQUIRE(program.coverage.ignored.size() == 1);
    CHECK(program.coverage.ignored[0].opcode == "hint_ram_based");
}

TEST_CASE("SFZ: an instrument whose every opcode plays is played whole", "[audio][sfz]") {
    const SfzProgram program = parse(R"(
<global> ampeg_release=0.3
<group> lovel=1 hivel=64 seq_length=2
<region> sample=a.wav key=60 seq_position=1
<region> sample=b.wav key=60 seq_position=2
)");
    CHECK(program.coverage.regions == 2);
    CHECK(program.coverage.playedWhole == 2);
    CHECK(program.coverage.notPlayed.empty());
    CHECK(program.coverage.ignored.empty());
}

TEST_CASE("SFZ: regions without a sample are left out", "[audio][sfz]") {
    const SfzProgram program = parse("<region> key=60\n<region> sample=a.wav\n");
    REQUIRE(program.regions.size() == 1);
    CHECK(program.regions[0].sample == "a.wav");
}

TEST_CASE("SFZ: controllers move amplitude, volume, tune and the envelope", "[audio][sfz]") {
    using ghostnote::audio::SfzCcModulation;
    using ghostnote::audio::SfzTarget;
    const SfzProgram program = parse(
        "<region> sample=a.wav amplitude_oncc100=100 amplitude_cc27=50 ampeg_releasecc27=0.5 "
        "ampeg_sustain_oncc70=-100 tune_cc1=100 volume_oncc7=-6 gain_cc7=-3 sw_label=Twang\n");
    REQUIRE(program.regions.size() == 1);
    CHECK(program.regions[0].ccModulations ==
          std::vector<SfzCcModulation>{
              {.target = SfzTarget::Amplitude, .cc = 100, .depth = 100.0},
              {.target = SfzTarget::Amplitude, .cc = 27, .depth = 50.0},
              {.target = SfzTarget::AmpegRelease, .cc = 27, .depth = 0.5},
              {.target = SfzTarget::AmpegSustain, .cc = 70, .depth = -100.0},
              {.target = SfzTarget::Tune, .cc = 1, .depth = 100.0},
              {.target = SfzTarget::Volume, .cc = 7, .depth = -3.0}, // the later one wins
          });
    CHECK(program.coverage.notPlayed.empty());
}

TEST_CASE("SFZ: keyswitch, controller and key names are kept", "[audio][sfz]") {
    const SfzProgram program = parse(R"(
<control> label_cc70=Muting label_cc1=Mod wheel label_key91=Rimshot
<group> sw_last=36 sw_label=Palm mute
<region> sample=a.wav
)");
    REQUIRE(program.regions.size() == 1);
    CHECK(program.ccLabels[70] == "Muting");
    CHECK(program.ccLabels[1] == "Mod wheel");
    CHECK(program.ccLabels[2].empty());
    CHECK(program.keyLabels[91] == "Rimshot");
    CHECK(program.keyLabels[1].empty());
    CHECK(program.regions[0].swLabel == "Palm mute");
    CHECK(program.coverage.notPlayed.empty());
}

TEST_CASE("SFZ: readSfz resolves includes inside the bank folder and its parent, never above",
          "[audio][sfz]") {
    const auto root = ghostnote::testing::temporaryPath("ghostnote-sfz-include-containment");
    std::filesystem::remove_all(root);
    const ghostnote::testing::RemovedAfter removed(root);

    const auto outside = root / "outside.sfz";
    const auto pack = root / "pack";
    const auto bank = pack / "guitar";
    writeSfzText(outside, "<region> sample=outside.wav key=62\n");
    writeSfzText(pack / "common" / "macros.sfz", "#define $KEY 64\n");
    writeSfzText(bank / "maps" / "sub.sfz", "<region> sample=note.wav key=$KEY\n");
    writeSfzText(bank / "main.sfz",
                 "#include \"../common/macros.sfz\"\n#include \"maps/sub.sfz\"\n");
    writeSfzText(bank / "backslash.sfz",
                 "#include \"..\\common\\macros.sfz\"\n#include \"maps\\sub.sfz\"\n");

    const auto ok = readSfz(bank / "main.sfz");
    REQUIRE(ok.has_value());
    REQUIRE(ok->regions.size() == 1);
    CHECK(ok->regions[0].loKey == 64);

    const auto backslashOk = readSfz(bank / "backslash.sfz");
    REQUIRE(backslashOk.has_value());
    REQUIRE(backslashOk->regions.size() == 1);
    CHECK(backslashOk->regions[0].loKey == 64);

    writeSfzText(bank / "escape.sfz", "#include \"../../outside.sfz\"\n");
    CHECK_FALSE(readSfz(bank / "escape.sfz").has_value());

    writeSfzText(bank / "climb.sfz", "#include \"maps/../../../outside.sfz\"\n");
    CHECK_FALSE(readSfz(bank / "climb.sfz").has_value());

    writeSfzText(bank / "dir_include.sfz", "#include \"maps\"\n");
    CHECK_FALSE(readSfz(bank / "dir_include.sfz").has_value());
}

TEST_CASE("SFZ: readSfz refuses absolute, drive, UNC, NUL, symlink-outside and oversized includes",
          "[audio][sfz]") {
    const auto root = ghostnote::testing::temporaryPath("ghostnote-sfz-include-guards");
    std::filesystem::remove_all(root);
    const ghostnote::testing::RemovedAfter removed(root);

    const auto outside = root / "secret.sfz";
    const auto bank = root / "pack" / "guitar";
    writeSfzText(outside, "<region> sample=secret.wav key=60\n");
    writeSfzText(root / "pack" / "parent.sfz", "<region> sample=parent.wav key=61\n");
    std::filesystem::create_directories(bank);

    const std::vector<std::string> badIncludes{
        "/etc/passwd",    outside.generic_string(),   R"(C:\Windows\win.ini)", "C:/Windows/win.ini",
        "C:relative.sfz", R"(\\host\share\evil.sfz)", "//host/share/evil.sfz",
    };
    for (std::size_t i = 0; i < badIncludes.size(); ++i) {
        const auto file = bank / ("bad-" + std::to_string(i) + ".sfz");
        writeSfzText(file, "#include \"" + badIncludes[i] + "\"\n");
        INFO("include=" << badIncludes[i]);
        CHECK_FALSE(readSfz(file).has_value());
    }

    // Embedded NUL byte in an include path must be refused.
    writeSfzText(bank / "good.sfz", "<region> sample=a.wav\n");
    std::string nulInclude = "#include \"good.sfz";
    nulInclude.push_back('\0');
    nulInclude += "evil\"\n";
    writeSfzText(bank / "nul.sfz", nulInclude);
    CHECK_FALSE(readSfz(bank / "nul.sfz").has_value());

    // Symlink escaping outside bank parent must be refused; symlink inside parent is allowed.
    std::error_code linkError;
    std::filesystem::create_symlink(outside, bank / "link_outside.sfz", linkError);
#if !defined(_WIN32)
    REQUIRE_FALSE(linkError);
#endif
    if (!linkError) {
        writeSfzText(bank / "use_link_out.sfz", "#include \"link_outside.sfz\"\n");
        CHECK_FALSE(readSfz(bank / "use_link_out.sfz").has_value());

        std::error_code parentLinkError;
        std::filesystem::create_symlink(root / "pack" / "parent.sfz", bank / "link_parent.sfz",
                                        parentLinkError);
        if (!parentLinkError) {
            writeSfzText(bank / "use_link_in.sfz", "#include \"link_parent.sfz\"\n");
            const auto ok = readSfz(bank / "use_link_in.sfz");
            REQUIRE(ok.has_value());
            REQUIRE(ok->regions.size() == 1);
            CHECK(ok->regions[0].loKey == 61);
        }
    }

    // Oversized text file (> 16 MiB) must be refused both directly and via #include.
    constexpr std::uintmax_t kOversizedText = (std::uintmax_t{16} << 20U) + 1U;
    const auto huge = bank / "huge.sfz";
    writeSfzText(huge, "// huge\n");
    std::filesystem::resize_file(huge, kOversizedText);
    CHECK_FALSE(readSfz(huge).has_value());

    writeSfzText(bank / "use_huge.sfz", "#include \"huge.sfz\"\n");
    CHECK_FALSE(readSfz(bank / "use_huge.sfz").has_value());
}

TEST_CASE("SFZ: shared path resolver enforces root, traversal and size boundaries",
          "[audio][sfz]") {
    using ghostnote::audio::detail::hasRootOrDrivePrefix;
    using ghostnote::audio::detail::kMaxSfzTextBytes;
    using ghostnote::audio::detail::readRegularBinaryFile;
    using ghostnote::audio::detail::readRegularTextFile;
    using ghostnote::audio::detail::SfzRoot;

    CHECK(hasRootOrDrivePrefix("/foo"));
    CHECK(hasRootOrDrivePrefix(R"(\foo)"));
    CHECK(hasRootOrDrivePrefix("//host/share/a.wav"));
    CHECK(hasRootOrDrivePrefix(R"(\\host\share\a.wav)"));
    CHECK(hasRootOrDrivePrefix("C:foo.wav"));
    CHECK(hasRootOrDrivePrefix("c:/foo.wav"));
    CHECK_FALSE(hasRootOrDrivePrefix("samples/foo.wav"));
    CHECK_FALSE(hasRootOrDrivePrefix("../Samples/foo.wav"));

    // A bank anchored at a filesystem root cannot climb into a parent folder.
    const auto fsRoot = SfzRoot::open(std::filesystem::temp_directory_path().root_path());
    REQUIRE(fsRoot.has_value());
    CHECK_FALSE(fsRoot->hasParent());
    const auto rootEscape = fsRoot->resolve("../outside.wav");
    REQUIRE_FALSE(rootEscape.has_value());
    CHECK(rootEscape.error().find("escapes") != std::string::npos);
    CHECK_FALSE(fsRoot->resolve("sub/../../outside.wav").has_value());

    const auto root = ghostnote::testing::temporaryPath("ghostnote-sfz-resolver-direct");
    std::filesystem::remove_all(root);
    const ghostnote::testing::RemovedAfter removed(root);

    const auto bank = root / "pack" / "instrument";
    const auto parentSamples = root / "pack" / "Samples";
    const auto localFile = bank / "maps" / "a.sfz";
    const auto parentFile = parentSamples / "note.wav";
    writeSfzText(localFile, "<region> sample=note.wav\n");
    writeSfzText(parentFile, "WAVE");

    const auto resolver = SfzRoot::open(bank);
    REQUIRE(resolver.has_value());
    CHECK(resolver->hasParent());
    CHECK(resolver->resolve("maps/a.sfz").has_value());
    CHECK(resolver->resolve(R"(maps\a.sfz)").has_value());
    CHECK(resolver->resolve("maps/../maps/a.sfz").has_value());
    CHECK(resolver->resolve("../Samples/note.wav").has_value());
    CHECK(resolver->resolve(R"(..\Samples\note.wav)").has_value());
    CHECK(resolver->resolve("maps/../../Samples/note.wav").has_value());

    CHECK_FALSE(resolver->resolve("").has_value());
    CHECK_FALSE(resolver->resolve(".").has_value());
    CHECK_FALSE(resolver->resolve("..").has_value());
    CHECK_FALSE(resolver->resolve("maps/").has_value());
    CHECK_FALSE(resolver->resolve("../../outside.wav").has_value());
    CHECK_FALSE(resolver->resolve("C:maps/a.sfz").has_value());
    CHECK_FALSE(resolver->resolve(R"(\\host\share\a.sfz)").has_value());
    CHECK_FALSE(resolver->resolve("//host/share/a.sfz").has_value());
    CHECK_FALSE(resolver->resolve("/etc/passwd").has_value());
#if defined(_WIN32)
    CHECK_FALSE(resolver->resolve("NUL").has_value());
    CHECK_FALSE(resolver->resolve("CON").has_value());
    CHECK_FALSE(resolver->resolve("NUL.sfz").has_value());
#endif

    std::string withNul = "maps/a.sfz";
    withNul.push_back('\0');
    CHECK_FALSE(resolver->resolve(withNul).has_value());

    // Exact size cap boundary: maxBytes succeeds, maxBytes + 1 is refused.
    const auto exact = bank / "exact.txt";
    writeSfzText(exact, "12345678");
    CHECK(readRegularTextFile(exact, 8).has_value());
    CHECK_FALSE(readRegularTextFile(exact, 7).has_value());
    CHECK(readRegularBinaryFile(exact, 8).has_value());
    CHECK_FALSE(readRegularBinaryFile(exact, 7).has_value());

    // Empty regular text files are allowed.
    const auto empty = bank / "empty.sfz";
    writeSfzText(empty, "");
    const auto emptyText = readRegularTextFile(empty, kMaxSfzTextBytes);
    REQUIRE(emptyText.has_value());
    CHECK(emptyText->empty());
}

#if !defined(_WIN32)
TEST_CASE("SFZ: readSfz refuses a FIFO without blocking", "[audio][sfz]") {
    const auto root = ghostnote::testing::temporaryPath("ghostnote-sfz-include-fifo");
    std::filesystem::remove_all(root);
    const ghostnote::testing::RemovedAfter removed(root);

    const auto bank = root / "bank";
    std::filesystem::create_directories(bank);
    const auto fifo = bank / "pipe.sfz";
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);

    writeSfzText(bank / "use_fifo.sfz", "#include \"pipe.sfz\"\n");
    const auto started = std::chrono::steady_clock::now();
    CHECK_FALSE(readSfz(bank / "use_fifo.sfz").has_value());
    CHECK_FALSE(readSfz(fifo).has_value());
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(2));
}
#endif

TEST_CASE("SFZ: cascading and horizontal #define bombs are bounded and refused fast",
          "[audio][sfz]") {
    using ghostnote::audio::detail::parseSfzBounded;
    using ghostnote::audio::detail::SfzParseBudget;

    // Bottom-up cascading #define bomb: each macro doubles/quadruples the previous.
    std::string bottomUp = "#define $A0 xxxxxxxxxxxxxxxx\n";
    for (int i = 1; i <= 12; ++i) {
        const std::string prev = "$A" + std::to_string(i - 1);
        bottomUp += "#define $A" + std::to_string(i) + " " + prev + prev + prev + prev + "\n";
    }
    bottomUp += "<region> sample=$A12.wav\n";
    const auto startedBottom = std::chrono::steady_clock::now();
    const auto bottomResult = parseSfz(bottomUp, files({}));
    CHECK(std::chrono::steady_clock::now() - startedBottom < std::chrono::seconds(1));
    CHECK_FALSE(bottomResult.has_value());

    // Top-down cascading #define bomb (reverse order): single-pass substitution
    // applies each match once and never cascades across steps.
    std::string topDown;
    for (int i = 24; i >= 1; --i) {
        const std::string prev = "$A" + std::to_string(i - 1);
        topDown += "#define $A" + std::to_string(i) + " " + prev + prev + "\n";
    }
    topDown += "#define $A0 xxxxxxxxxxxxxxxx\n";
    topDown += "<region> sample=$A24.wav\n";
    const auto startedTop = std::chrono::steady_clock::now();
    const auto topResult = parseSfz(topDown, files({}));
    CHECK(std::chrono::steady_clock::now() - startedTop < std::chrono::seconds(1));
    REQUIRE(topResult.has_value());
    REQUIRE(topResult->regions.size() == 1);
    CHECK(topResult->regions[0].sample == "$A23$A23.wav");

    // Horizontal expansion bomb: one line expanding a large macro past maxLineLength.
    const std::string horizontal =
        "#define $BIG " + std::string(40000, 'a') + "\n" + "<region> sample=$BIG$BIG\n";
    const auto startedHorizontal = std::chrono::steady_clock::now();
    CHECK_FALSE(parseSfz(horizontal, files({})).has_value());
    CHECK(std::chrono::steady_clock::now() - startedHorizontal < std::chrono::seconds(1));

    // Cumulative expanded byte budget across multiple lines.
    SfzParseBudget tinyBudget;
    tinyBudget.maxLineLength = 256;
    tinyBudget.maxPreprocessedBytes = 500;
    const std::string multiLine = "#define $PAD " + std::string(200, 'x') + "\n" +
                                  "<region> sample=$PAD\n<region> sample=$PAD\n"
                                  "<region> sample=$PAD\n";
    CHECK_FALSE(parseSfzBounded(multiLine, files({}), tinyBudget).has_value());
}

TEST_CASE("SFZ: many #defines stay linear and obey count and longest-name-first rules",
          "[audio][sfz]") {
    using ghostnote::audio::detail::parseSfzBounded;
    using ghostnote::audio::detail::SfzParseBudget;

    std::string sfz = "#define $VEL 80\n#define $VELOCITY 100\n";
    for (int i = 0; i < 4000; ++i) {
        sfz += "#define $K" + std::to_string(i) + " " + std::to_string(i % 128) + "\n";
    }
    sfz += "<region> sample=a.wav hivel=$VELOCITY lovel=$VEL key=$K60\n";

    const auto started = std::chrono::steady_clock::now();
    const auto program = parseSfz(sfz, files({}));
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(1));
    REQUIRE(program.has_value());
    REQUIRE(program->regions.size() == 1);
    CHECK(program->regions[0].hiVel == 100);
    CHECK(program->regions[0].loVel == 80);
    CHECK(program->regions[0].loKey == 60);

    // Exceeding the define entry cap is refused cleanly.
    SfzParseBudget smallDefines;
    smallDefines.maxDefines = 3;
    CHECK(parseSfzBounded("#define $A 1\n#define $B 2\n#define $C 3\n<region> sample=a.wav\n",
                          files({}), smallDefines)
              .has_value());
    CHECK_FALSE(
        parseSfzBounded(
            "#define $A 1\n#define $B 2\n#define $C 3\n#define $D 4\n<region> sample=a.wav\n",
            files({}), smallDefines)
            .has_value());
}

TEST_CASE("SFZ: preprocessing budgets cap include count, line length and total bytes",
          "[audio][sfz]") {
    using ghostnote::audio::detail::parseSfzBounded;
    using ghostnote::audio::detail::SfzParseBudget;

    // Flat fan-out of 4097 includes at depth 1 (under depth limit 16) is refused fast.
    std::string manyIncludes;
    for (int i = 0; i < 4097; ++i) {
        manyIncludes += "#include \"leaf.sfz\"\n";
    }
    const auto startedInc = std::chrono::steady_clock::now();
    const auto fanOut = parseSfz(manyIncludes, files({{"leaf.sfz", "// empty\n"}}));
    CHECK(std::chrono::steady_clock::now() - startedInc < std::chrono::seconds(1));
    CHECK_FALSE(fanOut.has_value());

    // The lines that include and the files they reach are counted apart.
    SfzParseBudget incBudget;
    incBudget.maxIncludeLines = 3;
    incBudget.maxIncludeFiles = 2;
    const auto twoFiles = files({{"a.sfz", "<region> sample=a.wav\n"},
                                 {"b.sfz", "<region> sample=b.wav\n"},
                                 {"c.sfz", "<region> sample=c.wav\n"}});
    CHECK(parseSfzBounded("#include \"a.sfz\"\n#include \"b.sfz\"\n#include \"a.sfz\"\n", twoFiles,
                          incBudget)
              .has_value());
    CHECK_FALSE(parseSfzBounded("#include \"a.sfz\"\n#include \"b.sfz\"\n#include \"c.sfz\"\n",
                                twoFiles, incBudget)
                    .has_value());
    CHECK_FALSE(parseSfzBounded("#include \"a.sfz\"\n#include \"a.sfz\"\n#include "
                                "\"a.sfz\"\n#include \"a.sfz\"\n",
                                twoFiles, incBudget)
                    .has_value());

    // Excessive single line length is refused fast.
    const std::string longLine = "<region> sample=" + std::string(65537, 'a') + ".wav\n";
    const auto startedLine = std::chrono::steady_clock::now();
    CHECK_FALSE(parseSfz(longLine, files({})).has_value());
    CHECK(std::chrono::steady_clock::now() - startedLine < std::chrono::seconds(1));

    SfzParseBudget lineBudget;
    lineBudget.maxLineLength = 24;
    CHECK(parseSfzBounded("<region> sample=1234.wav\n", files({}), lineBudget).has_value());
    CHECK_FALSE(parseSfzBounded("<region> sample=12345.wav\n", files({}), lineBudget).has_value());

    // Excessive total preprocessed bytes across includes is refused fast.
    const std::string oneMiBLine = "// " + std::string(1020, 'x') + "\n";
    std::string oneMiBChunk;
    oneMiBChunk.reserve(1U << 20U);
    while (oneMiBChunk.size() < (1U << 20U)) {
        oneMiBChunk += oneMiBLine;
    }
    std::string bigIncludes;
    for (int i = 0; i < 33; ++i) {
        bigIncludes += "#include \"chunk.sfz\"\n";
    }
    const auto startedBytes = std::chrono::steady_clock::now();
    const auto bigResult = parseSfz(bigIncludes, files({{"chunk.sfz", oneMiBChunk}}));
    CHECK(std::chrono::steady_clock::now() - startedBytes < std::chrono::seconds(5));
    REQUIRE_FALSE(bigResult.has_value());
    CHECK(bigResult.error().find("preprocessing limit") != std::string::npos);

    SfzParseBudget byteBudget;
    byteBudget.maxPreprocessedBytes = 50;
    CHECK(parseSfzBounded("<region> sample=a.wav\n", files({}), byteBudget).has_value());
    CHECK_FALSE(parseSfzBounded("#include \"b.sfz\"\n",
                                files({{"b.sfz", "<region> sample=aaaaaaaaaaaaaaaaaaaaaa.wav\n"}}),
                                byteBudget)
                    .has_value());
}

TEST_CASE("SFZ: numeric opcodes are clamped and non-finite or overflowing values are refused",
          "[audio][sfz]") {
    const std::string hugeNumber = "1" + std::string(400, '0');
    const SfzProgram program = parse(
        "<region> sample=a.wav transpose=100000 tune=999999 pitch_keytrack=999999 volume=999 "
        "amplitude=999999 amp_veltrack=999 amp_keytrack=999 ampeg_delay=999 ampeg_attack=999 "
        "ampeg_hold=999 ampeg_decay=999 ampeg_sustain=999 ampeg_release=999 rt_decay=-500 "
        "ampeg_release_tail=999 ampeg_release_tail_time=-3 drag_follow=999 "
        "tune_oncc1=999999\n"
        "<region> sample=b.wav transpose=-100000 tune=-999999 pitch_keytrack=-999999 volume=-999 "
        "amplitude=-50 amp_veltrack=-999 amp_keytrack=-999 ampeg_attack=-5 rt_decay=99999\n"
        "<region> sample=c.wav tune=nan pitch_keytrack=inf volume=-inf ampeg_release=" +
        hugeNumber + " amp_velcurve_64=nan tune_oncc1=" + hugeNumber + "\n");

    REQUIRE(program.regions.size() == 3);

    const auto& hi = program.regions[0];
    CHECK(hi.transpose == 127);
    CHECK(hi.tune == 12700.0);
    CHECK(hi.pitchKeytrack == 1200.0);
    CHECK(hi.volume == 48.0);
    CHECK(hi.amplitude == 1000.0);
    CHECK(hi.ampVeltrack == 100.0);
    CHECK(hi.ampKeytrack == 24.0);
    CHECK(hi.ampegDelay == 100.0);
    CHECK(hi.ampegAttack == 100.0);
    CHECK(hi.ampegHold == 100.0);
    CHECK(hi.ampegDecay == 100.0);
    CHECK(hi.ampegSustain == 100.0);
    CHECK(hi.ampegRelease == 100.0);
    CHECK(hi.releaseTail == 100.0);
    CHECK(hi.releaseTailTime == 0.0);
    CHECK(hi.dragFollow == 144.0);
    CHECK(hi.rtDecay == 0.0);
    REQUIRE(hi.ccModulations.size() == 1);
    CHECK(hi.ccModulations[0].depth == 12700.0);

    const auto& lo = program.regions[1];
    CHECK(lo.transpose == -127);
    CHECK(lo.tune == -12700.0);
    CHECK(lo.pitchKeytrack == -1200.0);
    CHECK(lo.volume == -144.0);
    CHECK(lo.amplitude == 0.0);
    CHECK(lo.ampVeltrack == -100.0);
    CHECK(lo.ampKeytrack == -96.0);
    CHECK(lo.ampegAttack == 0.0);
    CHECK(lo.rtDecay == 200.0);

    const auto& nonFinite = program.regions[2];
    CHECK(std::isfinite(nonFinite.tune));
    CHECK(nonFinite.tune == 0.0);
    CHECK(nonFinite.pitchKeytrack == 100.0);
    CHECK(nonFinite.volume == 0.0);
    CHECK(nonFinite.ampegRelease == 0.001);
    CHECK(nonFinite.ampVelcurve.empty());
    CHECK(nonFinite.ccModulations.empty());

    // Extreme key octave cannot trigger signed integer overflow.
    CHECK_FALSE(sfzKey("c2147483647").has_value());
    CHECK_FALSE(sfzKey("c-2147483648").has_value());
}
