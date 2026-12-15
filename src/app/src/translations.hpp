// SPDX-License-Identifier: AGPL-3.0-or-later
// Interface translations for core undo step names and tuning presets: kept in
// one table so ScoreDocument, TunerController and tests share the same text.
#pragma once

#include "score_common.hpp"
#include <QString>

#include <span>
#include <string_view>

namespace ghostnote::app {

/// Every undo step name translation keyed by the core command or app edit name.
[[nodiscard]] std::span<const Translation> editNameTranslations() noexcept;

/// Whether `name` has an explicit translation entry in editNameTranslations().
[[nodiscard]] bool hasEditNameTranslation(std::string_view name) noexcept;

/// Localized undo/redo label for `name` (falling back to `name` if unlisted).
[[nodiscard]] QString translateEditName(std::string_view name);

/// Every built-in tuning preset translation keyed by Tuning::presetNames().
[[nodiscard]] std::span<const Translation> tuningPresetTranslations() noexcept;

/// Whether `preset` has an explicit translation entry in tuningPresetTranslations().
[[nodiscard]] bool hasTuningPresetTranslation(std::string_view preset) noexcept;

/// Localized label for tuning preset `preset` (falling back to `preset` if unlisted).
[[nodiscard]] QString translateTuningPreset(std::string_view preset);

} // namespace ghostnote::app
