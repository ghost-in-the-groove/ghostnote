// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/core/entry.hpp>

namespace ghostnote::core {

/// Dynamics inferred from attacks in the selected voice. A mark exists
/// only where this beat changes the preceding level.
struct VoiceDynamic {
    Dynamic current = Dynamic::MF;
    Dynamic previous = Dynamic::MF;
    bool change = false;
};

[[nodiscard]] VoiceDynamic voiceDynamicAt(const Song& song, const Caret& caret);
[[nodiscard]] Entry setVoiceDynamic(const Song& song, const Caret& caret, Dynamic dynamic);

} // namespace ghostnote::core
