// SPDX-License-Identifier: AGPL-3.0-or-later
// The rigs that come with Ghostnote (ADR-0437): each loads and renders at the
// rates a song plays at, its four macros move what they say, they come out at
// about one level, and each costs something that can be predicted.
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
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

TEST_CASE("Built-in rigs: all come out near one level", "[audio][rig][builtin]") {
    double lowest = 1e9;
    double highest = -1e9;
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        const double level = rmsDb(rendered(guitarThrough(each.rig), 48000.0));
        INFO(each.name << " " << level << " dB");
        lowest = std::min(lowest, level);
        highest = std::max(highest, level);
    }
    UNSCOPED_INFO("spread " << (highest - lowest));
    CHECK(highest - lowest < 4.0); // within 2 dB of the middle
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
