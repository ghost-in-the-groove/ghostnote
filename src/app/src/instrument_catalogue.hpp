// SPDX-License-Identifier: AGPL-3.0-or-later
// The read-only instrument catalogue for the app: core's presets grouped by
// family with localised names, searchable aliases and real staff, string and
// sound defaults. User favourites and recent choices live separately in
// InstrumentChoices.
#pragma once

#include <ghostnote/core/instrument.hpp>

#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariantList>
#include <QVariantMap>

#include <string_view>

namespace ghostnote::app {

/// Localised display label for a catalogue family.
[[nodiscard]] QString instrumentFamilyLabel(core::InstrumentFamily family);

/// Localised display name for a preset id; falls back to core's English name
/// (or the id itself when unknown).
[[nodiscard]] QString instrumentPresetName(std::string_view id);

/// Searchable aliases for a preset id (localised aliases plus canonical English
/// aliases from core, deduplicated).
[[nodiscard]] QStringList instrumentPresetAliases(std::string_view id);

/// One catalogue preset as a QVariantMap:
/// `id`, `name`, `family`, `familyName`, `group`, `kind`, `icon`,
/// `midiProgram`, `soundName`, `writtenOffset`, `staffCount`, `clefs`,
/// `fretted`, `stringCount`, `tuningPreset`, `tuningFamily`, `tuningNotes`,
/// `defaultView`, `aliases`, `keywords`.
[[nodiscard]] QVariantMap instrumentCatalogueEntry(const core::InstrumentPreset& preset);

/// Looks up one catalogue preset by its stable id; empty map when unknown.
[[nodiscard]] QVariantMap instrumentCataloguePreset(QStringView id);

/// Every catalogue preset in family order.
[[nodiscard]] QVariantList instrumentCataloguePresets();

/// The nine catalogue families in display order:
/// `[{id, name, presets: [entry, ...]}]`. Every supported preset appears
/// exactly once in its family.
[[nodiscard]] QVariantList instrumentCatalogueFamilies();

/// Presets matching `query` (accent- and case-insensitive across name, aliases,
/// id, family, sound and tuning), optionally restricted to `familyId`.
[[nodiscard]] QVariantList searchInstrumentCatalogue(const QString& query,
                                                     const QString& familyId = {});

} // namespace ghostnote::app
