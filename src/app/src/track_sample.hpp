// SPDX-License-Identifier: AGPL-3.0-or-later
// A track that is not in the song yet, seen and heard on a measure of its own
// (ADR-0485).
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "phrase.hpp"
#include "score_painter.hpp"
#include "track_draft.hpp"
#include <QColor>
#include <QElapsedTimer>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QVariantList>
#include <QtQmlIntegration>

#include <optional>

class QPainter;

namespace ghostnote::app {

/// A measure of 4/4 that suits `track`: an arpeggio on a guitar, a riff on a
/// distorted one, a groove on a drum kit, a melody with its accompaniment on two
/// staves. It is played on the track's own strings, tuning and capo, in the key
/// whose written notes have no sharps or flats.
[[nodiscard]] core::Song trackSampleSong(const core::Track& track);

/// trackSampleSong() to be heard.
[[nodiscard]] Phrase trackPhrase(const core::Track& track);

/// One stroke of the drums of `track` as it plays it.
[[nodiscard]] Phrase drumPhrase(const core::Track& track, core::Note stroke);

/// One note as `track` plays it: MIDI number `midi`, at `fret` of `string` when
/// it is on one, held for as long as a pedal does when it `rings`.
[[nodiscard]] Phrase notePhrase(const core::Track& track, int midi, int string = 0, int fret = -1,
                                bool rings = false);

/// trackSampleSong() laid out as `view`, `wide` staff spaces long: its notes
/// are moved apart to fill them. A longer one is left as it is.
[[nodiscard]] notation::DisplayList trackSample(const core::Track& track, notation::TrackView view,
                                                const notation::EngravingFont& font, double wide);

/// The sample of a draft painted as large as the item lets it, with the notes
/// that sound lit up. Where its strings are is told, so that their names can be
/// written, and changed, beside them.
class TrackSampleItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(TrackSample)
    Q_PROPERTY(ghostnote::app::TrackDraft* draft READ draft WRITE setDraft NOTIFY draftChanged)
    /// Pixels a staff space may have at most.
    Q_PROPERTY(double largest READ largest WRITE setLargest NOTIFY largestChanged)
    /// Whether the sample is being heard.
    Q_PROPERTY(bool heard READ heard WRITE setHeard NOTIFY heardChanged)
    Q_PROPERTY(QColor paper READ paper WRITE setPaper NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor staff READ staff WRITE setStaff NOTIFY coloursChanged)
    /// What the notes heard are painted in.
    Q_PROPERTY(QColor lit READ lit WRITE setLit NOTIFY coloursChanged)
    /// Where the staves start, and the first line of the first and the last of
    /// the last one, from the corner of the item.
    Q_PROPERTY(double staffLeft READ staffLeft NOTIFY placed)
    Q_PROPERTY(double staffTop READ staffTop NOTIFY placed)
    Q_PROPERTY(double staffBottom READ staffBottom NOTIFY placed)
    /// Where each string of the tablature is, from the highest; none without it.
    Q_PROPERTY(QVariantList strings READ strings NOTIFY placed)
    Q_PROPERTY(double stringGap READ stringGap NOTIFY placed)

public:
    explicit TrackSampleItem(QQuickItem* parent = nullptr);

    [[nodiscard]] TrackDraft* draft() const { return draft_; }
    void setDraft(TrackDraft* draft);
    [[nodiscard]] double largest() const noexcept { return largest_; }
    void setLargest(double pixels);
    [[nodiscard]] bool heard() const noexcept { return tick_.isActive(); }
    void setHeard(bool heard);
    [[nodiscard]] QColor paper() const { return inks_.paper; }
    void setPaper(const QColor& paper) { set(inks_.paper, paper); }
    [[nodiscard]] QColor ink() const { return inks_.ink; }
    void setInk(const QColor& ink) { set(inks_.ink, ink); }
    [[nodiscard]] QColor staff() const { return inks_.staff; }
    void setStaff(const QColor& staff) { set(inks_.staff, staff); }
    [[nodiscard]] QColor lit() const { return lit_; }
    void setLit(const QColor& lit) { set(lit_, lit); }
    [[nodiscard]] double staffLeft() const noexcept { return staffLeft_; }
    [[nodiscard]] double staffTop() const noexcept { return staffTop_; }
    [[nodiscard]] double staffBottom() const noexcept { return staffBottom_; }
    [[nodiscard]] QVariantList strings() const { return strings_; }
    [[nodiscard]] double stringGap() const noexcept { return stringGap_; }

    void paint(QPainter* painter) override;

signals:
    void draftChanged();
    void largestChanged();
    void heardChanged();
    void coloursChanged();
    void placed();

protected:
    void updatePolish() override;
    void geometryChange(const QRectF& now, const QRectF& before) override;

private:
    void set(QColor& member, const QColor& value);
    void follow();
    void light();

    QPointer<TrackDraft> draft_;
    std::optional<core::Track> track_; ///< as it is laid out in list_
    int view_ = -1;
    notation::DisplayList list_;
    double largest_ = 10.0;
    double scale_ = 0.0;
    double top_ = 0.0; ///< of the item's, where the list's zero is
    double staffLeft_ = 0.0;
    double staffTop_ = 0.0;
    double staffBottom_ = 0.0;
    double stringGap_ = 0.0;
    QVariantList strings_;
    ScoreColours inks_;
    QColor lit_;
    QTimer tick_; ///< runs while the sample is heard
    QElapsedTimer since_;
    std::optional<std::size_t> column_; ///< of the list, sounding
};

} // namespace ghostnote::app
