// SPDX-License-Identifier: AGPL-3.0-or-later
// What an SFZ library answers to, for the MIDI export as it sounds (ADR-0445):
// its techniques found without its samples, and the controls of the library
// each track of a song plays through.
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <expected>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

namespace core = ghostnote::core;
using core::Technique;
using ghostnote::audio::parseSfz;
using ghostnote::audio::SfzLibrary;
using ghostnote::audio::SfzTechniques;
using ghostnote::audio::SfzTracks;

SfzTechniques techniquesOf(std::string_view text) {
    auto program = parseSfz(text, [](std::string_view) -> std::expected<std::string, std::string> {
        return std::unexpected(std::string("no includes here"));
    });
    REQUIRE(program.has_value());
    return ghostnote::audio::sfzTechniques(*program);
}

core::Track trackOf(const char* name, core::InstrumentKind kind, int program) {
    return core::Track(name, core::Instrument{.name = name, .kind = kind, .midiProgram = program},
                       {core::Staff(core::Clef::Treble8vb, core::Tuning::preset("guitar"))});
}

} // namespace

TEST_CASE(
    "SFZ techniques: the keyswitches a library names for its techniques are found, and the one "
    "that brings plain notes back",
    "[audio][sfz][midi]") {
    const SfzTechniques found =
        techniquesOf("<global> sw_lokey=24 sw_hikey=30 sw_default=24 lokey=40 hikey=80\n"
                     "<group> sw_last=24 sw_label=Sustain\n<region> sample=*sine\n"
                     "<group> sw_last=25 sw_label=Palm Mute\n<region> sample=*sine\n"
                     "<group> sw_last=26 sw_label=Dead Notes\n<region> sample=*sine\n"
                     "<group> sw_last=27 sw_label=Harmonics\n<region> sample=*sine\n"
                     "<group> sw_last=28 sw_label=Tapping\n<region> sample=*sine\n"
                     "<group> sw_last=29 sw_label=Slap\n<region> sample=*sine\n"
                     "<group> sw_last=30 sw_label=Pop\n<region> sample=*sine\n");
    CHECK(found.of(Technique::Plain).keyswitch == 24);
    CHECK(found.of(Technique::PalmMute).keyswitch == 25);
    CHECK(found.of(Technique::Dead).keyswitch == 26);
    CHECK(found.of(Technique::Harmonic).keyswitch == 27);
    CHECK(found.of(Technique::Tap).keyswitch == 28);
    CHECK(found.of(Technique::Slap).keyswitch == 29);
    CHECK(found.of(Technique::Pop).keyswitch == 30);
}

TEST_CASE(
    "SFZ techniques: plain notes' keyswitch is the default one, else one named for plain notes",
    "[audio][sfz][midi]") {
    // The default keyswitch has no name that says it: it is the one.
    const SfzTechniques byDefault =
        techniquesOf("<global> sw_default=26\n"
                     "<group> sw_last=26 sw_label=Strummed\n<region> sample=*sine\n"
                     "<group> sw_last=27 sw_label=Palm Mute\n<region> sample=*sine\n");
    CHECK(byDefault.of(Technique::Plain).keyswitch == 26);
    // Without a default, a name does it.
    const SfzTechniques byName =
        techniquesOf("<group> sw_last=24 sw_label=Open\n<region> sample=*sine\n"
                     "<group> sw_last=25 sw_label=Palm Mute\n<region> sample=*sine\n");
    CHECK(byName.of(Technique::Plain).keyswitch == 24);
    CHECK(byName.of(Technique::PalmMute).keyswitch == 25);
    // A technique's own name is not a way back: no plain keyswitch to find.
    const SfzTechniques none =
        techniquesOf("<group> sw_last=25 sw_label=Open Palm Mute\n<region> sample=*sine\n");
    CHECK_FALSE(none.of(Technique::Plain).found());
    CHECK(none.of(Technique::PalmMute).keyswitch == 25);
    // A library with no keyswitches has no techniques.
    const SfzTechniques plainLibrary = techniquesOf("<region> sample=*sine\n");
    CHECK_FALSE(plainLibrary.of(Technique::Plain).found());
    CHECK_FALSE(plainLibrary.of(Technique::PalmMute).found());
    CHECK_FALSE(plainLibrary.of(Technique::Slap).found());
}

TEST_CASE("SFZ techniques: a file's techniques are read without its samples, each path once",
          "[audio][sfz][midi]") {
    const std::filesystem::path folder = ghostnote::testing::temporaryPath("sfz-techniques");
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    {
        // The sample named does not exist: a bank could not be made of it.
        std::ofstream file(folder / "lib.sfz");
        file << "<global> sw_default=24\n<group> sw_last=24 sw_label=Sustain\n"
                "<region> sample=nothing.wav\n<group> sw_last=25 sw_label=Palm Mute\n"
                "<region> sample=nothing.wav\n";
    }
    const auto found = ghostnote::audio::readSfzTechniques(folder / "lib.sfz");
    REQUIRE(found.has_value());
    CHECK(found->of(Technique::PalmMute).keyswitch == 25);
    CHECK(found->of(Technique::Plain).keyswitch == 24);
    const std::vector<ghostnote::audio::SfzLayerSpec> specs{
        {.path = folder / "lib.sfz", .tracks = SfzTracks::Guitars},
        {.path = folder / "lib.sfz", .tracks = SfzTracks::Basses}};
    const auto libraries = ghostnote::audio::readSfzLibraries(specs);
    REQUIRE(libraries.has_value());
    REQUIRE(libraries->size() == 2);
    CHECK((*libraries)[0].tracks == SfzTracks::Guitars);
    CHECK((*libraries)[1].tracks == SfzTracks::Basses);
    CHECK((*libraries)[1].techniques.of(Technique::PalmMute).keyswitch == 25);
    const auto missing = ghostnote::audio::readSfzTechniques(folder / "absent.sfz");
    CHECK_FALSE(missing.has_value());
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
}

TEST_CASE("SFZ techniques: each track gets the controls of the library that plays it, the last "
          "layer first",
          "[audio][sfz][midi]") {
    core::Song song;
    song.addTrack(trackOf("Guitar", core::InstrumentKind::Fretted, 29));
    song.addTrack(trackOf("Bass", core::InstrumentKind::Fretted, 33));
    song.addTrack(trackOf("Piano", core::InstrumentKind::Keyboard, 0));
    song.addTrack(core::Track(
        "Drums", core::Instrument{.name = "Drums", .kind = core::InstrumentKind::Percussion},
        {core::Staff(core::Clef::Percussion, core::Tuning::preset("guitar"))}));
    const SfzTechniques palm =
        techniquesOf("<group> sw_last=24 sw_label=Sustain\n<region> sample=*sine\n"
                     "<group> sw_last=25 sw_label=Palm Mute\n<region> sample=*sine\n");
    const SfzTechniques slap =
        techniquesOf("<group> sw_last=20 sw_label=Open\n<region> sample=*sine\n"
                     "<group> sw_last=21 sw_label=Slap\n<region> sample=*sine\n"
                     "<group> sw_last=22 sw_label=Pop\n<region> sample=*sine\n");
    const SfzTechniques knob = techniquesOf("<region> sample=*sine\n");
    const std::vector<SfzLibrary> libraries{{.tracks = SfzTracks::Pitched, .techniques = palm},
                                            {.tracks = SfzTracks::Basses, .techniques = slap}};
    const auto tables = ghostnote::audio::trackTechniques(song, libraries);
    REQUIRE(tables.size() == 4);
    // The guitar and the piano: the pitched library's.
    CHECK(tables[0].of(Technique::PalmMute).keyswitch == 25);
    CHECK(tables[0].of(Technique::Plain).keyswitch == 24);
    CHECK(tables[0].carries(Technique::PalmMute));
    CHECK_FALSE(tables[0].carries(Technique::Slap));
    CHECK(tables[2] == tables[0]);
    // The bass: the basses' library took it from the pitched one.
    CHECK(tables[1].of(Technique::Slap).keyswitch == 21);
    CHECK(tables[1].of(Technique::Pop).keyswitch == 22);
    CHECK(tables[1].carries(Technique::Pop));
    CHECK_FALSE(tables[1].carries(Technique::PalmMute));
    // Drums are nobody's.
    CHECK_FALSE(tables[3].any());
    // A library with no keyswitch or controller brings nothing; a keyswitch with no way back is not
    // carried.
    const auto bare = ghostnote::audio::trackTechniques(
        song, std::vector<SfzLibrary>{{.tracks = SfzTracks::Guitars, .techniques = knob}});
    CHECK_FALSE(bare[0].any());
    SfzTechniques noWayBack = palm;
    noWayBack.of(Technique::Plain) = {};
    const auto stuck = ghostnote::audio::trackTechniques(
        song, std::vector<SfzLibrary>{{.tracks = SfzTracks::Guitars, .techniques = noWayBack}});
    CHECK(stuck[0].of(Technique::PalmMute).keyswitch == 25);
    CHECK_FALSE(stuck[0].carries(Technique::PalmMute));
    CHECK_FALSE(stuck[0].any());
}

TEST_CASE("SFZ techniques: a muting controller is a palm mute that needs no way back",
          "[audio][sfz][midi]") {
    const SfzTechniques found = techniquesOf("<control> label_cc70=Muting\n"
                                             "<region> sample=*silence hicc70=63\n"
                                             "<region> sample=*sine locc70=64\n");
    core::Song song;
    song.addTrack(trackOf("Guitar", core::InstrumentKind::Fretted, 29));
    const auto tables = ghostnote::audio::trackTechniques(
        song, std::vector<SfzLibrary>{{.tracks = SfzTracks::Pitched, .techniques = found}});
    CHECK(tables[0].of(Technique::PalmMute).cc == 70);
    CHECK(tables[0].of(Technique::PalmMute).keyswitch == -1);
    CHECK_FALSE(tables[0].of(Technique::Plain).found());
    CHECK(tables[0].carries(Technique::PalmMute));
    CHECK(tables[0].any());
}
