// SPDX-License-Identifier: AGPL-3.0-or-later
// Personal song template library and management beside read-only built-ins
// (Milestone 9D, IT-12, ADR-0439), under the rules of a personal library
// (ADR-0459).
#pragma once

#include <ghostnote/core/loss.hpp>
#include <ghostnote/core/personal_library.hpp>
#include <ghostnote/core/song_template.hpp>
#include <ghostnote/core/song_templates.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// A saved personal song template together with any non-fatal warnings
/// surfaced on extraction or load (such as omitted/missing optional sounds).
struct PersonalTemplateEntry {
    SongTemplate tmpl{};
    std::vector<Loss> warnings{};

    friend bool operator==(const PersonalTemplateEntry&, const PersonalTemplateEntry&) = default;
};

/// How song templates live in a personal library (personal_library.hpp).
struct PersonalTemplateTraits {
    using Entry = PersonalTemplateEntry;
    static constexpr std::string_view kNoun = "template";
    static constexpr bool kBuiltInNamesReserved = true;

    static std::string& id(Entry& entry) noexcept { return entry.tmpl.id; }
    static const std::string& id(const Entry& entry) noexcept { return entry.tmpl.id; }
    static std::string& name(Entry& entry) noexcept { return entry.tmpl.name; }
    static const std::string& name(const Entry& entry) noexcept { return entry.tmpl.name; }
    /// The built-in templates, made once.
    static std::span<const Entry> builtIns();
    /// validateSongTemplate(), then the entry's warnings with one for each
    /// missing optional sound.
    static std::optional<std::string> validate(Entry& entry);
};

/// Result of saving, replacing, duplicating, renaming or removing a personal
/// song template.
using PersonalTemplateOperationResult = PersonalLibraryResult<PersonalTemplateEntry>;

/// Editable personal song templates beside the read-only built-in ones.
/// Instantiating a template always produces an independent Song copy.
class PersonalTemplateLibrary {
public:
    /// Returns saved personal templates in display order.
    [[nodiscard]] std::span<const PersonalTemplateEntry> personalTemplates() const noexcept {
        return library_.entries();
    }

    /// Returns preview summaries for all built-in templates followed by personal
    /// templates.
    [[nodiscard]] std::vector<BuiltInTemplateSummary> allSummaries() const;

    /// Returns preview summaries for saved personal templates only.
    [[nodiscard]] std::vector<BuiltInTemplateSummary> personalSummaries() const;

    /// Finds a template (personal or built-in) by exact identifier.
    [[nodiscard]] std::optional<SongTemplate> findById(std::string_view id) const;

    /// Finds a personal template entry (with warnings) by exact identifier.
    [[nodiscard]] std::optional<PersonalTemplateEntry> findPersonalById(std::string_view id) const;

    /// Finds a personal template entry by trimmed name or id, ASCII case ignored.
    [[nodiscard]] std::optional<PersonalTemplateEntry>
    findPersonalByName(std::string_view name) const;

    /// Instantiates a fresh independent Song copy from a built-in or personal
    /// template matching `id`.
    [[nodiscard]] std::optional<Song> instantiate(std::string_view id) const;

    /// Extracts and saves a personal template from `source` using IT-10
    /// `options` and `viewHints`. Never mutates `source`. Rejects empty or
    /// built-in names; when a personal template with the same name exists,
    /// fails with ConfirmationRequired unless `confirmReplace` is true.
    [[nodiscard]] PersonalTemplateOperationResult
    saveFromSong(const Song& source, std::string_view name, const SongTemplateOptions& options = {},
                 const TemplateViewHints& viewHints = {}, std::string_view description = {},
                 bool confirmReplace = false);

    /// Validates and saves a pre-built `SongTemplate` as a personal template,
    /// under the same rules.
    [[nodiscard]] PersonalTemplateOperationResult saveTemplate(SongTemplate tmpl,
                                                               bool confirmReplace = false) {
        return library_.save(PersonalTemplateEntry{.tmpl = std::move(tmpl), .warnings = {}},
                             confirmReplace);
    }

    /// Replaces an existing personal template `id` with an extraction from
    /// `source`, keeping its name and, when `description` is empty, its
    /// description. Requires `confirmReplace`.
    [[nodiscard]] PersonalTemplateOperationResult
    replaceFromSong(std::string_view id, const Song& source,
                    const SongTemplateOptions& options = {},
                    const TemplateViewHints& viewHints = {}, std::string_view description = {},
                    bool confirmReplace = false);

    /// Replaces an existing personal template `id` with `tmpl` (keeping `id`,
    /// and the existing name when `tmpl.name` is empty). Requires
    /// `confirmReplace`.
    [[nodiscard]] PersonalTemplateOperationResult
    replaceTemplate(std::string_view id, SongTemplate tmpl, bool confirmReplace = false);

    /// Creates an editable personal copy of a built-in or personal template.
    /// When `newName` is empty, picks "<name> (Copy)" or "<name> (Copy N)",
    /// with `copyWord` for "Copy".
    [[nodiscard]] PersonalTemplateOperationResult duplicate(std::string_view sourceId,
                                                            std::string_view newName = {},
                                                            std::string_view copyWord = "Copy") {
        return library_.duplicate(sourceId, newName, copyWord);
    }

    /// Renames a personal template; rejects built-in templates, empty names,
    /// and colliding names.
    [[nodiscard]] PersonalTemplateOperationResult rename(std::string_view id,
                                                         std::string_view newName) {
        return library_.rename(id, newName);
    }

    /// Deletes a personal template; rejects built-in templates.
    [[nodiscard]] PersonalTemplateOperationResult remove(std::string_view id) {
        return library_.remove(id);
    }

    /// Adds a template read from a file; says why it was not added.
    [[nodiscard]] std::optional<std::string> addLoadedEntry(SongTemplate tmpl,
                                                            std::vector<Loss> warnings = {}) {
        return library_.addLoaded(
            PersonalTemplateEntry{.tmpl = std::move(tmpl), .warnings = std::move(warnings)});
    }

    /// Clears all in-memory personal templates (e.g. before reloading from disk).
    void clear() noexcept { library_.clear(); }

private:
    PersonalLibrary<PersonalTemplateTraits> library_{};
};

} // namespace ghostnote::core
