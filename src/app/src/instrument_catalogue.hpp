// SPDX-License-Identifier: AGPL-3.0-or-later
// The read-only instrument catalogue for the app: core's presets grouped by
// family with localised names, searchable aliases and real staff, string and
// sound defaults. User favourites and recent choices live separately in
// InstrumentChoices.
#pragma once

#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/tuning.hpp>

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

/// The preset's name cut short, as a score writes it from the second system on.
[[nodiscard]] QString instrumentPresetShortName(std::string_view id);

/// The key of the drawing a preset is shown with (track_icons.hpp).
[[nodiscard]] QString instrumentPresetIcon(const core::InstrumentPreset& preset);

/// Whether a preset is a bare General MIDI sound, one of core::soundPresets().
[[nodiscard]] bool isSound(const core::InstrumentPreset& preset);

/// What the tuning with that id is called beside the others of its instrument:
/// "Drop D", not "Guitar, drop D".
[[nodiscard]] QString tuningName(std::string_view id);

/// The id of the preset whose strings sound as those of `tuning`, however they
/// are spelt (D♯ or E♭), else empty (ADR-0046).
[[nodiscard]] QString tuningId(const core::Tuning& tuning);

/// The names of the open strings from the lowest, without octaves: "E♭ A♭ D♭ G♭ B♭ E♭".
[[nodiscard]] QString openStrings(const core::Tuning& tuning);

/// Searchable aliases for a preset id (localised aliases plus canonical English
/// aliases from core, deduplicated).
[[nodiscard]] QStringList instrumentPresetAliases(std::string_view id);

/// One catalogue preset as a QVariantMap: `id`, `name`, `family` ("midi" for a
/// bare sound), `group` (what that family is called; a sound's General MIDI
/// one), `icon`, and for a row found by a tuning's name `tuning` and `detail`.
[[nodiscard]] QVariantMap instrumentCatalogueEntry(const core::InstrumentPreset& preset);

/// Looks up one catalogue preset by its stable id; empty map when unknown.
[[nodiscard]] QVariantMap instrumentCataloguePreset(QStringView id);

/// The nine families in display order: `[{id, name, icon}]`, the icon being
/// the key of a drawing.
[[nodiscard]] QVariantList instrumentCatalogueFamilies();

/// The instruments of a family in display order, as entries; those of "midi"
/// are the 128 General MIDI sounds, in program order. Empty for an unknown one.
[[nodiscard]] QVariantList instrumentCatalogueFamily(const QString& id);

/// What `query` names, the best first and at most 24: instruments by any of
/// their names, in the language shown, English and Spanish; the instrument in a
/// tuning called so ("drop d", "guitar dadgad"); and the General MIDI sounds no
/// instrument has. Accents, case and small words do not count; a slip in a word
/// does only when nothing else is found.
[[nodiscard]] QVariantList searchInstrumentCatalogue(const QString& query);

} // namespace ghostnote::app
