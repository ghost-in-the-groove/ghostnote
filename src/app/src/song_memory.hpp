// SPDX-License-Identifier: AGPL-3.0-or-later
// What the window keeps of a song beside it, for as long as the song is open,
// never in the song or its file: of its effects, the preset chosen into each
// and the other setting of A/B (ADR-0413, section 6); of its mixing console,
// the effect copied, the solos cleared, the inserts that stood off when a
// chain was switched off as a whole and how the console was left showing it. It goes with its
// document, so showing another song and coming back finds it as it was. What it keeps of a track
// goes by the track's number (ScoreDocument::trackNumbers()), not by its place
// in the song, so that it stays the track's when tracks before it come and go.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <QObject>
#include <QString>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ghostnote::app {

class ScoreDocument;

/// One of the two settings A/B compares: an effect's values and, of a rig's
/// block, where the macros that move it stand, by slot, and an amp's circuit.
struct EffectSetting {
    std::vector<double> values;
    std::vector<std::pair<int, double>> macros;
    std::optional<std::size_t> circuit;
};

/// What an editor of effects keeps of one of them.
struct KeptEffect {
    core::EffectKind kind = core::EffectKind::Utility;
    QString preset;     // the preset chosen last into it
    QString presetFile; // the player's file it came from; empty for Ghostnote's
    std::vector<double> presetValues;
    std::vector<std::string> presetTags;
    bool onB = false;
    EffectSetting other; // the setting not shown; no values until the first switch
};

/// How the mixing console was left showing a song: its tracks by number.
struct KeptConsole {
    bool automating = false;
    int mode = 0;
    std::int64_t channel = 0;           // whose chain it showed, a bus by its negative number
    std::vector<std::uint64_t> order{}; // empty as in the score
    std::vector<std::uint64_t> hidden{};
    std::vector<std::uint64_t> linked{};
    std::vector<std::uint64_t> sides{};         // those with their side rack open
    std::map<std::uint64_t, int> sideEffects{}; // the effect shown in each rack
};

class SongMemory : public QObject {
    Q_OBJECT

public:
    /// The memory of the song `document` shows: made when first asked for, and
    /// emptied once another song took its place.
    [[nodiscard]] static SongMemory& of(ScoreDocument& document);

    /// By the effect's place, its track's by number, and identifier. Shared
    /// with the undo steps that move a setting with them.
    std::unordered_map<std::string, std::shared_ptr<KeptEffect>> effects;
    /// By the console's channel, a track's by number and a bus's by its
    /// negative one: the inserts that were off before its chain was switched
    /// off.
    std::map<std::int64_t, std::vector<core::EffectId>> offInserts;
    std::optional<core::Effect> copiedEffect;
    std::vector<std::uint64_t> recalledSolos; ///< by track number
    std::optional<KeptConsole> console;       ///< none until something was changed in it

private:
    using QObject::QObject;

    std::uint64_t song_ = 0; // ScoreDocument::documentNumber() it was kept for
};

} // namespace ghostnote::app
