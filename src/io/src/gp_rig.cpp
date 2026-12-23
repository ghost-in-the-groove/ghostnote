// SPDX-License-Identifier: AGPL-3.0-or-later
// The amps and pedals of a Guitar Pro 6 to 8 sound as a rig (ADR-0433).
#include "gp_rig.hpp"

#include <ghostnote/core/mix_effects.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {
namespace {

using core::Effect;
using core::EffectKind;

/// What a Guitar Pro effect id says it is.
enum class Role : std::uint8_t {
    Ignored,
    Amp,
    Overdrive,
    Distortion,
    Fuzz,
    GraphicEq,
    PedalEq,
    Compressor,
    Gate,
    Chorus,
    Flanger,
    Phaser,
    Tremolo,
    Rotary,
    Wah,
    Volume,
    Delay,
    Reverb,
    Unknown,
};

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

/// "E03_OverdriveScreamer" -> "overdrivescreamer": the name after the
/// category letter and number.
std::string nameOf(std::string_view id) {
    const std::size_t underscore = id.find('_');
    return lower(underscore == std::string_view::npos ? id : id.substr(underscore + 1));
}

bool has(const std::string& name, std::string_view part) {
    return name.contains(part);
}

Role roleOf(std::string_view id) {
    const std::string name = nameOf(id);
    // The input's own level and pan: the track's fader says the same.
    if (has(name, "volumeandpan")) {
        return Role::Ignored;
    }
    // Amplifiers are the A category: combos and stacks.
    if (id.size() > 1 && id[0] == 'A' && std::isdigit(static_cast<unsigned char>(id[1])) != 0) {
        return Role::Amp;
    }
    constexpr std::array<std::pair<std::string_view, Role>, 15> kByName{{
        {"overdrive", Role::Overdrive},
        {"distortion", Role::Distortion},
        {"fuzz", Role::Fuzz},
        {"graphiceq", Role::GraphicEq},
        {"rotary", Role::Rotary},
        {"leslie", Role::Rotary},
        {"reverb", Role::Reverb},
        {"chorus", Role::Chorus},
        {"flanger", Role::Flanger},
        {"phaser", Role::Phaser},
        {"tremolo", Role::Tremolo},
        {"wah", Role::Wah},
        {"gate", Role::Gate},
        {"delay", Role::Delay},
        {"echo", Role::Delay},
    }};
    for (const auto& [part, role] : kByName) {
        if (has(name, part)) {
            return role;
        }
    }
    if (has(name, "dynamic") || has(name, "compressor")) {
        return Role::Compressor;
    }
    if (has(name, "volume")) {
        return Role::Volume;
    }
    if (has(name, "eq")) {
        return Role::PedalEq;
    }
    return Role::Unknown;
}

/// Space-separated decimals, those that read.
std::vector<double> decimals(std::string_view text) {
    std::vector<double> values;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t start = text.find_first_not_of(" \t\r\n", at);
        if (start == std::string_view::npos) {
            break;
        }
        std::size_t end = text.find_first_of(" \t\r\n", start);
        end = end == std::string_view::npos ? text.size() : end;
        const std::string token(text.substr(start, end - start));
        char* stop = nullptr;
        const double value = std::strtod(token.c_str(), &stop);
        values.push_back(stop == token.c_str() + token.size() && std::isfinite(value) ? value
                                                                                      : 0.5);
        at = end;
    }
    return values;
}

/// A value from 0 to 1 laid over parameter `index` of `effect`'s range.
void setScaled(Effect& effect, std::size_t index, double unit) {
    const core::EffectParameter& parameter = core::effectParameters(effect.kind)[index];
    effect.values[index] =
        parameter.min + (std::clamp(unit, 0.0, 1.0) * (parameter.max - parameter.min));
}

bool flat(std::span<const double> values) {
    return std::ranges::all_of(values, [](double v) { return std::abs(v - 0.5) < 1e-3; });
}

/// The values of an equaliser that are its bands: a graphic one's follow two
/// leading values and come before its gain, a pedal's come before its level.
std::span<const double> bandsOf(Role role, const std::vector<double>& values) {
    if (role == Role::GraphicEq) {
        return values.size() > 3 ? std::span<const double>(values).subspan(2, values.size() - 3)
                                 : std::span<const double>();
    }
    return values.empty() ? std::span<const double>()
                          : std::span<const double>(values).first(values.size() - 1);
}

/// How an amp is voiced, guessed from its name: a clean one is the two soft
/// stages, a high-gain stack the three hard ones, everything else the edge of
/// breakup.
core::AmpVoicing voicingOf(std::string_view id) {
    const std::string name = nameOf(id);
    for (const std::string_view part : {"clean", "jazz", "acoustic"}) {
        if (has(name, part)) {
            return core::AmpVoicing::Clean;
        }
    }
    for (const std::string_view part :
         {"metal", "high", "modern", "lead", "recto", "brutal", "insane", "dual", "fuzz"}) {
        if (has(name, part)) {
            return core::AmpVoicing::Lead;
        }
    }
    return core::AmpVoicing::Crunch;
}

/// The bands of Guitar Pro's graphic equalisers (their values after the first
/// two, then the gain) at the centres of their ten and fifteen bands, and of
/// its seven-band pedal.
constexpr std::array<double, 10> kTenBands{31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
constexpr std::array<double, 15> kFifteenBands{25,   40,   63,   100,  160,  250,   400,  630,
                                               1000, 1600, 2500, 4000, 6300, 10000, 16000};
constexpr std::array<double, 7> kPedalBands{100, 200, 400, 800, 1600, 3200, 6400};

/// An equaliser of `centres` whose band values are `bands` (0.5 flat) over
/// `range` dB either way: a bell for each band that moves, or none when none
/// does (a flat equaliser is heard as if it were not there).
std::optional<Effect> equaliserOf(std::span<const double> centres, std::span<const double> bands,
                                  double range) {
    using E = core::EqParameter;
    Effect eq = Effect::of(EffectKind::Equalizer);
    std::size_t used = 0;
    for (std::size_t b = 0; b < centres.size() && b < bands.size() && used < E::kBands; ++b) {
        const double gain = (std::clamp(bands[b], 0.0, 1.0) - 0.5) * 2.0 * range;
        if (std::abs(gain) < 0.05) {
            continue;
        }
        eq.values[E::of(used, E::kShape)] = static_cast<double>(core::EqShape::Bell);
        eq.values[E::of(used, E::kFrequency)] = centres[b];
        eq.values[E::of(used, E::kGain)] = gain;
        ++used;
    }
    return used > 0 ? std::optional<Effect>(std::move(eq)) : std::nullopt;
}

// The control order is specific to each model. The acoustic ranges are
// estimates on the native processors (ADR-0469).
double unit(double value) {
    return std::clamp(value, 0.0, 1.0);
}

double hundredths(double value) {
    return std::round(value * 100.0) / 100.0;
}

Effect opticalTremolo(double rate, double depth) {
    auto effect = Effect::of(EffectKind::Tremolo);
    effect.values[core::TremoloParameter::kRate] = hundredths(1.0 + 11.0 * unit(rate));
    effect.values[core::TremoloParameter::kDepth] = hundredths(100.0 * unit(depth));
    return effect;
}

std::vector<Effect> top30(std::span<const double> values) {
    using A = core::AmpParameter;
    Effect amp = Effect::of(EffectKind::Amp);
    amp.values[A::kVoicing] = static_cast<double>(core::AmpVoicing::Crunch);
    // There is no separate drive control. A tone cut takes highs away.
    setScaled(amp, A::kBass, values[0]);
    setScaled(amp, A::kTreble, values[1]);
    amp.values[A::kPresence] = 60.0 * (1.0 - unit(values[2]));
    amp.values[A::kMaster] = hundredths(24.0 * (unit(values[3]) - 0.5));
    std::vector<Effect> chain;
    chain.reserve(4);
    chain.push_back(std::move(amp));
    chain.push_back(Effect::of(EffectKind::Cabinet));
    if (values[7] > 0) {
        chain.push_back(opticalTremolo(values[6], values[7]));
    }
    if (values[5] > 0) {
        using R = core::ReverbParameter;
        auto reverb = Effect::of(EffectKind::Reverb);
        reverb.values[R::kType] = static_cast<double>(core::ReverbType::Plate);
        reverb.values[R::kDecay] = hundredths(0.25 + 3.5 * unit(values[4]));
        reverb.values[R::kMix] = hundredths(50.0 * unit(values[5]));
        chain.push_back(std::move(reverb));
    }
    return chain;
}

/// The effects `role` reads as, with the settings Guitar Pro's values give
/// them (ADR-0433); none for an effect that is heard as if it were not there.
std::vector<Effect> effectsOf(Role role, std::string_view id, const std::vector<double>& values) {
    const auto simple = [](EffectKind kind) {
        return std::vector<Effect>{Effect::of(kind)};
    };
    const auto pedal = [&](EffectKind kind) {
        Effect effect = Effect::of(kind);
        if (!values.empty()) {
            setScaled(effect, core::DrivePedalParameter::kDrive, values[0]);
        }
        if (id == "E03_OverdriveScreamer" && values.size() == 3) {
            setScaled(effect, core::DrivePedalParameter::kTone, values[1]);
            effect.values[core::DrivePedalParameter::kLevel] =
                hundredths(24.0 * (unit(values[2]) - 0.5));
        }
        return std::vector<Effect>{std::move(effect)};
    };
    switch (role) {
    case Role::Amp: {
        if (id == "A01_ComboTop30" && values.size() == 8) {
            return top30(values);
        }
        Effect amp = Effect::of(EffectKind::Amp);
        amp.values[core::AmpParameter::kVoicing] = static_cast<double>(voicingOf(id));
        if (!values.empty()) {
            setScaled(amp, core::AmpParameter::kGain, values[0]);
        }
        // The cabinet is the amp's speaker: no file, as GP's responses are not ours.
        return {std::move(amp), Effect::of(EffectKind::Cabinet)};
    }
    case Role::Overdrive:
        return pedal(EffectKind::Overdrive);
    case Role::Distortion:
        return pedal(EffectKind::Distortion);
    case Role::Fuzz:
        return pedal(EffectKind::Fuzz);
    case Role::GraphicEq: {
        // Two leading values, the bands, then the gain.
        const std::size_t bands = values.size() >= 2 ? values.size() - 3 : 0;
        const std::span<const double> centres = bands == kFifteenBands.size()
                                                    ? std::span<const double>(kFifteenBands)
                                                    : std::span<const double>(kTenBands);
        if (values.size() < 3 || (bands != kTenBands.size() && bands != kFifteenBands.size())) {
            return {};
        }
        std::optional<Effect> eq =
            equaliserOf(centres, std::span<const double>(values).subspan(2, bands), 12.0);
        if (std::abs(values.back() - 0.5) > 1e-3) {
            if (!eq) {
                eq = Effect::of(EffectKind::Equalizer);
            }
            eq->values[core::EqParameter::kOutput] = 24.0 * (unit(values.back()) - 0.5);
        }
        return eq ? std::vector<Effect>{std::move(*eq)} : std::vector<Effect>{};
    }
    case Role::PedalEq: {
        // The seven-band pedal: seven bands, then a level.
        if (values.size() == kPedalBands.size() + 1 && id.contains("GEq")) {
            std::optional<Effect> eq = equaliserOf(kPedalBands, values, 15.0);
            return eq ? std::vector<Effect>{std::move(*eq)} : std::vector<Effect>{};
        }
        return {};
    }
    case Role::Compressor:
        return simple(EffectKind::Compressor);
    case Role::Gate:
        return simple(EffectKind::Gate);
    case Role::Chorus:
        return simple(EffectKind::Chorus);
    case Role::Flanger:
        return simple(EffectKind::Flanger);
    case Role::Phaser:
        return simple(EffectKind::Phaser);
    case Role::Tremolo:
        if (id == "E23_TremoloOpto" && values.size() == 2) {
            return {opticalTremolo(values[0], values[1])};
        }
        return simple(EffectKind::Tremolo);
    case Role::Rotary:
        return simple(EffectKind::Rotary);
    case Role::Wah:
        return simple(EffectKind::Wah);
    case Role::Volume:
        return simple(EffectKind::Volume);
    case Role::Delay:
        return simple(EffectKind::Delay);
    case Role::Reverb:
        return simple(EffectKind::Reverb);
    case Role::Ignored:
    case Role::Unknown:
        break;
    }
    return {};
}

} // namespace

std::optional<core::Rig> legacyRig(const std::string& label) {
    // GP5.1 stores a category and preset name. Use native defaults only
    // when the label identifies a processor. No numeric preset table is
    // shared by all installations.
    if (label.empty()) {
        return std::nullopt;
    }
    const auto role = roleOf(label);
    auto effects = effectsOf(role, label, {});
    if (effects.empty()) {
        return std::nullopt;
    }
    core::Rig rig;
    rig.id = 1;
    rig.name = label;
    for (auto& effect : effects) {
        core::RigBlock block;
        block.id = rig.nextBlock++;
        block.effect = std::move(effect);
        rig.blocks.push_back(std::move(block));
    }
    return rig;
}

std::string rigNameOf(pugi::xml_node sound) {
    std::string name = sound.child("Label").text().as_string();
    if (name.empty()) {
        name = sound.child("Name").text().as_string();
    }
    return name.empty() ? std::string("Guitar Pro") : name;
}

namespace {
SoundRig readChain(pugi::xml_node chain, std::string name, bool master) {
    SoundRig read;
    core::Rig rig;
    rig.id = 1;
    rig.name = std::move(name);
    bool full = false;
    bool pedalOrAmp = false;
    for (const pugi::xml_node node : chain.children("Effect")) {
        if (node.child("ByPass")) {
            continue; // heard as if it were not there
        }
        const std::string id = node.attribute("id").value();
        if (id.empty()) {
            continue; // an empty slot of the chain
        }
        const Role role = roleOf(id);
        if (role == Role::Ignored || (master && role == Role::Volume)) {
            continue;
        }
        const std::vector<double> values = decimals(node.child("Parameters").text().as_string());
        std::vector<Effect> effects = effectsOf(role, id, values);
        if (effects.empty()) {
            // An equaliser at rest is heard as if it were not there; any other
            // effect with no counterpart is a loss.
            const bool lost =
                role == Role::Unknown || ((role == Role::GraphicEq || role == Role::PedalEq) &&
                                          !flat(bandsOf(role, values)));
            if (lost && std::ranges::find(read.dropped, id) == read.dropped.end()) {
                read.dropped.push_back(id);
            }
            continue;
        }
        // The studio chain every sound has (the M category) is no pedal or amp.
        pedalOrAmp = pedalOrAmp || id.front() != 'M';
        for (Effect& effect : effects) {
            if (master && core::onlyInRig(effect.kind)) {
                read.dropped.push_back(id);
                break;
            }
            if (rig.blocks.size() >= (master ? core::kMaxEffects : core::kMaxRigBlocks)) {
                full = true;
                break;
            }
            core::RigBlock block;
            block.id = rig.nextBlock++;
            block.effect = std::move(effect);
            rig.blocks.push_back(std::move(block));
        }
    }
    if (full) {
        read.dropped.emplace_back(master ? "master chain longer than 16 effects"
                                         : "rig longer than 24 blocks");
    }
    if (!rig.blocks.empty()) {
        read.studioOnly = !pedalOrAmp && rig.blocks.size() <= core::kMaxEffects &&
                          std::ranges::none_of(rig.blocks, [](const auto& block) {
                              return core::onlyInRig(block.effect.kind);
                          });
        read.rig = std::move(rig);
    }
    return read;
}
} // namespace

SoundRig rigOfSound(pugi::xml_node sound) {
    return readChain(sound.child("RSE").child("EffectChain"), rigNameOf(sound), false);
}

SoundRig masterChain(pugi::xml_node master) {
    return readChain(master, "Master", true);
}

} // namespace ghostnote::io::detail
