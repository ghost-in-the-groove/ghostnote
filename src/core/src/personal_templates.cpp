// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/personal_templates.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

constexpr bool isAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

constexpr char lowerAscii(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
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
        slug = "template";
    }
    return slug;
}

bool matchesBuiltInNameOrId(std::string_view nameOrId) {
    const std::string_view trimmed = trimView(nameOrId);
    if (trimmed.empty()) {
        return false;
    }
    for (const std::string_view builtInId : builtInSongTemplateIds()) {
        if (equalsIgnoreCase(builtInId, trimmed)) {
            return true;
        }
        if (const std::optional<SongTemplate> builtIn = builtInSongTemplate(builtInId)) {
            if (equalsIgnoreCase(builtIn->name, trimmed)) {
                return true;
            }
        }
    }
    return false;
}

std::vector<std::string> mergeWarnings(const SongTemplate& tmpl,
                                       std::vector<std::string> extra = {}) {
    std::vector<std::string> merged;
    merged.reserve(tmpl.missingSounds.size() + extra.size());
    for (const std::string& missing : tmpl.missingSounds) {
        const std::string msg = "Missing optional sound: " + missing;
        if (std::ranges::find(merged, msg) == merged.end()) {
            merged.push_back(msg);
        }
    }
    for (std::string& item : extra) {
        if (!item.empty() && std::ranges::find(merged, item) == merged.end()) {
            merged.push_back(std::move(item));
        }
    }
    return merged;
}

PersonalTemplateOperationResult makeError(PersonalTemplateError error, std::string message,
                                          std::optional<std::string> conflictingId = std::nullopt) {
    PersonalTemplateOperationResult result;
    result.ok = false;
    result.error = error;
    result.message = std::move(message);
    result.conflictingId = std::move(conflictingId);
    return result;
}

BuiltInTemplateSummary summarizeEntry(const PersonalTemplateEntry& entry) {
    BuiltInTemplateSummary summary = summarizeSongTemplate(entry.tmpl);
    summary.builtIn = false;
    return summary;
}

} // namespace

std::vector<BuiltInTemplateSummary> PersonalTemplateLibrary::allSummaries() const {
    std::vector<BuiltInTemplateSummary> out = builtInSongTemplateSummaries();
    out.reserve(out.size() + personal_.size());
    for (const PersonalTemplateEntry& entry : personal_) {
        out.push_back(summarizeEntry(entry));
    }
    return out;
}

std::vector<BuiltInTemplateSummary> PersonalTemplateLibrary::personalSummaries() const {
    std::vector<BuiltInTemplateSummary> out;
    out.reserve(personal_.size());
    for (const PersonalTemplateEntry& entry : personal_) {
        out.push_back(summarizeEntry(entry));
    }
    return out;
}

std::optional<SongTemplate> PersonalTemplateLibrary::findById(std::string_view id) const {
    for (const PersonalTemplateEntry& entry : personal_) {
        if (entry.tmpl.id == id) {
            return entry.tmpl;
        }
    }
    return builtInSongTemplate(id);
}

std::optional<PersonalTemplateEntry>
PersonalTemplateLibrary::findPersonalById(std::string_view id) const {
    for (const PersonalTemplateEntry& entry : personal_) {
        if (entry.tmpl.id == id) {
            return entry;
        }
    }
    return std::nullopt;
}

std::optional<PersonalTemplateEntry>
PersonalTemplateLibrary::findPersonalByName(std::string_view name) const {
    const std::string_view trimmed = trimView(name);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    for (const PersonalTemplateEntry& entry : personal_) {
        if (equalsIgnoreCase(entry.tmpl.name, trimmed) ||
            equalsIgnoreCase(entry.tmpl.id, trimmed)) {
            return entry;
        }
    }
    return std::nullopt;
}

std::optional<Song> PersonalTemplateLibrary::instantiate(std::string_view id) const {
    const std::optional<SongTemplate> tmpl = findById(id);
    if (!tmpl) {
        return std::nullopt;
    }
    return instantiateSongTemplate(*tmpl);
}

PersonalTemplateOperationResult PersonalTemplateLibrary::saveFromSong(
    const Song& source, std::string_view name, const SongTemplateOptions& options,
    const TemplateViewHints& viewHints, std::string_view description, bool confirmReplace) {
    const std::string_view trimmed = trimView(name);
    if (trimmed.empty()) {
        return makeError(PersonalTemplateError::EmptyName, "Enter a name for the template.");
    }
    if (matchesBuiltInNameOrId(trimmed)) {
        return makeError(PersonalTemplateError::BuiltInReadOnly,
                         "Built-in template names are read-only; choose another name.");
    }

    SongTemplate tmpl = extractSongTemplate(source, options, viewHints, std::string(trimmed),
                                            std::string(trimView(description)));
    return saveTemplate(std::move(tmpl), confirmReplace);
}

PersonalTemplateOperationResult PersonalTemplateLibrary::saveTemplate(SongTemplate tmpl,
                                                                      bool confirmReplace) {
    const std::string trimmedName(trimView(tmpl.name));
    if (trimmedName.empty()) {
        return makeError(PersonalTemplateError::EmptyName, "Enter a name for the template.");
    }
    if (matchesBuiltInNameOrId(trimmedName) || isBuiltInSongTemplateId(tmpl.id)) {
        return makeError(PersonalTemplateError::BuiltInReadOnly,
                         "Built-in templates are read-only; choose another name.");
    }
    tmpl.name = trimmedName;

    if (const std::optional<std::string> invalid = validateSongTemplate(tmpl)) {
        return makeError(PersonalTemplateError::InvalidTemplate, *invalid);
    }

    const auto existingIt = std::ranges::find_if(personal_, [&](const PersonalTemplateEntry& item) {
        return equalsIgnoreCase(item.tmpl.name, trimmedName);
    });
    if (existingIt != personal_.end()) {
        if (!confirmReplace) {
            return makeError(PersonalTemplateError::ConfirmationRequired,
                             "A personal template named '" + existingIt->tmpl.name +
                                 "' already exists. Confirm replacement to overwrite it.",
                             existingIt->tmpl.id);
        }
        tmpl.id = existingIt->tmpl.id;
        std::vector<std::string> warnings = mergeWarnings(tmpl);
        existingIt->tmpl = std::move(tmpl);
        existingIt->warnings = warnings;

        PersonalTemplateOperationResult result;
        result.ok = true;
        result.error = PersonalTemplateError::None;
        result.message = "Replaced personal template '" + existingIt->tmpl.name + "'.";
        result.tmpl = existingIt->tmpl;
        result.warnings = std::move(warnings);
        return result;
    }

    if (tmpl.id.empty() || findById(tmpl.id).has_value() || isBuiltInSongTemplateId(tmpl.id)) {
        tmpl.id = makeUniqueId(trimmedName);
    }
    std::vector<std::string> warnings = mergeWarnings(tmpl);
    personal_.push_back(PersonalTemplateEntry{.tmpl = tmpl, .warnings = warnings});

    PersonalTemplateOperationResult result;
    result.ok = true;
    result.error = PersonalTemplateError::None;
    result.message = "Saved personal template '" + tmpl.name + "'.";
    result.tmpl = std::move(tmpl);
    result.warnings = std::move(warnings);
    return result;
}

PersonalTemplateOperationResult PersonalTemplateLibrary::replaceFromSong(
    std::string_view id, const Song& source, const SongTemplateOptions& options,
    const TemplateViewHints& viewHints, std::string_view description, bool confirmReplace) {
    if (isBuiltInSongTemplateId(id)) {
        return makeError(
            PersonalTemplateError::BuiltInReadOnly,
            "Built-in templates cannot be replaced; save a personal template instead.");
    }
    const auto it = std::ranges::find_if(
        personal_, [&](const PersonalTemplateEntry& item) { return item.tmpl.id == id; });
    if (it == personal_.end()) {
        return makeError(PersonalTemplateError::NotFound, "Personal template not found.");
    }

    SongTemplate extracted = extractSongTemplate(
        source, options, viewHints, it->tmpl.name,
        description.empty() ? it->tmpl.description : std::string(trimView(description)));
    return replaceTemplate(id, std::move(extracted), confirmReplace);
}

PersonalTemplateOperationResult PersonalTemplateLibrary::replaceTemplate(std::string_view id,
                                                                         SongTemplate tmpl,
                                                                         bool confirmReplace) {
    if (isBuiltInSongTemplateId(id)) {
        return makeError(PersonalTemplateError::BuiltInReadOnly,
                         "Built-in templates cannot be replaced.");
    }
    const auto it = std::ranges::find_if(
        personal_, [&](const PersonalTemplateEntry& item) { return item.tmpl.id == id; });
    if (it == personal_.end()) {
        return makeError(PersonalTemplateError::NotFound, "Personal template not found.");
    }
    if (!confirmReplace) {
        return makeError(PersonalTemplateError::ConfirmationRequired,
                         "Confirm replacing personal template '" + it->tmpl.name + "'.",
                         it->tmpl.id);
    }

    const std::string_view trimmed = trimView(tmpl.name);
    const std::string targetName = trimmed.empty() ? it->tmpl.name : std::string(trimmed);
    if (matchesBuiltInNameOrId(targetName)) {
        return makeError(PersonalTemplateError::BuiltInReadOnly,
                         "Built-in template names are read-only; choose another name.");
    }
    const auto conflictIt = std::ranges::find_if(personal_, [&](const PersonalTemplateEntry& item) {
        return item.tmpl.id != id && equalsIgnoreCase(item.tmpl.name, targetName);
    });
    if (conflictIt != personal_.end()) {
        return makeError(PersonalTemplateError::DuplicateName,
                         "A personal template named '" + conflictIt->tmpl.name +
                             "' already exists.",
                         conflictIt->tmpl.id);
    }

    tmpl.id = std::string(id);
    tmpl.name = targetName;
    if (const std::optional<std::string> invalid = validateSongTemplate(tmpl)) {
        return makeError(PersonalTemplateError::InvalidTemplate, *invalid);
    }

    std::vector<std::string> warnings = mergeWarnings(tmpl);
    it->tmpl = std::move(tmpl);
    it->warnings = warnings;

    PersonalTemplateOperationResult result;
    result.ok = true;
    result.error = PersonalTemplateError::None;
    result.message = "Replaced personal template '" + it->tmpl.name + "'.";
    result.tmpl = it->tmpl;
    result.warnings = std::move(warnings);
    return result;
}

PersonalTemplateOperationResult PersonalTemplateLibrary::duplicate(std::string_view sourceId,
                                                                   std::string_view newName) {
    const std::optional<SongTemplate> source = findById(sourceId);
    if (!source) {
        return makeError(PersonalTemplateError::NotFound, "Template not found.");
    }

    std::string targetName;
    if (newName.empty()) {
        targetName = makeCopyName(source->name);
    } else {
        const std::string_view trimmed = trimView(newName);
        if (trimmed.empty()) {
            return makeError(PersonalTemplateError::EmptyName,
                             "Enter a name for the duplicated template.");
        }
        if (matchesBuiltInNameOrId(trimmed)) {
            return makeError(PersonalTemplateError::BuiltInReadOnly,
                             "Built-in template names are read-only; choose a personal name.");
        }
        if (findPersonalByName(trimmed).has_value()) {
            return makeError(PersonalTemplateError::DuplicateName, "A personal template named '" +
                                                                       std::string(trimmed) +
                                                                       "' already exists.");
        }
        targetName = std::string(trimmed);
    }

    SongTemplate copy = *source;
    copy.id = makeUniqueId(targetName);
    copy.name = std::move(targetName);

    std::vector<std::string> warnings = mergeWarnings(copy);
    personal_.push_back(PersonalTemplateEntry{.tmpl = copy, .warnings = warnings});

    PersonalTemplateOperationResult result;
    result.ok = true;
    result.error = PersonalTemplateError::None;
    result.message = "Created editable template copy '" + copy.name + "'.";
    result.tmpl = std::move(copy);
    result.warnings = std::move(warnings);
    return result;
}

PersonalTemplateOperationResult PersonalTemplateLibrary::rename(std::string_view id,
                                                                std::string_view newName) {
    if (isBuiltInSongTemplateId(id)) {
        return makeError(PersonalTemplateError::BuiltInReadOnly,
                         "Built-in templates cannot be renamed; duplicate it first.");
    }
    const auto it = std::ranges::find_if(
        personal_, [&](const PersonalTemplateEntry& item) { return item.tmpl.id == id; });
    if (it == personal_.end()) {
        return makeError(PersonalTemplateError::NotFound, "Personal template not found.");
    }

    const std::string_view trimmed = trimView(newName);
    if (trimmed.empty()) {
        return makeError(PersonalTemplateError::EmptyName, "Enter a non-empty template name.");
    }
    if (matchesBuiltInNameOrId(trimmed)) {
        return makeError(PersonalTemplateError::BuiltInReadOnly,
                         "Built-in template names are read-only; choose another name.");
    }

    const auto conflictIt = std::ranges::find_if(personal_, [&](const PersonalTemplateEntry& item) {
        return item.tmpl.id != id && equalsIgnoreCase(item.tmpl.name, trimmed);
    });
    if (conflictIt != personal_.end()) {
        return makeError(PersonalTemplateError::DuplicateName,
                         "A personal template named '" + conflictIt->tmpl.name +
                             "' already exists.",
                         conflictIt->tmpl.id);
    }

    it->tmpl.name = std::string(trimmed);

    PersonalTemplateOperationResult result;
    result.ok = true;
    result.error = PersonalTemplateError::None;
    result.message = "Renamed personal template to '" + it->tmpl.name + "'.";
    result.tmpl = it->tmpl;
    result.warnings = it->warnings;
    return result;
}

PersonalTemplateOperationResult PersonalTemplateLibrary::remove(std::string_view id) {
    if (isBuiltInSongTemplateId(id)) {
        return makeError(PersonalTemplateError::BuiltInReadOnly,
                         "Built-in templates cannot be deleted.");
    }
    const auto it = std::ranges::find_if(
        personal_, [&](const PersonalTemplateEntry& item) { return item.tmpl.id == id; });
    if (it == personal_.end()) {
        return makeError(PersonalTemplateError::NotFound, "Personal template not found.");
    }

    SongTemplate removed = it->tmpl;
    personal_.erase(it);

    PersonalTemplateOperationResult result;
    result.ok = true;
    result.error = PersonalTemplateError::None;
    result.message = "Removed personal template '" + removed.name + "'.";
    result.tmpl = std::move(removed);
    return result;
}

bool PersonalTemplateLibrary::addLoadedEntry(SongTemplate tmpl, std::vector<std::string> warnings) {
    const std::string_view trimmedId = trimView(tmpl.id);
    const std::string_view trimmedName = trimView(tmpl.name);
    if (trimmedId.empty() || trimmedName.empty()) {
        return false;
    }
    tmpl.id = std::string(trimmedId);
    tmpl.name = std::string(trimmedName);

    if (matchesBuiltInNameOrId(tmpl.id) || matchesBuiltInNameOrId(tmpl.name)) {
        return false;
    }
    if (validateSongTemplate(tmpl).has_value()) {
        return false;
    }
    const bool conflict = std::ranges::any_of(personal_, [&](const PersonalTemplateEntry& item) {
        return item.tmpl.id == tmpl.id || equalsIgnoreCase(item.tmpl.name, tmpl.name);
    });
    if (conflict) {
        return false;
    }
    std::vector<std::string> merged = mergeWarnings(tmpl, std::move(warnings));
    personal_.push_back(
        PersonalTemplateEntry{.tmpl = std::move(tmpl), .warnings = std::move(merged)});
    return true;
}

std::string PersonalTemplateLibrary::makeUniqueId(std::string_view name) const {
    const std::string base = "personal-" + slugify(name);
    std::string candidate = base;
    int suffix = 2;
    while (findById(candidate).has_value()) {
        candidate = base + "-" + std::to_string(suffix++);
    }
    return candidate;
}

std::string PersonalTemplateLibrary::makeCopyName(std::string_view baseName) const {
    const std::string first = std::string(baseName) + " (Copy)";
    if (!matchesBuiltInNameOrId(first) && !findPersonalByName(first).has_value()) {
        return first;
    }
    int n = 2;
    while (true) {
        std::string candidate = std::string(baseName) + " (Copy " + std::to_string(n++) + ")";
        if (!matchesBuiltInNameOrId(candidate) && !findPersonalByName(candidate).has_value()) {
            return candidate;
        }
    }
}

} // namespace ghostnote::core
