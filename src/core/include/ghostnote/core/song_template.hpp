// SPDX-License-Identifier: AGPL-3.0-or-later
// Reusable song templates: separation of musical setup from document identity
// (Milestone 9D, IT-10, ADR-0439).
#pragma once

#include <ghostnote/core/song.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::core {

/// Current schema version for serialized song templates (ADR-0439).
inline constexpr int kSongTemplateVersion = 1;

/// Which parts of a source song are carried into a reusable SongTemplate.
/// Document identity (title, credits, source path, undo history, and linked
/// recordings) is always excluded.
struct SongTemplateOptions {
    bool includeEnsemble = true;
    bool includeScoreSetup = true;
    bool includeStructure = true;
    bool includeSound = false;
    bool includeMusic = false;

    friend constexpr bool operator==(const SongTemplateOptions&,
                                     const SongTemplateOptions&) noexcept = default;
};

/// Layout presentation mode hint stored separately from score content.
enum class TemplateViewMode : std::uint8_t {
    Page,
    Continuous,
};

/// Scrolling/reading orientation hint stored separately from score content.
enum class TemplateReadingDirection : std::uint8_t {
    Vertical,
    Horizontal,
};

/// View hints carried by a template without mutating the score's notation or
/// layout settings.
struct TemplateViewHints {
    TemplateViewMode viewMode = TemplateViewMode::Page;
    TemplateReadingDirection readingDirection = TemplateReadingDirection::Vertical;
    bool showNotation = true;
    bool showTablature = true;

    friend constexpr bool operator==(const TemplateViewHints&,
                                     const TemplateViewHints&) noexcept = default;
};

/// Versioned song template wrapping a sanitized `core::Song` together with its
/// inclusion flags and presentation hints.
struct SongTemplate {
    int formatVersion = kSongTemplateVersion;
    std::string id;
    std::string name;
    std::string description;
    SongTemplateOptions included{};
    TemplateViewHints viewHints{};
    Song song;
    std::vector<std::string> missingSounds{};

    friend bool operator==(const SongTemplate&, const SongTemplate&) = default;
};

/// Extracts a standalone SongTemplate from `source` according to `options`,
/// excluding document identity, resolving dangling automation/repeats/loops when
/// structure or music are omitted, and stripping the player's own block files.
[[nodiscard]] SongTemplate extractSongTemplate(const Song& source,
                                               const SongTemplateOptions& options = {},
                                               const TemplateViewHints& viewHints = {},
                                               std::string name = {}, std::string description = {});

/// Instantiates a fresh independent Song from `tmpl` with document identity
/// cleared (empty credits and no attached recording).
[[nodiscard]] Song instantiateSongTemplate(const SongTemplate& tmpl);

/// Validates schema version, excluded document identity, absence of the player's
/// own block files or recordings, and `core::malformation(tmpl.song)`.
[[nodiscard]] std::optional<std::string> validateSongTemplate(const SongTemplate& tmpl);

} // namespace ghostnote::core
