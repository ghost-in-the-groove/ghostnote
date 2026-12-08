// SPDX-License-Identifier: AGPL-3.0-or-later
// Mixing effects (ADR-0340): each kind's parameters, the checks a chain and a
// track's sends pass, and the edits of a chain.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "held_bytes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace ghostnote::core {

namespace {

constexpr auto kUtility = std::to_array<EffectParameter>({
    {.name = "gain", .unit = ParameterUnit::Decibels, .min = -48.0, .max = 24.0, .initial = 0.0},
    {.name = "phase", .unit = ParameterUnit::Switch, .min = 0.0, .max = 1.0, .initial = 0.0},
    {.name = "mono", .unit = ParameterUnit::Switch, .min = 0.0, .max = 1.0, .initial = 0.0},
    {.name = "width", .unit = ParameterUnit::Percent, .min = 0.0, .max = 200.0, .initial = 100.0},
});
static_assert(kUtility[UtilityParameter::kGain].name == "gain");
static_assert(kUtility[UtilityParameter::kPhase].name == "phase");
static_assert(kUtility[UtilityParameter::kMono].name == "mono");
static_assert(kUtility[UtilityParameter::kWidth].name == "width");

// The effect `index` of `chain`, which must have it.
void checkIndex(std::span<const Effect> chain, std::size_t index) {
    if (index >= chain.size()) {
        throw std::out_of_range(std::format("no effect {} in a chain of {}", index, chain.size()));
    }
}

// `chain` changed as `name` says, as one undo step.
std::unique_ptr<Command> edited(ChainPlace place, std::vector<Effect> chain, std::string name) {
    checkEffects(chain);
    return std::make_unique<SetEffects>(place, std::move(chain), std::move(name));
}

} // namespace

bool EffectParameter::allows(double value) const noexcept {
    // Written so that NaN fails too.
    if (!(value >= min && value <= max)) {
        return false;
    }
    return unit != ParameterUnit::Switch || value == std::floor(value);
}

std::span<const EffectParameter> effectParameters(EffectKind kind) noexcept {
    switch (kind) {
    case EffectKind::Utility:
        return kUtility;
    }
    return {};
}

std::optional<std::size_t> parameterIndex(EffectKind kind, std::string_view name) noexcept {
    const std::span<const EffectParameter> parameters = effectParameters(kind);
    const auto found = std::ranges::find(parameters, name, &EffectParameter::name);
    if (found == parameters.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - parameters.begin());
}

Effect Effect::of(EffectKind kind) {
    Effect effect{.kind = kind};
    const std::span<const EffectParameter> parameters = effectParameters(kind);
    effect.values.reserve(parameters.size());
    for (const EffectParameter& parameter : parameters) {
        effect.values.push_back(parameter.initial);
    }
    return effect;
}

void checkEffects(std::span<const Effect> chain) {
    if (chain.size() > kMaxEffects) {
        throw std::invalid_argument(
            std::format("a chain holds at most {} effects, not {}", kMaxEffects, chain.size()));
    }
    for (const Effect& effect : chain) {
        if (static_cast<std::size_t>(effect.kind) >= kEnumCount<EffectKind>) {
            throw std::invalid_argument("not a kind of effect");
        }
        const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
        if (effect.values.size() != parameters.size()) {
            throw std::invalid_argument(std::format("a {} has {} parameters, not {}",
                                                    nameOf(effect.kind), parameters.size(),
                                                    effect.values.size()));
        }
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            const EffectParameter& parameter = parameters[p];
            if (!parameter.allows(effect.values[p])) {
                throw std::invalid_argument(parameter.unit == ParameterUnit::Switch
                                                ? std::format("{}'s {} must be 0 (off) or 1 (on)",
                                                              nameOf(effect.kind), parameter.name)
                                                : std::format("{}'s {} must be from {} to {}",
                                                              nameOf(effect.kind), parameter.name,
                                                              parameter.min, parameter.max));
            }
        }
    }
}

bool changesSound(const Effect& effect) noexcept {
    if (effect.bypassed) {
        return false;
    }
    const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
    switch (effect.kind) {
    case EffectKind::Utility:
        // Its defaults leave the sound as it is.
        return !std::ranges::equal(effect.values, parameters, {}, {}, &EffectParameter::initial);
    }
    return true;
}

void checkSends(const TrackSends& sends) {
    // Written so that NaN fails too.
    if (!(sends.reverb >= 0.0 && sends.reverb <= 1.0) ||
        !(sends.delay >= 0.0 && sends.delay <= 1.0)) {
        throw std::invalid_argument("a send must be from 0 to 1");
    }
}

std::size_t SetEffects::heldBytes() const noexcept {
    std::size_t bytes = detail::heapBytes(effects_);
    for (const Effect& effect : effects_) {
        bytes += detail::heapBytes(effect.values);
    }
    return bytes;
}

void SetTrackSends::swapWith(Song& song) {
    Track& target = song.track(track_);
    const TrackSends before = target.sends();
    target.setSends(sends_);
    sends_ = before;
}

std::unique_ptr<Command> addEffect(const Song& song, ChainPlace place, EffectKind kind,
                                   std::optional<std::size_t> at) {
    std::vector<Effect> chain = song.effects(place);
    if (at && *at > chain.size()) {
        throw std::out_of_range(std::format("no place {} in a chain of {}", *at, chain.size()));
    }
    if (chain.size() >= kMaxEffects) {
        throw std::invalid_argument(std::format("a chain holds at most {} effects", kMaxEffects));
    }
    const auto before = static_cast<std::ptrdiff_t>(at.value_or(chain.size()));
    chain.insert(chain.begin() + before, Effect::of(kind));
    return edited(place, std::move(chain), "Add effect");
}

std::unique_ptr<Command> removeEffect(const Song& song, ChainPlace place, std::size_t index) {
    std::vector<Effect> chain = song.effects(place);
    checkIndex(chain, index);
    chain.erase(chain.begin() + static_cast<std::ptrdiff_t>(index));
    return edited(place, std::move(chain), "Remove effect");
}

std::unique_ptr<Command> moveEffect(const Song& song, ChainPlace place, std::size_t from,
                                    std::size_t to) {
    std::vector<Effect> chain = song.effects(place);
    checkIndex(chain, from);
    checkIndex(chain, to);
    if (from == to) {
        return nullptr;
    }
    const auto first = chain.begin();
    const auto a = static_cast<std::ptrdiff_t>(from);
    const auto b = static_cast<std::ptrdiff_t>(to);
    if (from < to) {
        std::rotate(first + a, first + a + 1, first + b + 1);
    } else {
        std::rotate(first + b, first + a, first + a + 1);
    }
    return edited(place, std::move(chain), "Move effect");
}

std::unique_ptr<Command> bypassEffect(const Song& song, ChainPlace place, std::size_t index,
                                      bool bypassed) {
    const std::vector<Effect>& now = song.effects(place);
    checkIndex(now, index);
    if (now[index].bypassed == bypassed) {
        return nullptr;
    }
    std::vector<Effect> chain = now;
    chain[index].bypassed = bypassed;
    return edited(place, std::move(chain), bypassed ? "Bypass effect" : "Turn effect on");
}

std::unique_ptr<Command> setEffectParameter(const Song& song, ChainPlace place, std::size_t index,
                                            std::size_t parameter, double value) {
    const std::vector<Effect>& now = song.effects(place);
    checkIndex(now, index);
    const std::span<const EffectParameter> parameters = effectParameters(now[index].kind);
    if (parameter >= parameters.size()) {
        throw std::out_of_range(
            std::format("a {} has no parameter {}", nameOf(now[index].kind), parameter));
    }
    if (now[index].values[parameter] == value) {
        return nullptr;
    }
    std::vector<Effect> chain = now;
    chain[index].values[parameter] = value;
    return edited(place, std::move(chain), "Change effect");
}

std::unique_ptr<Command> changeTrackSends(const Song& song, std::size_t track,
                                          const TrackSends& sends) {
    const Track& target = song.track(track);
    checkSends(sends);
    if (sends == target.sends()) {
        return nullptr;
    }
    return std::make_unique<SetTrackSends>(track, sends);
}

} // namespace ghostnote::core
