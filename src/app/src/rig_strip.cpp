// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_strip.hpp"

#include <ghostnote/core/rig.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

using core::EffectKind;

// The place of the source of `cable` in the rig's list plus one; 0 for the rig's input.
std::size_t sourceKey(const core::Rig& rig, const core::RigCable& cable) {
    if (!cable.from) {
        return 0;
    }
    const std::optional<std::size_t> at = rig.indexOf(*cable.from);
    return at ? *at + 1 : 0;
}

bool routes(EffectKind kind) noexcept {
    return kind == EffectKind::Split || kind == EffectKind::Mix;
}

// The points of the rig's list (0 before the first block, n after the last)
// where the whole sound runs along one cable: a stretch of paths lies between
// two such points. `into` holds the cables each block takes.
std::vector<bool> seriesPoints(const core::Rig& rig,
                               const std::vector<std::vector<core::RigCable>>& into) {
    const std::size_t n = rig.blocks.size();
    std::vector<bool> serial(n + 1, true);
    std::vector<std::pair<std::size_t, std::uint8_t>> live;
    for (std::size_t p = 1; p < n; ++p) {
        live.clear();
        for (std::size_t k = p; k < n; ++k) {
            for (const core::RigCable& cable : into[k]) {
                const std::size_t from = sourceKey(rig, cable);
                if (from <= p) { // the rig's input, or a block before the point
                    live.emplace_back(from, cable.fromPort);
                }
            }
        }
        std::ranges::sort(live);
        const auto unique = std::ranges::unique(live);
        serial[p] = static_cast<std::size_t>(unique.begin() - live.begin()) <= 1;
    }
    return serial;
}

// The stretch of blocks [first, last) as one entry: its routing blocks, and
// its paths, each block in the path its first cable leads back to.
StripEntry stretchOf(const core::Rig& rig, const std::vector<std::vector<core::RigCable>>& into,
                     std::size_t first, std::size_t last) {
    StripEntry entry;
    using Key = std::pair<std::size_t, std::uint8_t>; // source place + 1 and its port
    std::vector<Key> keys;
    const auto pathFor = [&keys](const Key& key) {
        const auto found = std::ranges::find(keys, key);
        if (found != keys.end()) {
            return static_cast<std::size_t>(found - keys.begin());
        }
        keys.push_back(key);
        return keys.size() - 1;
    };
    const auto routed = [&](std::size_t place) {
        return routes(rig.blocks[place].effect.kind);
    };
    // A block's path, when it is not a router's.
    std::vector<std::size_t> pathOf(rig.blocks.size(), 0);
    std::vector<std::size_t> placed;
    for (std::size_t k = first; k < last; ++k) {
        const bool router = routed(k);
        if (router) {
            entry.routers.push_back(k);
        }
        bool leading = true;
        for (const core::RigCable& cable : into[k]) {
            const std::size_t from = sourceKey(rig, cable);
            const bool inside = from > first && from - 1 < last;
            const bool opens = !inside || routed(from - 1);
            if (router) {
                // A cable into a router straight from another router (a split
                // into a mix) is a path that holds no block; what comes into
                // the stretch from outside is no path of it.
                if (opens && inside) {
                    static_cast<void>(pathFor({from, cable.fromPort}));
                }
            } else if (leading) {
                pathOf[k] = opens ? pathFor({from, cable.fromPort}) : pathOf[from - 1];
            }
            leading = false;
        }
        if (!router) {
            placed.push_back(k);
        }
    }
    entry.paths.resize(std::max<std::size_t>(keys.size(), 1));
    for (const std::size_t k : placed) {
        entry.paths[pathOf[k]].push_back(k);
    }
    return entry;
}

bool isKind(const core::Rig& rig, std::size_t place, EffectKind kind) {
    return rig.blocks[place].effect.kind == kind;
}

// Whether the entry is, or holds, a block of kind `kind`.
bool holds(const core::Rig& rig, const StripEntry& entry, EffectKind kind) {
    if (!entry.parallel()) {
        return isKind(rig, entry.block, kind);
    }
    return std::ranges::any_of(entry.paths, [&](const std::vector<std::size_t>& path) {
        return std::ranges::any_of(path,
                                   [&](std::size_t place) { return isKind(rig, place, kind); });
    });
}

bool madeAtInput(const core::Rig& rig, const StripEntry& entry) {
    if (entry.parallel()) {
        return false;
    }
    const EffectKind kind = rig.blocks[entry.block].effect.kind;
    return kind == EffectKind::Octaver || kind == EffectKind::Whammy || kind == EffectKind::Gate;
}

void put(RigStrip& strip, StripSection section, std::vector<StripEntry>::iterator from,
         std::vector<StripEntry>::iterator to) {
    std::vector<StripEntry>& into = strip.sections[static_cast<std::size_t>(section)];
    into.insert(into.end(), std::make_move_iterator(from), std::make_move_iterator(to));
}

constexpr std::array kInput{EffectKind::Octaver, EffectKind::Whammy, EffectKind::Gate};
constexpr std::array kPedals{
    EffectKind::Compressor, EffectKind::Overdrive,       EffectKind::Distortion, EffectKind::Fuzz,
    EffectKind::Wah,        EffectKind::Volume,          EffectKind::Equalizer,  EffectKind::Chorus,
    EffectKind::Flanger,    EffectKind::Phaser,          EffectKind::Tremolo,    EffectKind::Rotary,
    EffectKind::Saturation, EffectKind::TransientShaper, EffectKind::Utility};
constexpr std::array kAmp{EffectKind::Amp, EffectKind::Capture};
constexpr std::array kCabinet{EffectKind::Cabinet};
constexpr std::array kAfter{
    EffectKind::Equalizer, EffectKind::Compressor, EffectKind::Saturation,      EffectKind::Chorus,
    EffectKind::Flanger,   EffectKind::Phaser,     EffectKind::Tremolo,         EffectKind::Rotary,
    EffectKind::Delay,     EffectKind::Reverb,     EffectKind::TransientShaper, EffectKind::Limiter,
    EffectKind::Multiband, EffectKind::Utility,    EffectKind::Volume};

} // namespace

std::size_t StripEntry::first() const noexcept {
    if (!parallel()) {
        return block;
    }
    std::size_t least = routers.empty() ? paths.front().front() : routers.front();
    for (const std::vector<std::size_t>& path : paths) {
        for (const std::size_t place : path) {
            least = std::min(least, place);
        }
    }
    return least;
}

std::size_t RigStrip::blocks() const noexcept {
    std::size_t total = 0;
    for (const std::vector<StripEntry>& section : sections) {
        for (const StripEntry& entry : section) {
            if (!entry.parallel()) {
                ++total;
                continue;
            }
            total += entry.routers.size();
            for (const std::vector<std::size_t>& path : entry.paths) {
                total += path.size();
            }
        }
    }
    return total;
}

std::optional<std::size_t> RigStrip::firstFrom(StripSection section) const noexcept {
    for (std::size_t s = static_cast<std::size_t>(section); s < kStripSections; ++s) {
        if (!sections[s].empty()) {
            return sections[s].front().first();
        }
    }
    return std::nullopt;
}

std::optional<RigStrip::Place> RigStrip::placeOf(std::size_t block) const noexcept {
    for (std::size_t s = 0; s < kStripSections; ++s) {
        for (std::size_t e = 0; e < sections[s].size(); ++e) {
            if (sections[s][e].first() == block) {
                return Place{.section = static_cast<StripSection>(s), .entry = e};
            }
        }
    }
    return std::nullopt;
}

RigStrip rigStrip(const core::Rig& rig) {
    RigStrip strip;
    const std::size_t n = rig.blocks.size();
    if (n == 0) {
        return strip;
    }
    std::vector<std::vector<core::RigCable>> into;
    into.reserve(n);
    for (std::size_t k = 0; k < n; ++k) {
        into.push_back(core::cablesInto(rig, k));
    }
    const std::vector<bool> serial = seriesPoints(rig, into);

    // The entries in the rig's order: a block alone, or a stretch of paths.
    std::vector<StripEntry> all;
    for (std::size_t p = 0; p < n;) {
        std::size_t q = p + 1;
        while (q < n && !serial[q]) {
            ++q;
        }
        if (q == p + 1 && !routes(rig.blocks[p].effect.kind)) {
            StripEntry card;
            card.block = p;
            all.push_back(std::move(card));
        } else {
            // A router with no stretch round it (a split whose paths are not
            // both taken) is a stretch of its own.
            all.push_back(stretchOf(rig, into, p, q));
        }
        p = q;
    }

    strip.hasCabinet = std::ranges::any_of(rig.blocks, [](const core::RigBlock& block) {
        return block.effect.kind == EffectKind::Cabinet;
    });

    // The blocks made at the input.
    std::size_t at = 0;
    while (at < all.size() && madeAtInput(rig, all[at])) {
        ++at;
    }
    const std::size_t inputEnd = at;
    const auto entries = [&](std::size_t from, std::size_t to) {
        return std::pair{all.begin() + static_cast<std::ptrdiff_t>(from),
                         all.begin() + static_cast<std::ptrdiff_t>(to)};
    };
    {
        const auto [from, to] = entries(0, inputEnd);
        put(strip, StripSection::Input, from, to);
    }

    // The amp: the first amp, or the last capture before the first cabinet.
    const std::size_t total = all.size();
    const auto cabinetAlone = [&](std::size_t entry) {
        return !all[entry].parallel() && isKind(rig, all[entry].block, EffectKind::Cabinet);
    };
    std::optional<std::size_t> amp;
    for (std::size_t e = inputEnd; e < total && !amp; ++e) {
        if (holds(rig, all[e], EffectKind::Amp)) {
            amp = e;
        }
    }
    if (!amp) {
        std::size_t before = total;
        for (std::size_t e = inputEnd; e < total; ++e) {
            if (holds(rig, all[e], EffectKind::Cabinet)) {
                before = e;
                break;
            }
        }
        for (std::size_t e = inputEnd; e < before; ++e) {
            if (holds(rig, all[e], EffectKind::Capture)) {
                amp = e;
            }
        }
    }
    strip.hasAmp = amp.has_value();

    // The first cabinet standing alone after the amp (or after the input with
    // no amp).
    std::optional<std::size_t> cabinet;
    for (std::size_t e = amp ? *amp + 1 : inputEnd; e < total && !cabinet; ++e) {
        if (cabinetAlone(e)) {
            cabinet = e;
        }
    }
    std::size_t cabinetEnd = cabinet.value_or(total);
    while (cabinet && cabinetEnd < total && cabinetAlone(cabinetEnd)) {
        ++cabinetEnd;
    }
    const std::size_t pedalsEnd = amp ? *amp : cabinet.value_or(total);
    {
        const auto [from, to] = entries(inputEnd, pedalsEnd);
        put(strip, StripSection::Pedals, from, to);
    }
    if (amp) {
        const std::size_t ampEnd = cabinet ? *cabinet : *amp + 1;
        const auto [from, to] = entries(*amp, ampEnd);
        put(strip, StripSection::Amp, from, to);
    }
    if (cabinet) {
        const auto [from, to] = entries(*cabinet, cabinetEnd);
        put(strip, StripSection::Cabinet, from, to);
    }
    {
        const std::size_t afterStart = cabinet ? cabinetEnd : amp ? *amp + 1 : total;
        const auto [from, to] = entries(afterStart, total);
        put(strip, StripSection::AfterAmp, from, to);
    }
    return strip;
}

std::span<const EffectKind> kindsOfSection(StripSection section) noexcept {
    switch (section) {
    case StripSection::Input:
        return kInput;
    case StripSection::Pedals:
        return kPedals;
    case StripSection::Amp:
        return kAmp;
    case StripSection::Cabinet:
        return kCabinet;
    case StripSection::AfterAmp:
        return kAfter;
    }
    return {};
}

} // namespace ghostnote::app
