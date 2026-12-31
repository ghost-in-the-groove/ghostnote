// SPDX-License-Identifier: AGPL-3.0-or-later
// The SoundFont that comes with Ghostnote's packages and the one the app starts
// with (ADR-0069), and the guitar SFZ instrument that comes with them
// (ADR-0072).
#pragma once

#include <QString>

#include <optional>

namespace ghostnote::app {

/// The SoundFont that comes with Ghostnote: the first SF2 or SF3 file, by name, in
/// the soundfonts folder of the install tree around `appDir`, the folder of
/// the executable. That folder is share/ghostnote/soundfonts next to bin on
/// Windows and Linux, Resources/soundfonts in the macOS bundle. Empty when
/// this build has none.
[[nodiscard]] QString includedSoundFont(const QString& appDir);

/// The guitar SFZ instrument that comes with Ghostnote: the first SFZ file, by
/// name, in the first folder by name under the sfz folder of the install tree
/// around `appDir`, where each instrument keeps its samples in a folder of its
/// own. That folder is share/ghostnote/sfz next to bin on Windows and Linux,
/// Resources/sfz in the macOS bundle. Empty when this build has none.
[[nodiscard]] QString includedGuitarSfz(const QString& appDir);

/// The SoundFont the app starts with, from the one `saved` the last time (none
/// when the user never chose a sound, empty when they chose the built-in
/// synthesizer): the saved one while its file is there, or else the included
/// one. Empty for the built-in synthesizer.
[[nodiscard]] QString startingSoundFont(const std::optional<QString>& saved,
                                        const QString& included);

/// The folder of the captures that come with the app (ADR-0521), or empty:
/// captures beside the executable, or beside the bundle in a macOS build tree.
[[nodiscard]] QString includedCaptures(const QString& appDir);

} // namespace ghostnote::app
