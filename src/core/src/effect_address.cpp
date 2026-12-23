// SPDX-License-Identifier: AGPL-3.0-or-later
// One effect at an address (ADR-0464): the verbs of an effect, whether a
// chain or a rig holds it.
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_address.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/parameter_scale.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace ghostnote::core {

namespace {

// What a step on an effect is called, by what holds it.
struct StepNames {
    std::string_view change;
    std::string_view bypass;
    std::string_view turnOn;
    std::string_view reset;
};

constexpr StepNames kChainSteps{.change = edit_names::kChangeEffect,
                                .bypass = edit_names::kBypassEffect,
                                .turnOn = edit_names::kTurnEffectOn,
                                .reset = edit_names::kResetEffect};
constexpr StepNames kRigSteps{.change = edit_names::kChangeBlock,
                              .bypass = edit_names::kBypassBlock,
                              .turnOn = edit_names::kTurnBlockOn,
                              .reset = edit_names::kResetBlock};

const StepNames& stepsOf(const EffectAddress& address) noexcept {
    return std::holds_alternative<ChainEffectAddress>(address) ? kChainSteps : kRigSteps;
}

// Where the effect stands in what holds it: its place in the chain, or the
// place of its rig among the track's and of its block in the rig.
struct Spot {
    std::size_t rig = 0;
    std::size_t index = 0;
};

// The effect at `address` and its spot; the reason it is missing otherwise.
struct Found {
    const Effect* effect = nullptr;
    Spot spot{};
    std::string missing{};
};

Found find(const Song& song, const EffectAddress& address, bool say) {
    if (const auto* chain = std::get_if<ChainEffectAddress>(&address)) {
        if (chain->place.track && *chain->place.track >= song.trackCount()) {
            return {.missing = say ? std::format("no track {}", *chain->place.track) : ""};
        }
        const std::vector<Effect>& effects = song.effects(chain->place);
        if (const std::optional<std::size_t> at = effectIndexOf(effects, chain->effect)) {
            return {.effect = &effects[*at], .spot = {.index = *at}};
        }
        return {.missing = say ? std::format("no effect {} in the chain", chain->effect) : ""};
    }
    const auto& block = std::get<RigBlockAddress>(address);
    if (block.track >= song.trackCount()) {
        return {.missing = say ? std::format("no track {}", block.track) : ""};
    }
    const std::vector<Rig>& rigs = song.track(block.track).rigs();
    for (std::size_t r = 0; r < rigs.size(); ++r) {
        if (rigs[r].id != block.rig) {
            continue;
        }
        if (const std::optional<std::size_t> at = rigs[r].indexOf(block.block)) {
            return {.effect = &rigs[r].blocks[*at].effect, .spot = {.rig = r, .index = *at}};
        }
        return {.missing = say ? std::format("no block {} in rig {}", block.block, block.rig) : ""};
    }
    return {.missing = say ? std::format("no rig {} on track {}", block.rig, block.track) : ""};
}

// The effect at `address` and its spot; throws std::out_of_range when it is
// missing.
Found found(const Song& song, const EffectAddress& address) {
    Found at = find(song, address, true);
    if (at.effect == nullptr) {
        throw std::out_of_range(std::move(at.missing));
    }
    return at;
}

void checkParameter(const Effect& effect, std::size_t parameter) {
    if (parameter >= effectParameters(effect.kind).size()) {
        throw std::out_of_range(
            std::format("a {} has no parameter {}", nameOf(effect.kind), parameter));
    }
}

// Copies what holds the effect at `address` (found at `spot`), lets
// `change` edit the effect in the copy, checks the copy as the song would
// and makes it one step named `name`. The one place a copy is made: every
// verb decides first, on the song as it is, whether anything changes.
template <typename Change>
std::unique_ptr<Command> edited(const Song& song, const EffectAddress& address, Spot spot,
                                std::string_view name, Change&& change) {
    if (const auto* chain = std::get_if<ChainEffectAddress>(&address)) {
        std::vector<Effect> effects = song.effects(chain->place);
        change(effects[spot.index]);
        checkEffects(effects);
        return std::make_unique<SetEffects>(chain->place, std::move(effects), std::string(name));
    }
    const auto& block = std::get<RigBlockAddress>(address);
    std::vector<Rig> rigs = song.track(block.track).rigs();
    change(rigs[spot.rig].blocks[spot.index].effect);
    checkRigs(rigs);
    return std::make_unique<SetRigs>(block.track, std::move(rigs), std::string(name));
}

// How a value out of its parameter's range is taken.
enum class OutOfRange : bool {
    Held,    // held to the range, as a knob, a macro or a preset holds it
    Refused, // refused by the check of what holds the effect, naming the range
};

std::unique_ptr<Command> setValues(const Song& song, const EffectAddress& address, const Found& at,
                                   std::span<const ParameterValue> values, std::string_view name,
                                   OutOfRange range) {
    const Effect& effect = *at.effect;
    const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
    for (const ParameterValue& set : values) {
        checkParameter(effect, set.parameter);
    }
    const auto kept = [&](const ParameterValue& set) {
        return range == OutOfRange::Held ? clampParameterValue(parameters[set.parameter], set.value)
                                         : set.value;
    };
    bool changes = false;
    for (const ParameterValue& set : values) {
        changes = changes || effect.values[set.parameter] != kept(set);
    }
    if (!changes) {
        return nullptr;
    }
    return edited(song, address, at.spot, name.empty() ? stepsOf(address).change : name,
                  [&](Effect& into) {
                      for (const ParameterValue& set : values) {
                          into.values[set.parameter] = kept(set);
                      }
                  });
}

} // namespace

EffectAddress chainEffectAddress(const Song& song, ChainPlace place, std::size_t index) {
    const std::vector<Effect>& effects = song.effects(place);
    if (index >= effects.size()) {
        throw std::out_of_range(
            std::format("no effect {} in a chain of {}", index, effects.size()));
    }
    return ChainEffectAddress{.place = place, .effect = effects[index].id};
}

const Effect* findEffect(const Song& song, const EffectAddress& address) noexcept {
    return find(song, address, false).effect;
}

const Effect& effectAt(const Song& song, const EffectAddress& address) {
    return *found(song, address).effect;
}

std::unique_ptr<Command> setEffectParameter(const Song& song, const EffectAddress& address,
                                            std::size_t parameter, double value) {
    const ParameterValue one{.parameter = parameter, .value = value};
    return setValues(song, address, found(song, address), std::span(&one, 1), {},
                     OutOfRange::Refused);
}

std::unique_ptr<Command> setEffectParameters(const Song& song, const EffectAddress& address,
                                             std::span<const ParameterValue> values,
                                             std::string_view name) {
    return setValues(song, address, found(song, address), values, name, OutOfRange::Held);
}

std::unique_ptr<Command> setEffectMacro(const Song& song, const EffectAddress& address,
                                        std::size_t macro, double position) {
    const Found at = found(song, address);
    const std::span<const Macro> macros = effectMacros(at.effect->kind);
    if (macro >= macros.size()) {
        throw std::out_of_range(
            std::format("a {} has no macro {}", nameOf(at.effect->kind), macro));
    }
    const MacroValues set = macroValues(*at.effect, macros[macro], position);
    return setValues(song, address, at, set.span(), {}, OutOfRange::Held);
}

std::unique_ptr<Command> setEffectPreset(const Song& song, const EffectAddress& address,
                                         std::size_t preset) {
    const Found at = found(song, address);
    const std::span<const EffectPreset> presets = effectPresets(at.effect->kind);
    if (preset >= presets.size()) {
        throw std::out_of_range(
            std::format("a {} has no preset {}", nameOf(at.effect->kind), preset));
    }
    return setValues(song, address, at, presets[preset].values, edit_names::kApplyPreset,
                     OutOfRange::Held);
}

std::unique_ptr<Command> resetEffect(const Song& song, const EffectAddress& address,
                                     std::span<const std::size_t> parameters,
                                     std::span<const double> to) {
    const Found at = found(song, address);
    for (const std::size_t p : parameters) {
        checkParameter(*at.effect, p);
    }
    const std::span<const EffectParameter> known = effectParameters(at.effect->kind);
    if (!to.empty() && to.size() != known.size()) {
        throw std::invalid_argument(std::format("a {} has {} values, not {}",
                                                nameOf(at.effect->kind), known.size(), to.size()));
    }
    if (effectAtDefaults(*at.effect, parameters, to)) {
        return nullptr;
    }
    const auto target = [&](std::size_t p) {
        return to.empty() ? known[p].initial : clampParameterValue(known[p], to[p]);
    };
    return edited(song, address, at.spot, stepsOf(address).reset, [&](Effect& into) {
        if (parameters.empty()) {
            for (std::size_t p = 0; p < known.size(); ++p) {
                into.values[p] = target(p);
            }
            return;
        }
        for (const std::size_t p : parameters) {
            into.values[p] = target(p);
        }
    });
}

std::unique_ptr<Command> bypassEffect(const Song& song, const EffectAddress& address,
                                      bool bypassed) {
    const Found at = found(song, address);
    if (at.effect->bypassed == bypassed) {
        return nullptr;
    }
    const StepNames& steps = stepsOf(address);
    return edited(song, address, at.spot, bypassed ? steps.bypass : steps.turnOn,
                  [&](Effect& into) { into.bypassed = bypassed; });
}

} // namespace ghostnote::core
