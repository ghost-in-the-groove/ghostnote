// SPDX-License-Identifier: AGPL-3.0-or-later
// The General MIDI sounds as the interface names them (ADR-0206): the 128
// programs a track can play with and their 16 families, translated.
#pragma once

#include <ghostnote/core/instrument.hpp>

#include <QString>
#include <QVariantList>

namespace ghostnote::app {

/// The name of General MIDI program `program` (from 0), translated; empty
/// outside 0 to 127.
[[nodiscard]] QString soundName(int program);

/// The name of the family of `program`, eight programs each, translated;
/// empty outside 0 to 127.
[[nodiscard]] QString soundFamily(int program);

/// Every sound by family, for the menus: [{name, programs: [{program,
/// name}]}], 16 families of 8 in General MIDI's order.
[[nodiscard]] QVariantList generalMidiSounds();

/// Icon key (matched by Icons.instrument() in QML) for an instrument kind,
/// General MIDI program, clef and string count.
[[nodiscard]] QString instrumentIcon(core::InstrumentKind kind, int program,
                                     core::Clef clef = core::Clef::Treble, int stringCount = 0);

/// Every instrument icon available in the UI icon library: [{id, name}].
[[nodiscard]] QVariantList instrumentIconChoices();

} // namespace ghostnote::app
