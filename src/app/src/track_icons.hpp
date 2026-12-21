// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QStringList>

namespace ghostnote::core {
class Track;
}

namespace ghostnote::app {

/// The automatic key identifies the instrument. A compatible user choice
/// replaces it everywhere the track appears (ADR-0474).
[[nodiscard]] QString automaticIcon(const core::Track& track);
[[nodiscard]] QString trackIcon(const core::Track& track, const QString& automatic);
[[nodiscard]] const QStringList& iconAlternatives(const QString& instrument);
[[nodiscard]] bool isInstrumentIcon(const QString& key);
[[nodiscard]] QString instrumentPath(const QString& key);

} // namespace ghostnote::app
