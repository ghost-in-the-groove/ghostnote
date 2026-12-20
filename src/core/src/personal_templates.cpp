// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/ascii.hpp>
#include <ghostnote/core/personal_templates.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

std::vector<std::string> mergeWarnings(const SongTemplate& tmpl, std::vector<std::string> extra) {
    std::vector<std::string> merged;
    merged.reserve(tmpl.missingSounds.size() + extra.size());
    for (const std::string& missing : tmpl.missingSounds) {
        std::string msg = "Missing optional sound: " + missing;
        if (std::ranges::find(merged, msg) == merged.end()) {
            merged.push_back(std::move(msg));
        }
    }
    for (std::string& item : extra) {
        if (!item.empty() && std::ranges::find(merged, item) == merged.end()) {
            merged.push_back(std::move(item));
        }
    }
    return merged;
}

std::vector<PersonalTemplateEntry> makeBuiltInEntries() {
    std::vector<PersonalTemplateEntry> out;
    out.reserve(builtInSongTemplateIds().size());
    for (const std::string_view id : builtInSongTemplateIds()) {
        if (std::optional<SongTemplate> tmpl = builtInSongTemplate(id)) {
            out.push_back(PersonalTemplateEntry{.tmpl = std::move(*tmpl), .warnings = {}});
        }
    }
    return out;
}

BuiltInTemplateSummary summarizeEntry(const PersonalTemplateEntry& entry) {
    BuiltInTemplateSummary summary = summarizeSongTemplate(entry.tmpl);
    summary.builtIn = false;
    return summary;
}

} // namespace

std::span<const PersonalTemplateEntry> PersonalTemplateTraits::builtIns() {
    static const std::vector<PersonalTemplateEntry> kBuiltIns = makeBuiltInEntries();
    return kBuiltIns;
}

std::optional<std::string> PersonalTemplateTraits::validate(Entry& entry) {
    if (std::optional<std::string> invalid = validateSongTemplate(entry.tmpl)) {
        return invalid;
    }
    entry.warnings = mergeWarnings(entry.tmpl, std::move(entry.warnings));
    return std::nullopt;
}

std::vector<BuiltInTemplateSummary> PersonalTemplateLibrary::allSummaries() const {
    std::vector<BuiltInTemplateSummary> out = builtInSongTemplateSummaries();
    out.reserve(out.size() + library_.entries().size());
    for (const PersonalTemplateEntry& entry : library_.entries()) {
        out.push_back(summarizeEntry(entry));
    }
    return out;
}

std::vector<BuiltInTemplateSummary> PersonalTemplateLibrary::personalSummaries() const {
    std::vector<BuiltInTemplateSummary> out;
    out.reserve(library_.entries().size());
    for (const PersonalTemplateEntry& entry : library_.entries()) {
        out.push_back(summarizeEntry(entry));
    }
    return out;
}

std::optional<SongTemplate> PersonalTemplateLibrary::findById(std::string_view id) const {
    if (const PersonalTemplateEntry* entry = library_.findAny(id)) {
        return entry->tmpl;
    }
    return std::nullopt;
}

std::optional<PersonalTemplateEntry>
PersonalTemplateLibrary::findPersonalById(std::string_view id) const {
    if (const PersonalTemplateEntry* entry = library_.find(id)) {
        return *entry;
    }
    return std::nullopt;
}

std::optional<PersonalTemplateEntry>
PersonalTemplateLibrary::findPersonalByName(std::string_view name) const {
    if (const PersonalTemplateEntry* entry = library_.findByName(name)) {
        return *entry;
    }
    return std::nullopt;
}

std::optional<Song> PersonalTemplateLibrary::instantiate(std::string_view id) const {
    if (const PersonalTemplateEntry* entry = library_.findAny(id)) {
        return instantiateSongTemplate(entry->tmpl);
    }
    return std::nullopt;
}

PersonalTemplateOperationResult PersonalTemplateLibrary::saveFromSong(
    const Song& source, std::string_view name, const SongTemplateOptions& options,
    const TemplateViewHints& viewHints, std::string_view description, bool confirmReplace) {
    return saveTemplate(extractSongTemplate(source, options, viewHints,
                                            std::string(trimAscii(name)),
                                            std::string(trimAscii(description))),
                        confirmReplace);
}

PersonalTemplateOperationResult PersonalTemplateLibrary::replaceFromSong(
    std::string_view id, const Song& source, const SongTemplateOptions& options,
    const TemplateViewHints& viewHints, std::string_view description, bool confirmReplace) {
    const PersonalTemplateEntry* current = library_.find(id);
    if (current == nullptr) {
        // Refused as a built-in or a missing template before any extraction.
        return library_.replace(id, PersonalTemplateEntry{});
    }
    SongTemplate extracted = extractSongTemplate(
        source, options, viewHints, current->tmpl.name,
        description.empty() ? current->tmpl.description : std::string(trimAscii(description)));
    return replaceTemplate(id, std::move(extracted), confirmReplace);
}

PersonalTemplateOperationResult PersonalTemplateLibrary::replaceTemplate(std::string_view id,
                                                                         SongTemplate tmpl,
                                                                         bool confirmReplace) {
    const PersonalTemplateEntry* current = library_.find(id);
    if (current != nullptr && !confirmReplace) {
        return PersonalTemplateOperationResult{
            .ok = false,
            .error = PersonalLibraryError::ConfirmationRequired,
            .message = "Confirm replacing personal template '" + current->tmpl.name + "'.",
            .entry = std::nullopt,
            .conflictingId = current->tmpl.id,
        };
    }
    if (current != nullptr && trimAscii(tmpl.name).empty()) {
        tmpl.name = current->tmpl.name;
    }
    return library_.replace(id, PersonalTemplateEntry{.tmpl = std::move(tmpl), .warnings = {}});
}

} // namespace ghostnote::core
