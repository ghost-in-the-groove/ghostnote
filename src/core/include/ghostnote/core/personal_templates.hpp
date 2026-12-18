// SPDX-License-Identifier: AGPL-3.0-or-later
// Personal song template library and management beside read-only built-ins
// (Milestone 9D, IT-12, ADR-0439).
#pragma once

#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song_template.hpp>
#include <ghostnote/core/song_templates.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Error codes returned by PersonalTemplateLibrary mutations.
enum class PersonalTemplateError : std::uint8_t {
    None,
    EmptyName,
    DuplicateName,
    BuiltInReadOnly,
    NotFound,
    InvalidTemplate,
    ConfirmationRequired,
};

template <>
struct EnumNames<PersonalTemplateError> {
    static constexpr std::array<std::string_view, 7> kNames{{
        "none",
        "empty-name",
        "duplicate-name",
        "built-in-read-only",
        "not-found",
        "invalid-template",
        "confirmation-required",
    }};
};
static_assert(namesEnd(PersonalTemplateError::ConfirmationRequired));

/// A saved personal song template together with any non-fatal warnings
/// surfaced on extraction or load (such as omitted/missing optional sounds).
struct PersonalTemplateEntry {
    SongTemplate tmpl{};
    std::vector<std::string> warnings{};

    friend bool operator==(const PersonalTemplateEntry&, const PersonalTemplateEntry&) = default;
};

/// Result of saving, replacing, duplicating, renaming or removing a personal
/// song template.
struct PersonalTemplateOperationResult {
    bool ok = false;
    PersonalTemplateError error = PersonalTemplateError::None;
    std::string message{};
    std::optional<SongTemplate> tmpl{};
    std::optional<std::string> conflictingId{};
    std::vector<std::string> warnings{};
};

/// Manages editable personal song templates separately from read-only built-in
/// templates. Instantiating a template always produces an independent Song copy.
class PersonalTemplateLibrary {
public:
    /// Returns saved personal templates in display order.
    [[nodiscard]] std::span<const PersonalTemplateEntry> personalTemplates() const noexcept {
        return personal_;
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

    /// Finds a personal template entry by trimmed case-insensitive name or id.
    [[nodiscard]] std::optional<PersonalTemplateEntry>
    findPersonalByName(std::string_view name) const;

    /// Instantiates a fresh independent Song copy from a built-in or personal
    /// template matching `id`.
    [[nodiscard]] std::optional<Song> instantiate(std::string_view id) const;

    /// Extracts and saves a personal template from `source` using IT-10
    /// `options` and `viewHints`. Never mutates `source`. Rejects empty or
    /// built-in names; when an editable template with the same name exists,
    /// fails with ConfirmationRequired unless `confirmReplace` is true.
    [[nodiscard]] PersonalTemplateOperationResult
    saveFromSong(const Song& source, std::string_view name, const SongTemplateOptions& options = {},
                 const TemplateViewHints& viewHints = {}, std::string_view description = {},
                 bool confirmReplace = false);

    /// Validates and saves a pre-built `SongTemplate` as a personal template.
    /// Rejects built-in identifiers/names and invalid templates; requires
    /// `confirmReplace` when overwriting a personal template with the same name.
    [[nodiscard]] PersonalTemplateOperationResult saveTemplate(SongTemplate tmpl,
                                                               bool confirmReplace = false);

    /// Replaces an existing personal template `id` with an extraction from
    /// `source`. Rejects built-in templates and missing ids; requires
    /// `confirmReplace` to overwrite.
    [[nodiscard]] PersonalTemplateOperationResult
    replaceFromSong(std::string_view id, const Song& source,
                    const SongTemplateOptions& options = {},
                    const TemplateViewHints& viewHints = {}, std::string_view description = {},
                    bool confirmReplace = false);

    /// Replaces an existing personal template `id` with `tmpl` (preserving `id`
    /// and existing name when `tmpl.name` is empty). Requires `confirmReplace`.
    [[nodiscard]] PersonalTemplateOperationResult
    replaceTemplate(std::string_view id, SongTemplate tmpl, bool confirmReplace = false);

    /// Creates an editable personal copy of a built-in or personal template.
    /// When `newName` is empty, picks "<name> (Copy)" or "<name> (Copy N)".
    [[nodiscard]] PersonalTemplateOperationResult duplicate(std::string_view sourceId,
                                                            std::string_view newName = {});

    /// Renames a personal template; rejects built-in templates, empty names,
    /// and colliding names.
    [[nodiscard]] PersonalTemplateOperationResult rename(std::string_view id,
                                                         std::string_view newName);

    /// Deletes a personal template; rejects built-in templates.
    [[nodiscard]] PersonalTemplateOperationResult remove(std::string_view id);

    /// Adds a validated personal template loaded from storage. Returns false
    /// and skips if invalid, built-in-colliding, or duplicate.
    bool addLoadedEntry(SongTemplate tmpl, std::vector<std::string> warnings = {});

    /// Clears all in-memory personal templates (e.g. before reloading from disk).
    void clear() noexcept { personal_.clear(); }

private:
    std::string makeUniqueId(std::string_view name) const;
    std::string makeCopyName(std::string_view baseName) const;

    std::vector<PersonalTemplateEntry> personal_{};
};

} // namespace ghostnote::core
