// SPDX-License-Identifier: AGPL-3.0-or-later
// Built-in reusable song templates catalogue and instantiation (Milestone 9D,
// IT-11).
#pragma once

#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song_template.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Named section slice reported in a template's structure preview.
struct BuiltInTemplateSection {
    std::string name{};
    std::size_t startMeasure = 0;
    std::size_t measureCount = 0;

    friend bool operator==(const BuiltInTemplateSection&, const BuiltInTemplateSection&) = default;
};

/// Preview metadata extracted from a built-in (or extracted) song template:
/// ensemble, track count, measure count, key, time, tempo and sections.
struct BuiltInTemplateSummary {
    std::string id{};
    std::string name{};
    std::string description{};
    std::vector<std::string> trackNames{};
    std::size_t trackCount = 0;
    std::size_t measureCount = 0;
    std::string timeSignature{};
    KeySignature keySignature{};
    int tempoBpm = 120;
    std::vector<BuiltInTemplateSection> sections{};
    bool builtIn = true;
    SongTemplateOptions included{};
    TemplateViewHints viewHints{};
    std::vector<std::string> missingSounds{};

    friend bool operator==(const BuiltInTemplateSummary&, const BuiltInTemplateSummary&) = default;
};

/// Ordered identifiers of every shipped song template.
[[nodiscard]] std::span<const std::string_view> builtInSongTemplateIds() noexcept;

/// True when `id` names one of the shipped built-in templates.
[[nodiscard]] bool isBuiltInSongTemplateId(std::string_view id) noexcept;

/// Returns a validated built-in template matching `id` (or std::nullopt).
[[nodiscard]] std::optional<SongTemplate> builtInSongTemplate(std::string_view id);

/// Summarises a template's ensemble, score setup and section measure counts.
[[nodiscard]] BuiltInTemplateSummary summarizeSongTemplate(const SongTemplate& tmpl);

/// Returns preview summaries for every built-in template in display order.
[[nodiscard]] std::vector<BuiltInTemplateSummary> builtInSongTemplateSummaries();

/// Creates a fresh independent Song from built-in template `id`, with no
/// source path or document identity attached.
[[nodiscard]] std::optional<Song> createSongFromBuiltInTemplate(std::string_view id);

} // namespace ghostnote::core
