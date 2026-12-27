// SPDX-License-Identifier: AGPL-3.0-or-later
// The rigs that come with Ghostnote (ADR-0437): each loads and renders at the
// rates a song plays at, its four macros move what they say, they come out
// about as loud as the track without them, and each costs something that can be predicted.
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_level.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

namespace {

// A guitar playing a low note, a high one and a chord's worth of two more.
core::Song guitarThrough(core::Rig rig) {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(2);
    const int notes[4] = {45, 64, 52, 71};
    for (std::size_t m = 0; m < 2; ++m) {
        core::Beat first{.duration = core::Duration(core::NoteValue::Half)};
        first.notes = {core::Note{.pitch = core::Pitch::fromMidi(notes[2 * m])}};
        core::Beat second{.duration = core::Duration(core::NoteValue::Half)};
        second.notes = {core::Note{.pitch = core::Pitch::fromMidi(notes[(2 * m) + 1])}};
        song.track(0).staff(0).measure(m).voices[0].beats = {first, second};
    }
    rig.id = 1;
    song.setRigs(0, {std::move(rig)});
    return song;
}

std::vector<float> rendered(const core::Song& song, double rate) {
    const audio::Sequence sequence(song);
    audio::OfflineRenderer renderer(song, sequence, {.sampleRate = rate, .tail = 0.5});
    return renderer.renderRest();
}

double rmsDb(const std::vector<float>& samples) {
    double sum = 0.0;
    for (const float sample : samples) {
        REQUIRE(std::isfinite(sample));
        sum += static_cast<double>(sample) * static_cast<double>(sample);
    }
    return 10.0 * std::log10((sum / static_cast<double>(samples.size())) + 1e-20);
}

core::Rig withMacro(core::Rig rig, std::uint8_t slot, double value) {
    for (core::RigMacro& macro : rig.macros) {
        if (macro.slot == slot) {
            macro.value = value;
        }
    }
    return rig;
}

std::vector<float> renderedAt(const core::Rig& rig, std::uint8_t slot, double value) {
    return rendered(guitarThrough(withMacro(rig, slot, value)), 48000.0);
}

void checkChangesTheSound(std::uint8_t slot) {
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        CAPTURE(each.name);
        CHECK(renderedAt(each.rig, slot, 0.0) != renderedAt(each.rig, slot, 1.0));
    }
}

} // namespace

TEST_CASE("Built-in rigs: each renders sound at 48 and 44.1 kHz", "[audio][rig][builtin]") {
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        for (const double rate : {48000.0, 44100.0}) {
            CAPTURE(each.name, rate);
            const std::vector<float> out = rendered(guitarThrough(each.rig), rate);
            REQUIRE_FALSE(out.empty());
            CHECK(rmsDb(out) > -60.0);
            CHECK(*std::ranges::max_element(out) < 2.0f);
        }
    }
}

// One test for each macro: the tests of a suite run side by side, and all the
// macros of all the rigs in one took nearly two minutes.
TEST_CASE("Built-in rigs: the level macro moves the level", "[audio][rig][builtin]") {
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        CAPTURE(each.name);
        // 12 dB across its whole travel, the end at 0 above the end at 1.
        const double level = rmsDb(renderedAt(each.rig, core::kRigMacroLevel, 1.0)) -
                             rmsDb(renderedAt(each.rig, core::kRigMacroLevel, 0.0));
        CHECK(level > 10.5);
        CHECK(level < 13.5);
    }
}

TEST_CASE("Built-in rigs: the gain macro changes the sound", "[audio][rig][builtin]") {
    checkChangesTheSound(core::kRigMacroGain);
}

TEST_CASE("Built-in rigs: the tone macro changes the sound", "[audio][rig][builtin]") {
    checkChangesTheSound(core::kRigMacroTone);
}

TEST_CASE("Built-in rigs: the ambience macro changes the sound", "[audio][rig][builtin]") {
    checkChangesTheSound(core::kRigMacroAmbience);
}

// How loud a phrase of `preset`'s own notes plays, through `rig` or none.
double loudness(const char* preset, const core::Rig* rig) {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset(preset)));
    song.appendMeasures(2);
    const int low = song.track(0).staff(0).tuning()->midiAt(3, 2);
    for (std::size_t m = 0; m < 2; ++m) {
        auto& beats = song.track(0).staff(0).measure(m).voices[0].beats;
        beats.clear();
        for (const int step : {0, 4, 7, 12}) {
            core::Beat beat{.duration = core::Duration(core::NoteValue::Quarter)};
            beat.notes = {core::Note{.pitch = core::Pitch::fromMidi(low + step)}};
            beats.push_back(std::move(beat));
        }
    }
    if (rig != nullptr) {
        song.setRigs(0, {*rig});
    }
    const audio::Sequence sequence(song);
    audio::OfflineRenderer renderer(
        song, sequence,
        {.sampleRate = 48000.0, .bank = audio::levelledBank(nullptr), .master = false});
    audio::LoudnessMeter meter(48000.0);
    meter.add(renderer.renderRest());
    return meter.integrated();
}

TEST_CASE("Built-in rigs: a track is about as loud through any of them as through none",
          "[audio][rig][builtin]") {
    // ADR-0506: adding a rig is no move of the fader.
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        const std::string_view name = each.name;
        const char* preset = name == "bass"       ? "electric-bass"
                             : name == "acoustic" ? "acoustic-guitar"
                             : name == "clean"    ? "electric-guitar"
                                                  : "distortion-guitar"; // the amps that distort
        core::Rig rig = each.rig;
        rig.id = 1;
        const double with = loudness(preset, &rig);
        const double without = loudness(preset, nullptr);
        CAPTURE(each.name, with, without);
        CHECK(std::abs(with - without) < 3.0);
    }
}

TEST_CASE("Built-in rigs: each block's cost can be predicted once timed", "[audio][rig][builtin]") {
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        CAPTURE(each.name);
        audio::MemoryCostStore store;
        (void)audio::probeCosts(store, each.rig, 48000.0, nullptr);
        const audio::RigCost cost = audio::predictedCost(each.rig, 48000.0, store);
        CHECK(cost.unmeasured == 0);
        CHECK(cost.share > 0.0);
    }
}
