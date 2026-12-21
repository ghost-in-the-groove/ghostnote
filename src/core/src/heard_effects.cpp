// SPDX-License-Identifier: AGPL-3.0-or-later
// What of a song's effects is heard, compared (heard_effects.hpp).
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/heard_effects.hpp>
#include <ghostnote/core/names.hpp>

#include <algorithm>
#include <cstddef>
#include <span>

namespace ghostnote::core {

namespace {

// A file as it plays: the same bytes, or none at all. A file whose bytes are
// missing has the digest of the file found (ADR-0447) and plays nothing, so
// found and missing differ.
bool sameFile(const AssetRef& a, const AssetRef& b) noexcept {
    if (a.get() == b.get()) {
        return true;
    }
    return a && b && a->hash() == b->hash() && a->missing() == b->missing();
}

template <typename T, typename Same>
bool sameRun(const std::vector<T>& a, const std::vector<T>& b, Same same) {
    return a.size() == b.size() && std::ranges::equal(a, b, same);
}

} // namespace

bool sameHeard(const Effect& a, const Effect& b) noexcept {
    return a.kind == b.kind && a.bypassed == b.bypassed && a.values == b.values;
}

bool sameHeard(const RigBlock& a, const RigBlock& b) noexcept {
    return a.id == b.id && sameHeard(a.effect, b.effect) && a.from == b.from &&
           a.follows == b.follows && sameRun(a.files, b.files, sameFile);
}

bool sameHeard(const RigMacro& a, const RigMacro& b) noexcept {
    return a.slot == b.slot && a.value == b.value && a.targets == b.targets;
}

bool sameHeard(const Rig& a, const Rig& b) noexcept {
    return a.id == b.id && a.trim == b.trim &&
           sameRun(a.blocks, b.blocks,
                   [](const RigBlock& x, const RigBlock& y) { return sameHeard(x, y); }) &&
           sameRun(a.macros, b.macros,
                   [](const RigMacro& x, const RigMacro& y) { return sameHeard(x, y); });
}

bool sameHeard(const Track& a, const Track& b) noexcept {
    return a.sends() == b.sends() &&
           sameRun(a.effects(), b.effects(),
                   [](const Effect& x, const Effect& y) { return sameHeard(x, y); }) &&
           sameRun(a.rigs(), b.rigs(), [](const Rig& x, const Rig& y) { return sameHeard(x, y); });
}

bool sameHeard(const Song& a, const Song& b) {
    if (&a == &b) {
        return true;
    }
    if (a.trackCount() != b.trackCount()) {
        return false;
    }
    for (std::size_t t = 0; t < a.trackCount(); ++t) {
        if (!sameHeard(a.track(t), b.track(t))) {
            return false;
        }
    }
    return std::ranges::all_of(enumValues<Bus>(), [&](Bus bus) {
        const std::vector<Effect>& x = a.effects(ChainPlace::ofBus(bus));
        const std::vector<Effect>& y = b.effects(ChainPlace::ofBus(bus));
        return sameRun(x, y, [](const Effect& p, const Effect& q) { return sameHeard(p, q); });
    });
}

} // namespace ghostnote::core
