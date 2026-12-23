// SPDX-License-Identifier: AGPL-3.0-or-later
// What the window keeps of a song beside it, for as long as the song is open,
// never in the song or its file: of its effects, the preset chosen into each
// and the other setting of A/B (ADR-0413, section 6); of its mixing console,
// the effect copied, the solos cleared and the inserts that stood off when a
// chain was switched off as a whole. It goes with its document, so showing
// another song and coming back finds it as it was. What it keeps of a track
// goes by a number of the track's own, not by its place in the song, so that
// it stays the track's when tracks before it come and go.
#pragma once

#include <ghostnote/core/document.hpp>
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
    /// Follows an edit, an undo or a redo of the song that moved its tracks as
    /// `tracks` says (ADR-0400), once the document shows its new state: undone,
    /// a track removed has its number again. `oldest` is the first state undo
    /// can return to. A song nothing was kept of is left without a memory.
    static void follow(ScoreDocument& document, const core::IndexMove& tracks,
                       std::uint64_t oldest);

    /// The number of the track at `track` for as long as the song is open,
    /// from 1 and never another track's; 0 past the last one.
    [[nodiscard]] std::uint64_t trackNumber(std::size_t track) const noexcept;
    /// Where the track with that number is now; none once it was removed.
    [[nodiscard]] std::optional<std::size_t> trackNumbered(std::uint64_t number) const noexcept;

    /// By the effect's place, its track's by number, and identifier. Shared
    /// with the undo steps that move a setting with them.
    std::unordered_map<std::string, std::shared_ptr<KeptEffect>> effects;
    /// By the console's channel, a track's by number and a bus's by its
    /// negative one: the inserts that were off before its chain was switched
    /// off.
    std::map<std::int64_t, std::vector<core::EffectId>> offInserts;
    std::optional<core::Effect> copiedEffect;
    std::vector<std::uint64_t> recalledSolos; ///< by track number

private:
    /// The tracks' numbers in one state of the song.
    struct State {
        std::uint64_t revision = 0;
        std::vector<std::uint64_t> tracks;
    };

    using QObject::QObject;

    void open(const ScoreDocument& document);
    void numberNew(std::size_t from, std::size_t count);
    void keepState();

    std::uint64_t song_ = 0;     // ScoreDocument::documentNumber() it was kept for
    std::uint64_t revision_ = 0; // the state of the song `tracks_` is of
    std::vector<std::uint64_t> tracks_;
    std::uint64_t lastNumber_ = 0;
    // The states on both sides of each edit that moved tracks, which undo and
    // redo return to.
    std::vector<State> states_;
};

} // namespace ghostnote::app
