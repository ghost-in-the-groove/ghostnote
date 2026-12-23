// SPDX-License-Identifier: AGPL-3.0-or-later
// What Guitar Pro 6 to 8 sounds hold of amps and pedals, read into a track's
// rig (ADR-0433). The file is written by tests/corpus/gp/generate.py.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/guitar_pro.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace core = ghostnote::core;
using core::EffectKind;
using ghostnote::io::ImportResult;

namespace {

ImportResult load(const std::string& name) {
    auto result = ghostnote::io::importGuitarProFile(std::filesystem::path(GHOSTNOTE_CORPUS_DIR) /
                                                     "gp" / name);
    if (!result) {
        FAIL(result.error().message);
    }
    return *result;
}

bool has(const ImportResult& result, const std::string& line) {
    return std::ranges::contains(ghostnote::core::toStrings(result.warnings), line);
}

std::vector<EffectKind> kinds(const core::Rig& rig) {
    std::vector<EffectKind> out;
    for (const core::RigBlock& block : rig.blocks) {
        out.push_back(block.effect.kind);
    }
    return out;
}

} // namespace

TEST_CASE("Guitar Pro rig: a sound's effect chain is the track's rig, in order",
          "[io][guitarpro][rig]") {
    const ImportResult result = load("rig-chain.gp");
    const core::Song& song = result.song;
    REQUIRE(song.trackCount() == 7);
    REQUIRE(song.track(0).rigs().size() == 1);
    const core::Rig& rig = song.track(0).rigs()[0];
    // The drive, the amp and its cabinet, the equaliser with a band moved, the
    // chorus, the reverb; the bypassed wah, the input's level and the pedal
    // with no counterpart are not blocks.
    CHECK(kinds(rig) == std::vector{EffectKind::Overdrive, EffectKind::Amp, EffectKind::Cabinet,
                                    EffectKind::Equalizer, EffectKind::Chorus, EffectKind::Reverb});
    CHECK(rig.name == "Overdriven Guitar");
    core::checkRigs(song.track(0).rigs());
}

TEST_CASE("Guitar Pro rig: the settings Guitar Pro's values give", "[io][guitarpro][rig]") {
    const ImportResult result = load("rig-chain.gp");
    const core::Rig& rig = result.song.track(0).rigs()[0];
    // The first knob of a drive pedal is its drive, over the pedal's range.
    CHECK(rig.blocks[0].effect.values[core::DrivePedalParameter::kDrive] == 0.85 * 48.0);
    // An amp: its gain, and a voicing guessed from the name (a classic stack).
    const core::Effect& amp = rig.blocks[1].effect;
    CHECK(amp.values[core::AmpParameter::kGain] == 45.0);
    CHECK(amp.values[core::AmpParameter::kVoicing] ==
          static_cast<double>(core::AmpVoicing::Crunch));
    // Its cabinet plays no file: Guitar Pro's responses are not ours.
    CHECK(rig.blocks[2].files.empty());
    // The graphic equaliser: one band moved up by half of its 12 dB, a bell at 1 kHz.
    const core::Effect& eq = rig.blocks[3].effect;
    using E = core::EqParameter;
    CHECK(eq.values[E::of(0, E::kShape)] == static_cast<double>(core::EqShape::Bell));
    CHECK(eq.values[E::of(0, E::kFrequency)] == 1000.0);
    CHECK(eq.values[E::of(0, E::kGain)] == 6.0);
    CHECK(eq.values[E::of(1, E::kShape)] == static_cast<double>(core::EqShape::None));
    // A clean amp is voiced clean.
    const core::Rig& clean = result.song.track(2).rigs()[0];
    CHECK(clean.blocks[0].effect.values[core::AmpParameter::kVoicing] ==
          static_cast<double>(core::AmpVoicing::Clean));
}

TEST_CASE("Guitar Pro rig: a chain with nothing heard leaves the track with no rig",
          "[io][guitarpro][rig]") {
    const ImportResult result = load("rig-chain.gp");
    // The bass: the input's level, a flat pedal equaliser and a bypassed compressor.
    CHECK(result.song.track(1).rigs().empty());
    // The studio chain every sound carries is no pedal or amp.
    CHECK(result.song.track(3).rigs().empty());
    // A sound with no chain at all.
    CHECK(result.song.track(4).rigs().empty());
}

TEST_CASE("Guitar Pro rig: what has no counterpart is reported", "[io][guitarpro][rig]") {
    const ImportResult result = load("rig-chain.gp");
    CHECK(has(result, "Guitar: effect E99_PitchOctaver dropped"));
    // A bass equaliser pedal whose layout is not known, moved from rest.
    CHECK(has(result, "Clean: effect E31_EqBEq dropped"));
    // The bypassed wah, the input's level and the flat pedal equaliser are no loss.
    CHECK_FALSE(has(result, "Guitar: effect E12_WahCry dropped"));
    CHECK_FALSE(has(result, "Guitar: effect I01_VolumeAndPan dropped"));
    CHECK_FALSE(has(result, "Bass: effect E30_EqGEq dropped"));
    // The seven-band pedal equaliser with a band moved is read.
    const core::Rig& clean = result.song.track(2).rigs()[0];
    CHECK(kinds(clean) == std::vector{EffectKind::Amp, EffectKind::Cabinet, EffectKind::Equalizer,
                                      EffectKind::Tremolo});
}

TEST_CASE("Guitar Pro rig: the sounds a track switches to are its rigs, changed to where "
          "the file switches",
          "[io][guitarpro][rig]") {
    const ImportResult result = load("rig-chain.gp");
    const core::Track& track = result.song.track(5);
    // The clean sound it starts with, the crunch and the plain one: three rigs,
    // named after the sounds, the plain one with no block.
    REQUIRE(track.rigs().size() == 3);
    CHECK(track.rigs()[0].name == "Clean Guitar");
    CHECK(track.rigs()[1].name == "Crunch Guitar");
    CHECK(track.rigs()[2].name == "Plain Guitar");
    CHECK(kinds(track.rigs()[1]) ==
          std::vector{EffectKind::Overdrive, EffectKind::Amp, EffectKind::Cabinet});
    CHECK(track.rigs()[2].blocks.empty());
    // The switch to the crunch sound again, right after itself, changes nothing.
    REQUIRE(track.rigChanges().size() == 3);
    CHECK(track.rigChanges()[0].measure == 1);
    CHECK(track.rigChanges()[0].rig == track.rigs()[1].id);
    CHECK(track.rigChanges()[1].measure == 2);
    CHECK(track.rigChanges()[1].offset == ghostnote::core::Fraction(1, 2));
    CHECK(track.rigChanges()[1].rig == track.rigs()[2].id);
    CHECK(track.rigChanges()[2].measure == 3);
    CHECK(track.rigChanges()[2].rig == track.rigs()[1].id);
    // A track whose sounds hold no pedal or amp has no rig, switches or not.
    CHECK(result.song.track(4).rigChanges().empty());
}

TEST_CASE("Guitar Pro rig: a track holds eight rigs at most", "[io][guitarpro][rig]") {
    const ImportResult result = load("rig-chain.gp");
    const core::Track& track = result.song.track(6);
    CHECK(track.rigs().size() == core::kMaxRigs);
    // The sounds beyond the eighth are told, and their switches left out.
    CHECK(has(result, "Many: sounds beyond the 8th rig dropped"));
    CHECK(track.rigChanges().size() == core::kMaxRigs - 1);
    CHECK_FALSE(has(result, "Switch: sounds beyond the 8th rig dropped"));
}
