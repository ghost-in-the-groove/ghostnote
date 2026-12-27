// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::core {
namespace {

using Amp = AmpParameter;
using Cab = CabinetParameter;
using Gate = GateParameter;
using Rev = ReverbParameter;
using Del = DelayParameter;
using Eq = EqParameter;

struct Setting {
    std::size_t parameter;
    double value;
};

// A rig being put together: blocks in a row, then macros.
class Builder {
public:
    Builder(std::string name) { rig_.name = std::move(name); }

    // A block of `kind`, set by the preset `preset` of its kind when it has
    // one, then by `settings`. Returns its identifier.
    RigBlockId add(EffectKind kind, std::string_view preset, std::vector<Setting> settings = {}) {
        RigBlock block{.id = rig_.nextBlock++, .effect = Effect::of(kind)};
        if (!preset.empty()) {
            const auto found = findPreset(kind, preset);
            if (!found) {
                throw std::logic_error("built-in rig: no such preset");
            }
            for (const ParameterValue& set : effectPresets(kind)[*found].values) {
                block.effect.values[set.parameter] = set.value;
            }
            if (kind == EffectKind::Amp) {
                block.circuit = static_cast<std::uint8_t>(*found);
            }
        }
        for (const Setting& set : settings) {
            block.effect.values[set.parameter] = set.value;
        }
        rig_.blocks.push_back(std::move(block));
        return rig_.blocks.back().id;
    }

    // A cabinet that plays the cabinet that comes with the program.
    RigBlockId cabinet(std::string_view name) {
        const RigBlockId id = add(EffectKind::Cabinet, {});
        const auto found = findBuiltinCabinet(name);
        if (!found) {
            throw std::logic_error("built-in rig: no such cabinet");
        }
        rig_.blocks.back().files = {builtinCabinetAsset(*found)};
        return id;
    }

    // A macro whose middle is where the blocks are set to be: each target
    // runs from `from` to `to`, and the block's own value is put where the
    // macro's value says.
    void macro(std::uint8_t slot, std::string name,
               std::vector<std::tuple<RigBlockId, std::size_t, double, double>> targets) {
        RigMacro macro{.slot = slot, .name = std::move(name), .value = 0.5};
        for (const auto& [block, parameter, from, to] : targets) {
            macro.targets.push_back(
                {.block = block, .parameter = parameter, .from = from, .to = to});
            rig_.blocks[*rig_.indexOf(block)].effect.values[parameter] = from + (0.5 * (to - from));
        }
        rig_.macros.push_back(std::move(macro));
    }

    void snapshot(std::uint8_t slot, std::string name,
                  std::vector<std::pair<std::uint8_t, double>> macros,
                  std::vector<std::pair<RigBlockId, bool>> switches = {}) {
        RigSnapshot snapshot{.slot = slot, .name = std::move(name)};
        for (const auto& [macro, value] : macros) {
            snapshot.macros.push_back({.macro = macro, .value = value});
        }
        for (const auto& [block, bypassed] : switches) {
            snapshot.switches.push_back({.block = block, .bypassed = bypassed});
        }
        rig_.snapshots.push_back(std::move(snapshot));
    }

    Rig take() {
        std::ranges::sort(rig_.macros, {}, &RigMacro::slot);
        return std::move(rig_);
    }

private:
    Rig rig_;
};

// What the four macros of every rig do, as a rig's blocks say: the amp's gain
// and tone, the ambience of one or two blocks, and the level at the cabinet.
// `levelDb` is where the level macro stands in the middle: a track as loud as
// without the rig, or as a distortion guitar for the amps that distort,
// measured (ADR-0437, ADR-0506).
struct Voice {
    RigBlockId amp;
    RigBlockId cabinet;
    double gainFrom, gainTo;
    double levelDb;
};

void gainAndLevel(Builder& rig, const Voice& voice) {
    rig.macro(kRigMacroGain, "Gain", {{voice.amp, Amp::kGain, voice.gainFrom, voice.gainTo}});
    rig.macro(kRigMacroLevel, "Level",
              {{voice.cabinet, Cab::kLevel, voice.levelDb - 6.0, voice.levelDb + 6.0}});
}

// The tone macro: the treble and the presence up, the bass down, around the
// amp's own settings.
void tone(Builder& rig, RigBlockId amp, double bass, double treble, double presence) {
    rig.macro(kRigMacroTone, "Tone",
              {{amp, Amp::kTreble, treble - 20.0, treble + 20.0},
               {amp, Amp::kPresence, presence - 15.0, presence + 15.0},
               {amp, Amp::kBass, bass + 15.0, bass - 15.0}});
}

BuiltinRig clean() {
    Builder rig("Clean");
    const auto amp = rig.add(EffectKind::Amp, "sparkle");
    const auto cab = rig.cabinet("2x12-open");
    const auto verb = rig.add(EffectKind::Reverb, "plate");
    gainAndLevel(rig, {amp, cab, 10.0, 40.0, -2.1});
    tone(rig, amp, 55.0, 65.0, 40.0);
    rig.macro(kRigMacroAmbience, "Ambience",
              {{verb, Rev::kMix, 0.0, 30.0}, {verb, Rev::kDecay, 0.8, 2.4}});
    rig.snapshot(0, "Bright", {{kRigMacroTone, 0.85}});
    rig.snapshot(1, "Warm", {{kRigMacroTone, 0.15}, {kRigMacroGain, 0.3}});
    return {"clean",         "Clean",      "Open and sparkling, a plate on the end.",
            RigStyle::Clean, RigGain::Low, rig.take()};
}

BuiltinRig crunch() {
    Builder rig("Crunch");
    const auto amp = rig.add(EffectKind::Amp, "roar");
    const auto cab = rig.cabinet("2x12-closed");
    const auto verb = rig.add(EffectKind::Reverb, "room");
    gainAndLevel(rig, {amp, cab, 40.0, 80.0, -4.4});
    tone(rig, amp, 55.0, 55.0, 50.0);
    rig.macro(kRigMacroAmbience, "Ambience",
              {{verb, Rev::kMix, 0.0, 28.0}, {verb, Rev::kDecay, 0.5, 1.4}});
    rig.snapshot(0, "Edge of breakup", {{kRigMacroGain, 0.2}});
    rig.snapshot(1, "Rhythm", {{kRigMacroGain, 0.7}, {kRigMacroTone, 0.4}});
    return {"crunch",
            "Crunch",
            "The edge of breakup in a closed box, a small room behind.",
            RigStyle::Crunch,
            RigGain::Medium,
            rig.take()};
}

BuiltinRig lead() {
    Builder rig("Lead");
    const auto drive = rig.add(EffectKind::Overdrive, "boost");
    const auto amp = rig.add(EffectKind::Amp, "singing");
    const auto cab = rig.cabinet("4x12-closed");
    const auto echo = rig.add(EffectKind::Delay, "eighths");
    const auto verb = rig.add(EffectKind::Reverb, "hall");
    gainAndLevel(rig, {amp, cab, 50.0, 85.0, 1.8});
    tone(rig, amp, 50.0, 60.0, 45.0);
    rig.macro(kRigMacroAmbience, "Ambience",
              {{echo, Del::kMix, 0.0, 30.0}, {verb, Rev::kMix, 5.0, 30.0}});
    rig.snapshot(0, "Lead boost", {{kRigMacroGain, 0.85}, {kRigMacroLevel, 0.65}});
    rig.snapshot(1, "Rhythm", {{kRigMacroGain, 0.3}, {kRigMacroAmbience, 0.2}},
                 {{drive, true}, {echo, true}});
    return {"lead",         "Lead",        "A boosted, singing amp with an echo and a hall.",
            RigStyle::Lead, RigGain::High, rig.take()};
}

BuiltinRig metal() {
    Builder rig("Metal");
    const auto gate = rig.add(EffectKind::Gate, {},
                              {{Gate::kMode, static_cast<double>(GateMode::Level)},
                               {Gate::kThreshold, -50.0},
                               {Gate::kRange, -60.0}});
    (void)gate;
    const auto drive = rig.add(EffectKind::Distortion, "tight");
    (void)drive;
    const auto amp = rig.add(EffectKind::Amp, "modern");
    const auto cab = rig.cabinet("4x12-closed");
    const auto verb = rig.add(EffectKind::Reverb, "ambience");
    gainAndLevel(rig, {amp, cab, 65.0, 100.0, 1.9});
    tone(rig, amp, 60.0, 60.0, 55.0);
    rig.macro(kRigMacroAmbience, "Ambience",
              {{verb, Rev::kMix, 0.0, 22.0}, {verb, Rev::kDecay, 0.3, 1.0}});
    rig.snapshot(0, "Chug", {{kRigMacroGain, 0.5}, {kRigMacroTone, 0.35}});
    rig.snapshot(1, "Solo",
                 {{kRigMacroGain, 0.85}, {kRigMacroLevel, 0.65}, {kRigMacroAmbience, 0.7}});
    return {"metal",
            "Metal",
            "A gate, a tight drive, a modern amp, and a closed four by twelve.",
            RigStyle::Metal,
            RigGain::High,
            rig.take()};
}

BuiltinRig bass() {
    Builder rig("Bass");
    const auto squeeze = rig.add(EffectKind::Compressor, "pedal");
    (void)squeeze;
    const auto amp = rig.add(EffectKind::Amp, {},
                             {{Amp::kGain, 30.0},
                              {Amp::kBass, 60.0},
                              {Amp::kMiddle, 50.0},
                              {Amp::kTreble, 45.0},
                              {Amp::kPresence, 25.0},
                              {Amp::kVoicing, static_cast<double>(AmpVoicing::Clean)}});
    const auto cab = rig.cabinet("bass-4x10");
    const auto verb = rig.add(EffectKind::Reverb, "room");
    gainAndLevel(rig, {amp, cab, 10.0, 50.0, -1.9});
    tone(rig, amp, 60.0, 45.0, 25.0);
    rig.macro(kRigMacroAmbience, "Ambience",
              {{verb, Rev::kMix, 0.0, 18.0}, {verb, Rev::kDecay, 0.4, 1.0}});
    rig.snapshot(0, "Fingers", {{kRigMacroGain, 0.25}});
    rig.snapshot(1, "Grit", {{kRigMacroGain, 0.85}, {kRigMacroTone, 0.65}});
    return {"bass",         "Bass",       "A squeezed, clean bass amp on a four by ten.",
            RigStyle::Bass, RigGain::Low, rig.take()};
}

BuiltinRig acoustic() {
    Builder rig("Acoustic");
    const auto squeeze =
        rig.add(EffectKind::Compressor, "pedal", {{CompressorParameter::kRatio, 3.0}});
    (void)squeeze;
    const auto amp = rig.add(EffectKind::Amp, {},
                             {{Amp::kGain, 10.0},
                              {Amp::kBass, 50.0},
                              {Amp::kMiddle, 50.0},
                              {Amp::kTreble, 60.0},
                              {Amp::kPresence, 50.0},
                              {Amp::kVoicing, static_cast<double>(AmpVoicing::Clean)}});
    const auto cab = rig.cabinet("1x12-open");
    const auto body = rig.add(EffectKind::Equalizer, "presence");
    (void)body;
    const auto verb = rig.add(EffectKind::Reverb, "hall");
    gainAndLevel(rig, {amp, cab, 5.0, 25.0, -2.9});
    tone(rig, amp, 50.0, 60.0, 50.0);
    rig.macro(kRigMacroAmbience, "Ambience",
              {{verb, Rev::kMix, 0.0, 35.0}, {verb, Rev::kDecay, 1.2, 3.2}});
    rig.snapshot(0, "Strummed", {{kRigMacroGain, 0.6}, {kRigMacroAmbience, 0.35}});
    rig.snapshot(1, "Fingerpicked", {{kRigMacroGain, 0.2}, {kRigMacroTone, 0.65}});
    return {"acoustic",
            "Acoustic",
            "A clean amp as the body of an acoustic guitar, a hall for the room.",
            RigStyle::Acoustic,
            RigGain::Low,
            rig.take()};
}

} // namespace

std::span<const BuiltinRig> builtinRigs() {
    static const std::vector<BuiltinRig> rigs = [] {
        std::vector<BuiltinRig> made;
        made.push_back(clean());
        made.push_back(crunch());
        made.push_back(lead());
        made.push_back(metal());
        made.push_back(bass());
        made.push_back(acoustic());
        return made;
    }();
    return rigs;
}

std::optional<std::size_t> findBuiltinRig(std::string_view name) {
    const std::span<const BuiltinRig> rigs = builtinRigs();
    for (std::size_t i = 0; i < rigs.size(); ++i) {
        if (rigs[i].name == name) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace ghostnote::core
