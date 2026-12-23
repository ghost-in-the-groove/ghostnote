// SPDX-License-Identifier: AGPL-3.0-or-later
// What the window keeps of a song beside it, for as long as the song is open,
// never in the song or its file: of its effects, the preset chosen into each
// and the other setting of A/B (ADR-0413, section 6); of its mixing console,
// the effect copied, the solos cleared and the inserts that stood off when a
// chain was switched off as a whole. It goes with its document, so showing
// another song and coming back finds it as it was.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <QObject>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ghostnote::app {

class ScoreDocument;

/// What an editor of effects keeps of one of them.
struct KeptEffect {
    core::EffectKind kind = core::EffectKind::Utility;
    QString preset;     // the preset chosen last into it
    QString presetFile; // the player's file it came from; empty for Ghostnote's
    std::vector<double> presetValues;
    std::vector<std::string> presetTags;
    bool onB = false;
    std::vector<double> other; // the setting not shown; empty until the first switch
};

class SongMemory : public QObject {
    Q_OBJECT

public:
    /// The memory of the song `document` shows: made when first asked for, and
    /// emptied once another song took its place.
    [[nodiscard]] static SongMemory& of(ScoreDocument& document);

    /// By the effect's place and identifier. Shared with the undo steps that
    /// move a setting with them.
    std::unordered_map<std::string, std::shared_ptr<KeptEffect>> effects;
    /// By the console's channel: the inserts that were off before its chain
    /// was switched off.
    std::map<int, std::vector<core::EffectId>> offInserts;
    std::optional<core::Effect> copiedEffect;
    std::vector<std::size_t> recalledSolos;
    std::size_t recalledTracks = 0; ///< how many tracks there were then

private:
    using QObject::QObject;

    std::uint64_t song_ = 0; // ScoreDocument::documentNumber() it was kept for
};

} // namespace ghostnote::app
