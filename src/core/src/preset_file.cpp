// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

char lowerAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string lowered(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), lowerAscii);
    return out;
}

bool isContinuation(char c) noexcept {
    return (static_cast<unsigned char>(c) & 0xC0U) == 0x80U;
}

std::string_view trimmed(std::string_view text) noexcept {
    const std::size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return {};
    }
    const std::size_t last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}

// `text` cut to `most` bytes at a character.
std::string cutAt(std::string text, std::size_t most) {
    if (text.size() > most) {
        std::size_t cut = most;
        while (cut > 0 && isContinuation(text[cut])) {
            --cut;
        }
        text.resize(cut);
    }
    return text;
}

// `effect` as a preset holds it: no identifier, no changes; its switch only
// when `keepSwitch`.
Effect presetEffect(const Effect& effect, bool keepSwitch) {
    Effect kept;
    kept.kind = effect.kind;
    kept.bypassed = keepSwitch && effect.bypassed;
    kept.values = effect.values;
    return kept;
}

} // namespace

std::optional<EffectKind> PresetFile::kind() const noexcept {
    if (chain || effects.size() != 1) {
        return std::nullopt;
    }
    return effects.front().kind;
}

std::vector<std::string> presetTags(std::string_view text) {
    std::vector<std::string> tags;
    while (!text.empty() && tags.size() < kMostPresetTags) {
        const std::size_t comma = text.find(',');
        const std::string_view part = trimmed(text.substr(0, comma));
        text = comma == std::string_view::npos ? std::string_view{} : text.substr(comma + 1);
        std::string tag = std::string(trimmed(cutAt(lowered(part), kMaxPresetTag)));
        if (!tag.empty() && std::ranges::find(tags, tag) == tags.end()) {
            tags.push_back(std::move(tag));
        }
    }
    return tags;
}

void checkPresetFile(const PresetFile& preset) {
    if (trimmed(preset.name).empty() || preset.name.size() > kMaxPresetName) {
        throw std::invalid_argument(std::format(
            "a preset's name has 1 to {} bytes, not only spaces: \"{}\"", kMaxPresetName,
            preset.name.size() > kMaxPresetName ? preset.name.substr(0, 20) + "..." : preset.name));
    }
    if (preset.tags.size() > kMostPresetTags) {
        throw std::invalid_argument(std::format("a preset has at most {} tags", kMostPresetTags));
    }
    for (std::size_t t = 0; t < preset.tags.size(); ++t) {
        const std::string& tag = preset.tags[t];
        if (presetTags(tag) != std::vector<std::string>{tag} ||
            std::find(preset.tags.begin(), preset.tags.begin() + static_cast<std::ptrdiff_t>(t),
                      tag) != preset.tags.begin() + static_cast<std::ptrdiff_t>(t)) {
            throw std::invalid_argument(std::format("not a tag as a preset keeps it: \"{}\"", tag));
        }
    }
    if (preset.chain) {
        if (preset.effects.empty() || preset.effects.size() > kMaxEffects) {
            throw std::invalid_argument(
                std::format("a chain preset holds 1 to {} effects", kMaxEffects));
        }
    } else if (preset.effects.size() != 1) {
        throw std::invalid_argument("a preset of an effect holds one effect");
    }
    for (const Effect& effect : preset.effects) {
        // A kind only a rig holds may be one effect's preset (a rig block's);
        // a chain has no place for it.
        if (preset.chain && onlyInRig(effect.kind)) {
            throw std::invalid_argument(std::format("{} {} sits only in a rig, not in a chain",
                                                    articleFor(nameOf(effect.kind)),
                                                    nameOf(effect.kind)));
        }
        if (effect.id != 0 || !effect.changes.empty()) {
            throw std::invalid_argument(
                "an effect of a preset has no identifier and no changes during the song");
        }
        if (!preset.chain && effect.bypassed) {
            throw std::invalid_argument("a preset of an effect does not hold its switch");
        }
    }
    checkEffects(preset.effects);
}

PresetFile effectPresetOf(const Effect& effect, std::string name, std::vector<std::string> tags) {
    PresetFile preset{
        .name = std::move(name), .tags = std::move(tags), .effects = {}, .chain = false};
    preset.effects.push_back(presetEffect(effect, false));
    checkPresetFile(preset);
    return preset;
}

PresetFile chainPresetOf(std::span<const Effect> chain, std::string name,
                         std::vector<std::string> tags) {
    PresetFile preset{
        .name = std::move(name), .tags = std::move(tags), .effects = {}, .chain = true};
    preset.effects.reserve(chain.size());
    for (const Effect& effect : chain) {
        if (!isReturnFader(effect)) {
            preset.effects.push_back(presetEffect(effect, true));
        }
    }
    checkPresetFile(preset);
    return preset;
}

std::span<const double> presetValues(const PresetFile& preset) noexcept {
    if (!preset.kind()) {
        return {};
    }
    return preset.effects.front().values;
}

std::unique_ptr<Command> applyEffectPreset(const Song& song, ChainPlace place, std::size_t index,
                                           const PresetFile& preset) {
    const std::vector<Effect>& now = song.effects(place);
    if (index >= now.size()) {
        throw std::out_of_range(std::format("no effect {} in a chain of {}", index, now.size()));
    }
    const std::optional<EffectKind> kind = preset.kind();
    if (!kind) {
        throw std::invalid_argument("a chain preset replaces a chain, not one effect");
    }
    if (*kind != now[index].kind) {
        throw std::invalid_argument(std::format(
            "a preset of {} {} does not open into {} {}", articleFor(nameOf(*kind)), nameOf(*kind),
            articleFor(nameOf(now[index].kind)), nameOf(now[index].kind)));
    }
    const std::span<const double> values = presetValues(preset);
    std::vector<ParameterValue> set;
    set.reserve(values.size());
    for (std::size_t p = 0; p < values.size(); ++p) {
        set.push_back({.parameter = p, .value = values[p]});
    }
    return setEffectParameters(song, place, index, set, edit_names::kApplyPreset);
}

std::unique_ptr<Command> applyChainPreset(const Song& song, ChainPlace place,
                                          const PresetFile& preset) {
    if (!preset.chain) {
        throw std::invalid_argument("a preset of one effect opens into an effect, not a chain");
    }
    // A return's fader is no part of what the preset replaces: it stays, with
    // its changes, after the preset's effects.
    std::vector<Effect> now = song.effects(place);
    std::optional<Effect> fader;
    if (const auto at = std::ranges::find_if(now, isReturnFader); at != now.end()) {
        fader = std::move(*at);
        now.erase(at);
    }
    const bool same = std::ranges::equal(now, preset.effects, [](const Effect& a, const Effect& b) {
        return a.kind == b.kind && a.bypassed == b.bypassed && a.values == b.values &&
               a.changes.empty();
    });
    if (same) {
        return nullptr;
    }
    // New identifiers above the old ones: numbered over the old chain and the
    // new effects together.
    const auto replaced = static_cast<std::ptrdiff_t>(now.size());
    std::vector<Effect> numbered = std::move(now);
    numbered.reserve(numbered.size() + preset.effects.size() + 1);
    for (const Effect& effect : preset.effects) {
        Effect added = presetEffect(effect, true);
        added.id = nextEffectId(numbered);
        numbered.push_back(std::move(added));
    }
    if (fader) {
        numbered.push_back(std::move(*fader));
    }
    std::vector<Effect> chain(std::make_move_iterator(numbered.begin() + replaced),
                              std::make_move_iterator(numbered.end()));
    checkEffects(chain);
    for (const Effect& effect : chain) {
        if (onlyInRig(effect.kind)) {
            throw std::invalid_argument(std::format("{} {} sits only in a rig, not in a chain",
                                                    articleFor(nameOf(effect.kind)),
                                                    nameOf(effect.kind)));
        }
    }
    return std::make_unique<SetEffects>(place, std::move(chain),
                                        std::string(edit_names::kApplyChainPreset));
}

bool chainPresetFits(std::span<const Effect> chain, const PresetFile& preset) noexcept {
    if (!preset.chain) {
        return false;
    }
    std::size_t matched = 0;
    for (const Effect& effect : chain) {
        if (isReturnFader(effect)) {
            continue;
        }
        if (matched == preset.effects.size() || preset.effects[matched].kind != effect.kind) {
            return false;
        }
        ++matched;
    }
    return matched == preset.effects.size();
}

bool presetFound(std::string_view name, std::span<const std::string> tags,
                 std::string_view search) {
    const std::string lowName = lowered(name);
    std::size_t at = 0;
    const std::string text = lowered(search);
    while (at < text.size()) {
        const std::size_t start = text.find_first_not_of(' ', at);
        if (start == std::string::npos) {
            break;
        }
        const std::size_t end = std::min(text.find(' ', start), text.size());
        const std::string_view word = std::string_view(text).substr(start, end - start);
        at = end;
        const bool inTags = std::ranges::any_of(
            tags, [word](const std::string& tag) { return tag.find(word) != std::string::npos; });
        if (lowName.find(word) == std::string::npos && !inTags) {
            return false;
        }
    }
    return true;
}

std::string presetFileNameFor(std::string_view name,
                              const std::function<bool(std::string_view)>& taken) {
    return libraryFileNameFor(name, kPresetFileExtension, "preset", taken);
}

} // namespace ghostnote::core
