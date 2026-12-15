// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/personal_tuning.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <ranges>
#include <string>
#include <string_view>

namespace ghostnote::core {

namespace {

constexpr bool isAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

constexpr char lowerAscii(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

constexpr char upperAscii(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - ('a' - 'A')) : ch;
}

std::string_view trimView(std::string_view text) noexcept {
    while (!text.empty() && isAsciiSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && isAsciiSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (lowerAscii(a[i]) != lowerAscii(b[i])) {
            return false;
        }
    }
    return true;
}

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
            out.push_back(upperNext ? upperAscii(ch) : ch);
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

bool matchesBuiltIn(std::string_view nameOrId) {
    const std::string_view trimmed = trimView(nameOrId);
    for (const auto& entry : builtInTuningPresets()) {
        if (equalsIgnoreCase(entry.id, trimmed) || equalsIgnoreCase(entry.name, trimmed)) {
            return true;
        }
    }
    return false;
}

std::string slugify(std::string_view name) {
    std::string slug;
    slug.reserve(name.size());
    bool lastDash = true;
    for (char ch : name) {
        const char lower = lowerAscii(ch);
        if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9')) {
            slug.push_back(lower);
            lastDash = false;
        } else if (!lastDash) {
            slug.push_back('-');
            lastDash = true;
        }
    }
    while (!slug.empty() && slug.back() == '-') {
        slug.pop_back();
    }
    if (slug.empty()) {
        slug = "tuning";
    }
    return slug;
}

TuningPresetOperationResult makeError(TuningPresetError err, std::string message,
                                      std::optional<std::string> conflictingId = std::nullopt) {
    TuningPresetOperationResult result;
    result.ok = false;
    result.error = err;
    result.message = std::move(message);
    result.conflictingId = std::move(conflictingId);
    return result;
}

} // namespace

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

std::vector<TuningPresetEntry> builtInTuningPresets() {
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
    std::vector<TuningPresetEntry> all = builtInTuningPresets();
    all.reserve(all.size() + personal_.size());
    for (const auto& entry : personal_) {
        all.push_back(entry);
    }
    return all;
}

std::vector<TuningPresetEntry>
PersonalTuningLibrary::presetsForFamily(InstrumentFamily family) const {
    std::vector<TuningPresetEntry> filtered;
    for (const auto& entry : builtInTuningPresets()) {
        if (entry.family == family) {
            filtered.push_back(entry);
        }
    }
    for (const auto& entry : personal_) {
        if (entry.family == family) {
            filtered.push_back(entry);
        }
    }
    return filtered;
}

std::optional<TuningPresetEntry> PersonalTuningLibrary::findById(std::string_view id) const {
    for (const auto& entry : personal_) {
        if (entry.id == id) {
            return entry;
        }
    }
    for (const auto& entry : builtInTuningPresets()) {
        if (entry.id == id) {
            return entry;
        }
    }
    return std::nullopt;
}

std::optional<TuningPresetEntry> PersonalTuningLibrary::findByName(std::string_view name) const {
    const std::string_view trimmed = trimView(name);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    for (const auto& entry : personal_) {
        if (equalsIgnoreCase(entry.name, trimmed) || equalsIgnoreCase(entry.id, trimmed)) {
            return entry;
        }
    }
    for (const auto& entry : builtInTuningPresets()) {
        if (equalsIgnoreCase(entry.name, trimmed) || equalsIgnoreCase(entry.id, trimmed)) {
            return entry;
        }
    }
    return std::nullopt;
}

TuningPresetOperationResult
PersonalTuningLibrary::save(std::string_view name, InstrumentFamily family, const Tuning& tuning,
                            TuningStringOrder order, bool confirmReplace) {
    const std::string_view trimmed = trimView(name);
    if (trimmed.empty()) {
        return makeError(TuningPresetError::EmptyName, "Enter a name for the tuning preset.");
    }
    if (matchesBuiltIn(trimmed)) {
        return makeError(TuningPresetError::BuiltInReadOnly,
                         "Built-in tuning names are read-only; duplicate or choose another name.");
    }

    const auto existingIt = std::ranges::find_if(personal_, [&](const TuningPresetEntry& item) {
        return equalsIgnoreCase(item.name, trimmed);
    });
    if (existingIt != personal_.end()) {
        if (!confirmReplace) {
            return makeError(TuningPresetError::ConfirmationRequired,
                             "A personal tuning named '" + existingIt->name +
                                 "' already exists. Confirm replacement to overwrite it.",
                             existingIt->id);
        }
        existingIt->name = std::string(trimmed);
        existingIt->family = family;
        existingIt->tuning = tuning;
        existingIt->stringOrder = order;
        existingIt->builtIn = false;

        TuningPresetOperationResult result;
        result.ok = true;
        result.error = TuningPresetError::None;
        result.message = "Replaced personal tuning '" + existingIt->name + "'.";
        result.entry = *existingIt;
        return result;
    }

    TuningPresetEntry created;
    created.id = makeUniqueId(trimmed);
    created.name = std::string(trimmed);
    created.family = family;
    created.tuning = tuning;
    created.stringOrder = order;
    created.builtIn = false;
    personal_.push_back(created);

    TuningPresetOperationResult result;
    result.ok = true;
    result.error = TuningPresetError::None;
    result.message = "Saved personal tuning '" + created.name + "'.";
    result.entry = std::move(created);
    return result;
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

TuningPresetOperationResult PersonalTuningLibrary::duplicate(std::string_view sourceId,
                                                             std::string_view newName) {
    const std::optional<TuningPresetEntry> source = findById(sourceId);
    if (!source) {
        return makeError(TuningPresetError::NotFound, "Tuning preset not found.");
    }

    std::string targetName;
    if (newName.empty()) {
        targetName = makeCopyName(source->name);
    } else {
        const std::string_view trimmed = trimView(newName);
        if (trimmed.empty()) {
            return makeError(TuningPresetError::EmptyName,
                             "Enter a name for the duplicated tuning preset.");
        }
        if (matchesBuiltIn(trimmed)) {
            return makeError(TuningPresetError::BuiltInReadOnly,
                             "Built-in tuning names are read-only; choose a personal name.");
        }
        const bool collides = std::ranges::any_of(personal_, [&](const TuningPresetEntry& item) {
            return equalsIgnoreCase(item.name, trimmed);
        });
        if (collides) {
            return makeError(TuningPresetError::DuplicateName, "A personal tuning named '" +
                                                                   std::string(trimmed) +
                                                                   "' already exists.");
        }
        targetName = std::string(trimmed);
    }

    TuningPresetEntry copy = *source;
    copy.id = makeUniqueId(targetName);
    copy.name = std::move(targetName);
    copy.builtIn = false;
    personal_.push_back(copy);

    TuningPresetOperationResult result;
    result.ok = true;
    result.error = TuningPresetError::None;
    result.message = "Created editable tuning copy '" + copy.name + "'.";
    result.entry = std::move(copy);
    return result;
}

TuningPresetOperationResult PersonalTuningLibrary::rename(std::string_view id,
                                                          std::string_view newName) {
    for (const auto& builtIn : builtInTuningPresets()) {
        if (builtIn.id == id) {
            return makeError(TuningPresetError::BuiltInReadOnly,
                             "Built-in tuning presets cannot be renamed; duplicate it first.");
        }
    }

    const auto it = std::ranges::find(personal_, id, &TuningPresetEntry::id);
    if (it == personal_.end()) {
        return makeError(TuningPresetError::NotFound, "Personal tuning preset not found.");
    }

    const std::string_view trimmed = trimView(newName);
    if (trimmed.empty()) {
        return makeError(TuningPresetError::EmptyName, "Enter a non-empty tuning preset name.");
    }
    if (matchesBuiltIn(trimmed)) {
        return makeError(TuningPresetError::BuiltInReadOnly,
                         "Built-in tuning names are read-only; choose another name.");
    }

    const auto conflictIt = std::ranges::find_if(personal_, [&](const TuningPresetEntry& item) {
        return item.id != id && equalsIgnoreCase(item.name, trimmed);
    });
    if (conflictIt != personal_.end()) {
        return makeError(TuningPresetError::DuplicateName,
                         "A personal tuning named '" + conflictIt->name + "' already exists.",
                         conflictIt->id);
    }

    it->name = std::string(trimmed);
    TuningPresetOperationResult result;
    result.ok = true;
    result.error = TuningPresetError::None;
    result.message = "Renamed personal tuning to '" + it->name + "'.";
    result.entry = *it;
    return result;
}

TuningPresetOperationResult PersonalTuningLibrary::remove(std::string_view id) {
    for (const auto& builtIn : builtInTuningPresets()) {
        if (builtIn.id == id) {
            return makeError(TuningPresetError::BuiltInReadOnly,
                             "Built-in tuning presets cannot be deleted.");
        }
    }

    const auto it = std::ranges::find(personal_, id, &TuningPresetEntry::id);
    if (it == personal_.end()) {
        return makeError(TuningPresetError::NotFound, "Personal tuning preset not found.");
    }

    TuningPresetEntry removed = *it;
    personal_.erase(it);

    TuningPresetOperationResult result;
    result.ok = true;
    result.error = TuningPresetError::None;
    result.message = "Removed personal tuning '" + removed.name + "'.";
    result.entry = std::move(removed);
    return result;
}

bool PersonalTuningLibrary::addLoadedEntry(TuningPresetEntry entry) {
    const std::string_view trimmedId = trimView(entry.id);
    const std::string_view trimmedName = trimView(entry.name);
    if (trimmedId.empty() || trimmedName.empty()) {
        return false;
    }
    entry.id = std::string(trimmedId);
    entry.name = std::string(trimmedName);
    entry.builtIn = false;

    if (matchesBuiltIn(entry.id) || matchesBuiltIn(entry.name)) {
        return false;
    }
    const bool conflict = std::ranges::any_of(personal_, [&](const TuningPresetEntry& item) {
        return item.id == entry.id || equalsIgnoreCase(item.name, entry.name);
    });
    if (conflict) {
        return false;
    }
    personal_.push_back(std::move(entry));
    return true;
}

std::string PersonalTuningLibrary::makeUniqueId(std::string_view name) const {
    const std::string base = "user:" + slugify(name);
    std::string candidate = base;
    int suffix = 2;
    while (findById(candidate).has_value()) {
        candidate = base + "-" + std::to_string(suffix++);
    }
    return candidate;
}

std::string PersonalTuningLibrary::makeCopyName(std::string_view baseName) const {
    const std::string first = std::string(baseName) + " (Copy)";
    if (!findByName(first).has_value()) {
        return first;
    }
    int n = 2;
    while (true) {
        std::string candidate = std::string(baseName) + " (Copy " + std::to_string(n++) + ")";
        if (!findByName(candidate).has_value()) {
            return candidate;
        }
    }
}

} // namespace ghostnote::core
