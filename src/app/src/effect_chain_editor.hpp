// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects (ADR-0340) as the lower panel shows and edits it
// (ADR-0413): the caret's track's, the reverb bus's, the delay bus's or the
// master's, one row an effect, in the order the sound goes through them.
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "effect_editor.hpp"
#include "score_document.hpp"
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::app {

/// One chain of effects of a document's song, read and edited (ADR-0413): the
/// strip of the lower panel's Effects tab and the commands of Track ▸ Effects.
///
/// It is a list of the chain's effects whose rows change one by one, so that
/// the card of an effect stays while another is edited. Every edit is one of
/// core's edits of a chain (ADR-0340), one undo step through the document,
/// which hands the edited song to playback (`Player::updateEffects()`). An
/// edit the song refuses (a chain of 16, ADR-0340) says why through the
/// document's editFailed(). Without a document or a song it is empty and its
/// edits do nothing. What the frame reads and writes of an effect (the open
/// view, the knobs, the macros) is the base's (EffectEditor, ADR-0441).
class EffectChainEditor : public EffectEditor {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// Which chain it shows: "track" (the caret's track's), "reverb",
    /// "delay" or "master".
    Q_PROPERTY(QString chain READ chain WRITE setChain NOTIFY chainChanged)
    /// The track whose chain it shows; -1 for a bus's, or without a song.
    // A console channel can be edited without changing the displayed score.
    Q_PROPERTY(int pinnedTrack READ pinnedTrack WRITE setPinnedTrack NOTIFY pinnedTrackChanged)
    Q_PROPERTY(int track READ track NOTIFY placeChanged)
    /// Whether it shows a chain: a song is open.
    Q_PROPERTY(bool ready READ ready NOTIFY placeChanged)
    /// Whether the chain holds as many effects as one may.
    Q_PROPERTY(bool full READ full NOTIFY countChanged)
    /// The most effects a chain holds (core::kMaxEffects).
    Q_PROPERTY(int most READ most CONSTANT)
    /// The kinds an effect can be, as the Add menu lists them: each a map of
    /// `kind` (its name in the native format), `name` (as the window writes
    /// it), the `group` it is listed under, `about` (what it does) and `words`
    /// it is found by besides.
    Q_PROPERTY(QVariantList kinds READ kinds CONSTANT)
    /// What plays through the chain, as startingPoints() names it, empty for
    /// no chain: when it changes, what an empty chain offers does too.
    Q_PROPERTY(QString family READ family NOTIFY familyChanged)
    /// The view kept from one run to the next: "<chain>:<identifier>" of the
    /// open effect ("track:3"), or empty for none. Setting it shows that
    /// chain and opens that effect.
    Q_PROPERTY(QString view READ view WRITE setView NOTIFY viewChanged)

public:
    explicit EffectChainEditor(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const noexcept { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] QString chain() const { return chain_; }
    [[nodiscard]] int pinnedTrack() const noexcept { return pinnedTrack_; }
    void setPinnedTrack(int track);
    void setChain(const QString& chain);
    [[nodiscard]] int track() const noexcept;
    [[nodiscard]] bool ready() const noexcept { return place_.has_value(); }
    [[nodiscard]] bool full() const noexcept {
        return static_cast<std::size_t>(count()) >= core::kMaxEffects;
    }
    [[nodiscard]] static int most() noexcept { return static_cast<int>(core::kMaxEffects); }
    [[nodiscard]] static QVariantList kinds();
    [[nodiscard]] QString family() const { return family_; }

    /// Puts an effect of `kind` (its name in the native format), every
    /// parameter at its default, before effect `at`, or at the end for -1:
    /// "Add effect". It becomes the current one. Returns whether it was added.
    Q_INVOKABLE bool add(const QString& kind, int at = -1);
    /// Takes effect `index` out: "Remove effect". The current effect stays
    /// current; when it was the one taken out, the one after it is.
    Q_INVOKABLE void remove(int index);
    /// Moves effect `from` to be effect `to`, the others keeping their order:
    /// "Move effect". The current effect stays current wherever it goes.
    Q_INVOKABLE void move(int from, int to);

    [[nodiscard]] QString view() const;
    void setView(const QString& view);

    /// Runs `make` on the open effect as one undo step; an edit the song
    /// refuses is told through the document. Returns whether the song
    /// changed.
    bool editOpen(const OpenEdit& make) override;

    // ---- Chain presets (ADR-0413, section 7; ADR-0457) -----------------------------
    /// The presets of whole chains that `search` finds, as presetList() gives
    /// an effect's, each with `fits` too: it holds effects of the chain's
    /// kinds in its order, so that it is heard before it is chosen.
    Q_INVOKABLE QVariantList chainPresetList(const QString& search = {});
    /// What an empty chain offers to start from: the `family` of what plays
    /// ("guitar", "bass", "drums", "voice", "master", "bus" or "other"), the
    /// usable `chains` made for it as chainPresetList() gives them, the
    /// player's first, each with its `effects`, and the `kinds` most used on
    /// it, as kinds() gives them, each with a `sample`: what an EffectShape
    /// draws.
    Q_INVOKABLE QVariantMap startingPoints();
    /// Moving through the list: when chain preset `row` fits the chain,
    /// playback hears each effect at its values at once, without an undo
    /// step. Returns false, handing nothing over, when it does not fit: it is
    /// heard once chosen.
    Q_INVOKABLE bool previewChainPreset(int row);
    /// The list left without choosing: playback hears the song's values again.
    Q_INVOKABLE void endChainPresetPreview();
    /// The chain replaced by chain preset `row`'s effects: one "Apply chain
    /// preset". Returns whether the song changed.
    Q_INVOKABLE bool chooseChainPreset(int row);
    /// Whether the player has a chain preset called `name`: saving under it
    /// writes over that one, which the window asks about first.
    Q_INVOKABLE bool hasChainPreset(const QString& name);
    /// Writes the chain shown as the player's preset called `name`, with
    /// `tags` separated by commas, over the one of that name when there is one.
    Q_INVOKABLE bool saveChainPresetAs(const QString& name, const QString& tags);
    /// Deletes the player's chain preset `row` of the last list.
    Q_INVOKABLE bool removeChainPreset(int row);

signals:
    void documentChanged();
    void chainChanged();
    void pinnedTrackChanged();
    void placeChanged();
    void familyChanged();

public:
    /// Presets are offered for a chain's effects (ADR-0457).
    [[nodiscard]] bool presetsOffered() const override { return true; }
    /// A chain's effects have the player's own defaults for a kind too
    /// (ADR-0457): a new effect of it starts from them, a reset goes back to them.
    [[nodiscard]] bool defaultsOffered() const override { return true; }

protected:
    [[nodiscard]] const core::Effect* effectWithId(core::EffectId id) const override;
    bool writeValue(core::EffectId id, std::size_t parameter, double value) override;
    bool writeBypass(core::EffectId id, bool bypassed) override;
    bool writeReset(core::EffectId id, std::span<const std::size_t> places,
                    std::span<const double> to) override;
    bool writeMacro(core::EffectId id, std::size_t macro, double position) override;
    bool hearValue(core::EffectId id, std::size_t parameter, double value) override;
    void hearPart(core::EffectId id, std::optional<std::size_t> part) override;
    [[nodiscard]] core::ValueReading valueReading() const override;
    bool writeValues(core::EffectId id, std::span<const core::ParameterValue> values,
                     std::string_view name) override;
    [[nodiscard]] QString presetPlace() const override;

private:
    /// Reads the chain again and tells the views what changed, row by row,
    /// an effect moved as a row moved.
    void sync();
    /// The chain the editor shows, in the song being edited: none without one.
    [[nodiscard]] std::optional<core::ChainPlace> placeNow() const;
    /// The chain shown, as the song now holds it.
    [[nodiscard]] const std::vector<core::Effect>* effects() const;
    /// Runs `make`, a core edit of the chain shown, as one undo step; an edit
    /// the song refuses is told through the document. Returns whether the
    /// song changed.
    template <typename Make>
    bool edit(Make make);

    /// Another song is to show: the open view, the pinned track, A/B and the presets chosen
    /// are forgotten.
    void forgetSong();

    QPointer<ScoreDocument> document_;
    std::vector<EffectPresetStore::Entry> chainList_;
    // The effects a chain preset handed over, by identifier, and which values.
    std::vector<std::pair<core::EffectId, std::vector<bool>>> chainHeard_;
    int pinnedTrack_ = -1;
    std::uint64_t pinnedNumber_ = 0; // the number of the track pinned (trackNumbers())
    QString chain_ = QStringLiteral("track");
    std::optional<core::ChainPlace> place_;
    QString family_;
    std::uint64_t placeNumber_ = 0; // the number of the track of the place shown, 0 for a bus
    bool givenUp_ = false;          // what waits is of a track that went: edit() takes nothing
};

} // namespace ghostnote::app
