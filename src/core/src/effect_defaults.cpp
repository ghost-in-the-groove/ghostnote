// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect's parameters at their defaults, and put back to them (ADR-0413).
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

// Calls `each(place)` for each place of `parameters` its kind has (every one
// when empty), until it returns false; returns whether none did.
template <typename Each>
bool everyPlace(std::size_t count, std::span<const std::size_t> parameters, Each&& each) {
    if (parameters.empty()) {
        for (std::size_t p = 0; p < count; ++p) {
            if (!each(p)) {
                return false;
            }
        }
        return true;
    }
    for (const std::size_t p : parameters) {
        if (p < count && !each(p)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool effectAtDefaults(const Effect& effect, std::span<const std::size_t> parameters) noexcept {
    const std::span<const EffectParameter> known = effectParameters(effect.kind);
    const std::size_t count = std::min(known.size(), effect.values.size());
    return everyPlace(count, parameters,
                      [&](std::size_t p) { return effect.values[p] == known[p].initial; });
}

std::unique_ptr<Command> resetEffect(const Song& song, ChainPlace place, std::size_t index,
                                     std::span<const std::size_t> parameters) {
    const std::vector<Effect>& now = song.effects(place);
    if (index >= now.size()) {
        throw std::out_of_range(std::format("no effect {} in a chain of {}", index, now.size()));
    }
    const std::span<const EffectParameter> known = effectParameters(now[index].kind);
    for (const std::size_t p : parameters) {
        if (p >= known.size()) {
            throw std::out_of_range(
                std::format("a {} has no parameter {}", nameOf(now[index].kind), p));
        }
    }
    if (effectAtDefaults(now[index], parameters)) {
        return nullptr;
    }
    std::vector<Effect> chain = now;
    everyPlace(known.size(), parameters, [&](std::size_t p) {
        chain[index].values[p] = known[p].initial;
        return true;
    });
    checkEffects(chain);
    return std::make_unique<SetEffects>(place, std::move(chain),
                                        std::string(edit_names::kResetEffect));
}

} // namespace ghostnote::core
