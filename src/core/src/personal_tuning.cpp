// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/ascii.hpp>
#include <ghostnote/core/personal_tuning.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>

namespace ghostnote::core {

namespace {

struct BuiltInDisplayMeta {
    std::string_view id;
    std::string_view name;
    InstrumentFamily family;
};

constexpr std::array<BuiltInDisplayMeta, 15> kBuiltInMeta{{
    {"guitar", "Guitar Standard", InstrumentFamily::Guitars},
    {"guitar-drop-d", "Guitar Drop D", InstrumentFamily::Guitars},
    {"guitar-half-step-down", "Guitar Half-Step Down", InstrumentFamily::Guitars},
    {"guitar-dadgad", "Guitar DADGAD", InstrumentFamily::Guitars},
    {"guitar-open-g", "Guitar Open G", InstrumentFamily::Guitars},
    {"guitar-open-d", "Guitar Open D", InstrumentFamily::Guitars},
    {"guitar-7", "Guitar 7-String", InstrumentFamily::Guitars},
    {"guitar-8", "Guitar 8-String", InstrumentFamily::Guitars},
    {"bass", "Bass Standard", InstrumentFamily::Basses},
    {"bass-drop-d", "Bass Drop D", InstrumentFamily::Basses},
    {"bass-5", "Bass 5-String", InstrumentFamily::Basses},
    {"bass-6", "Bass 6-String", InstrumentFamily::Basses},
    {"ukulele", "Ukulele Standard", InstrumentFamily::Other},
    {"mandolin", "Mandolin Standard", InstrumentFamily::Other},
    {"banjo", "Banjo Open G", InstrumentFamily::Other},
}};

std::string titleCaseSlug(std::string_view id) {
    std::string out;
    out.reserve(id.size());
    bool upperNext = true;
    for (char ch : id) {
        if (ch == '-') {
            out.push_back(' ');
            upperNext = true;
        } else {
            out.push_back(upperNext ? asciiUpper(ch) : ch);
            upperNext = false;
        }
    }
    return out;
}

InstrumentFamily inferBuiltInFamily(std::string_view id) noexcept {
    if (id.starts_with("guitar")) {
        return InstrumentFamily::Guitars;
    }
    if (id.starts_with("bass")) {
        return InstrumentFamily::Basses;
    }
    return InstrumentFamily::Other;
}

std::vector<TuningPresetEntry> makeBuiltInTuningPresets() {
    std::vector<TuningPresetEntry> out;
    const auto names = Tuning::presetNames();
    out.reserve(names.size());
    for (const std::string_view id : names) {
        const std::optional<Tuning> tuning = Tuning::preset(id);
        if (!tuning) {
            continue;
        }
        TuningPresetEntry entry;
        entry.id = std::string(id);
        entry.tuning = *tuning;
        entry.stringOrder = TuningStringOrder::LowestToHighest;
        entry.builtIn = true;

        const auto metaIt = std::ranges::find(kBuiltInMeta, id, &BuiltInDisplayMeta::id);
        if (metaIt != kBuiltInMeta.end()) {
            entry.name = std::string(metaIt->name);
            entry.family = metaIt->family;
        } else {
            entry.name = titleCaseSlug(id);
            entry.family = inferBuiltInFamily(id);
        }
        out.push_back(std::move(entry));
    }
    return out;
}

} // namespace

std::span<const TuningPresetEntry> TuningPresetTraits::builtIns() {
    return builtInTuningPresets();
}

std::optional<std::string> TuningPresetTraits::validate(Entry& entry) {
    entry.builtIn = false;
    return std::nullopt;
}

std::string TuningPresetEntry::formattedOpenStrings() const {
    if (stringOrder == TuningStringOrder::LowestToHighest) {
        return tuning.toString();
    }
    std::string text;
    for (int string = 1; string <= tuning.stringCount(); ++string) {
        if (!text.empty()) {
            text.push_back(' ');
        }
        text.append(tuning.openString(string).toString());
    }
    return text;
}

std::span<const TuningPresetEntry> builtInTuningPresets() {
    static const std::vector<TuningPresetEntry> kPresets = makeBuiltInTuningPresets();
    return kPresets;
}

std::optional<Tuning> parseTuningInOrder(std::string_view text, TuningStringOrder order) {
    if (order == TuningStringOrder::LowestToHighest) {
        return Tuning::parse(text);
    }
    std::array<Pitch, Tuning::kMaxStrings> highestFirst{};
    std::size_t count = 0;
    std::size_t pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && isAsciiSpace(text[pos])) {
            ++pos;
        }
        const std::size_t start = pos;
        while (pos < text.size() && !isAsciiSpace(text[pos])) {
            ++pos;
        }
        if (start == pos) {
            break;
        }
        const std::optional<Pitch> pitch = Pitch::parse(text.substr(start, pos - start));
        if (!pitch || count == highestFirst.size()) {
            return std::nullopt;
        }
        highestFirst[count++] = *pitch;
    }
    if (count == 0) {
        return std::nullopt;
    }
    return Tuning(std::span<const Pitch>(highestFirst.data(), count));
}

std::vector<TuningPresetEntry> PersonalTuningLibrary::allPresets() const {
    const std::span<const TuningPresetEntry> builtIns = builtInTuningPresets();
    const std::span<const TuningPresetEntry> personal = library_.entries();
    std::vector<TuningPresetEntry> all;
    all.reserve(builtIns.size() + personal.size());
    all.insert(all.end(), builtIns.begin(), builtIns.end());
    all.insert(all.end(), personal.begin(), personal.end());
    return all;
}

std::vector<TuningPresetEntry>
PersonalTuningLibrary::presetsForFamily(InstrumentFamily family) const {
    std::vector<TuningPresetEntry> filtered;
    const auto matches = [family](const TuningPresetEntry& entry) {
        return entry.family == family;
    };
    std::ranges::copy_if(builtInTuningPresets(), std::back_inserter(filtered), matches);
    std::ranges::copy_if(library_.entries(), std::back_inserter(filtered), matches);
    return filtered;
}

std::optional<TuningPresetEntry> PersonalTuningLibrary::findById(std::string_view id) const {
    if (const TuningPresetEntry* entry = library_.findAny(id)) {
        return *entry;
    }
    return std::nullopt;
}

std::optional<TuningPresetEntry> PersonalTuningLibrary::findByName(std::string_view name) const {
    if (const TuningPresetEntry* entry = library_.findByName(name)) {
        return *entry;
    }
    if (const TuningPresetEntry* entry = decltype(library_)::findBuiltInByName(name)) {
        return *entry;
    }
    return std::nullopt;
}

TuningPresetOperationResult
PersonalTuningLibrary::save(std::string_view name, InstrumentFamily family, const Tuning& tuning,
                            TuningStringOrder order, bool confirmReplace) {
    return library_.save(TuningPresetEntry{.id = {},
                                           .name = std::string(name),
                                           .family = family,
                                           .tuning = tuning,
                                           .stringOrder = order,
                                           .builtIn = false},
                         confirmReplace);
}

TuningPresetOperationResult
PersonalTuningLibrary::saveFromTrack(std::string_view name, InstrumentFamily family,
                                     const Tuning& openStrings, int trackCapo,
                                     TuningStringOrder order, bool confirmReplace) {
    TuningPresetOperationResult result = save(name, family, openStrings, order, confirmReplace);
    if (result.ok && trackCapo > 0) {
        result.message = "Saved open strings '" + result.entry->name +
                         "' separately from the track capo (fret " + std::to_string(trackCapo) +
                         ").";
    }
    return result;
}

} // namespace ghostnote::core
