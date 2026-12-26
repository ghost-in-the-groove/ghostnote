// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's instrument, painted and played (ADR-0378, ADR-0497): reads
// ScoreDocument and TimeAxis::sequence() without copying musical state, and
// skips repaints whenever InstrumentSnapshot is unchanged.
#pragma once

#include "instrument_art.hpp"
#include "instrument_view.hpp"
#include "painted_item.hpp"
#include <QColor>
#include <QFont>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration>

#include <cstddef>
#include <memory>
#include <optional>

class QHoverEvent;
class QMouseEvent;
class QPainter;
class QWheelEvent;

namespace ghostnote::audio {
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::app {

class CaretEditor;
class ScoreDocument;
class TimeAxis;

/// The instrument of the caret's track as it is played: its neck, its keys, its
/// bars, its holes or valves, or the line a voice sings. A press sounds the
/// note, and writes it or takes it away while `editing`. Repaints only when
/// `InstrumentSnapshot`, geometry, colours, font, options or what is under the
/// pointer changes, never on playback ticks within the same sounding state.
/// While playing it shows what the axis's sequence plays where the axis's cursor
/// stands, read in the song that sequence was built from; stopped, what is at
/// the caret.
class InstrumentView : public PaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(InstrumentView)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(ghostnote::app::CaretEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY playingChanged)
    Q_PROPERTY(
        QString optionsState READ optionsState WRITE setOptionsState NOTIFY optionsStateChanged)
    /// A press writes its note at the caret, or takes it away.
    Q_PROPERTY(bool editing READ editing WRITE setEditing NOTIFY editingChanged)
    /// The colours of the strings, from the first, for the style that has them.
    Q_PROPERTY(QVariantList stringHues READ stringHues WRITE setStringHues NOTIFY coloursChanged)
    Q_PROPERTY(QColor surface READ surface WRITE setSurface NOTIFY coloursChanged)
    Q_PROPERTY(QColor bar READ bar WRITE setBar NOTIFY coloursChanged)
    Q_PROPERTY(QColor lineColour READ lineColour WRITE setLineColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor inkSoft READ inkSoft WRITE setInkSoft NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    /// "fretboard", "keyboard", "bars", "wind", "voice" or "none".
    Q_PROPERTY(QString kind READ kind NOTIFY kindChanged)
    /// The instrument drawn, by instrumentBodyName().
    Q_PROPERTY(QString body READ body NOTIFY kindChanged)
    Q_PROPERTY(QString chordName READ chordName NOTIFY chordNameChanged)
    /// The names of the notes that sound, "Mi · Sol · Do".
    Q_PROPERTY(QString notes READ notes NOTIFY shownChanged)
    /// What instrument it is, for under it: "6 strings · E standard", "49 keys".
    Q_PROPERTY(QString about READ about NOTIFY shownChanged)
    /// The General MIDI sound of the track, and those it may be given from
    /// here, each a `program` and a `name`.
    Q_PROPERTY(int program READ program NOTIFY shownChanged)
    Q_PROPERTY(QVariantList sounds READ sounds NOTIFY kindChanged)
    /// The height it needs to be drawn at its size.
    Q_PROPERTY(double leastHeight READ leastHeight NOTIFY shownChanged)
    /// The colours of what sounds and of what comes next.
    Q_PROPERTY(QColor lit READ lit NOTIFY shownChanged)
    Q_PROPERTY(QColor nextLit READ nextLit NOTIFY shownChanged)
    /// What is under the pointer: "Mi4 · E4 · String 1 · Fret 0".
    Q_PROPERTY(QString pointed READ pointed NOTIFY pointedChanged)
    /// The options as they are shown, by their names in `optionsState`.
    Q_PROPERTY(QVariantMap options READ options NOTIFY optionsStateChanged)
    Q_PROPERTY(int paints READ paints NOTIFY painted)

public:
    explicit InstrumentView(QQuickItem* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

    [[nodiscard]] CaretEditor* editor() const { return editor_; }
    void setEditor(CaretEditor* editor);

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);

    [[nodiscard]] bool playing() const noexcept { return playing_; }
    void setPlaying(bool playing);

    [[nodiscard]] QString optionsState() const { return optionsState_; }
    void setOptionsState(const QString& state);

    [[nodiscard]] bool editing() const noexcept { return editing_; }
    void setEditing(bool editing);

    [[nodiscard]] QVariantList stringHues() const { return stringHues_; }
    void setStringHues(const QVariantList& stringHues);

    [[nodiscard]] QColor surface() const { return palette_.surface; }
    void setSurface(const QColor& colour);

    [[nodiscard]] QColor bar() const { return palette_.bar; }
    void setBar(const QColor& colour);

    [[nodiscard]] QColor lineColour() const { return palette_.line; }
    void setLineColour(const QColor& colour);

    [[nodiscard]] QColor ink() const { return palette_.ink; }
    void setInk(const QColor& colour);

    [[nodiscard]] QColor inkSoft() const { return palette_.inkSoft; }
    void setInkSoft(const QColor& colour);

    [[nodiscard]] QFont font() const { return palette_.font; }
    void setFont(const QFont& font);

    [[nodiscard]] QString kind() const;
    [[nodiscard]] QString body() const { return instrumentBodyName(snapshot_.body); }
    [[nodiscard]] QString notes() const;
    [[nodiscard]] QString about() const;
    [[nodiscard]] int program() const { return snapshot_.program; }
    [[nodiscard]] QVariantList sounds() const;
    [[nodiscard]] double leastHeight() const { return instrumentLeastHeight(snapshot_); }
    [[nodiscard]] QColor lit() const { return instrumentLit(snapshot_); }
    [[nodiscard]] QColor nextLit() const { return instrumentNext(snapshot_); }
    [[nodiscard]] QString pointed() const;
    [[nodiscard]] QVariantMap options() const;

    /// `optionsState` with `key` at `value`, for this instrument alone when the
    /// option is of each; an empty `value` is its first one.
    Q_INVOKABLE QString withOption(const QString& key, const QString& value) const;
    /// `optionsState` as this instrument first comes.
    Q_INVOKABLE QString withoutOptions() const;
    [[nodiscard]] static int paints();

    [[nodiscard]] const QString& chordName() const noexcept { return snapshot_.chordName; }
    [[nodiscard]] const InstrumentSnapshot& snapshot() const noexcept { return snapshot_; }
    [[nodiscard]] const FretboardGeometry& fretboard() const noexcept { return fretboardGeometry_; }
    [[nodiscard]] const KeyboardGeometry& keyboard() const noexcept { return keyboardGeometry_; }

    /// Where the drawing's (`x`, `y`) is in the item.
    [[nodiscard]] QPointF toItem(QPointF place) const { return (place + origin_) * scale_; }

    void paint(QPainter* painter) override;

signals:
    void documentChanged();
    void editorChanged();
    void axisChanged();
    void playingChanged();
    void optionsStateChanged();
    void editingChanged();
    void coloursChanged();
    void kindChanged();
    void chordNameChanged();
    void painted();
    void shownChanged();
    void pointedChanged();
    /// A note pressed is to sound; `string` is 0 and `fret` -1 without a neck.
    void noteAuditionRequested(int midi, int string, int fret);

protected:
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void refreshSnapshot();
    void rebuildGeometry();
    /// Keeps what sounds in sight when the instrument is wider than the view.
    void followNotes();
    [[nodiscard]] int keysShown() const;
    void place();
    void setColour(QColor& colour, const QColor& wanted);
    void setUnder(std::optional<InstrumentPlace> under);
    [[nodiscard]] std::optional<InstrumentPlace> placeAt(QPointF position) const;

    void drawEmptyCaption(QPainter* painter) const;

    QPointer<ScoreDocument> document_;
    QPointer<CaretEditor> editor_;
    QPointer<TimeAxis> axis_;
    bool playing_ = false;
    bool editing_ = false;
    QString optionsState_;
    InstrumentViewOptions options_{};
    InstrumentBody optionsBody_ = InstrumentBody::None; ///< whose `options_` are
    InstrumentViewOptions shownOptions_{};              ///< what was laid out with

    QVariantList stringHues_;
    InstrumentPalette palette_{};
    InstrumentArt art_;

    std::shared_ptr<const audio::Sequence> cachedSequence_;
    bool stale_ = false; ///< it was to be read again while hidden
    double maxNoteDur_ = -1.0;
    InstrumentSnapshot snapshot_{};
    FretboardGeometry fretboardGeometry_{};
    KeyboardGeometry keyboardGeometry_{};

    double scale_ = 1.0; ///< under 1 when the view is lower than the instrument
    double pan_ = 0.0;   ///< how much of the instrument is past the left edge
    QPointF origin_{};   ///< of the drawing in the item, before `scale_`

    std::optional<InstrumentPlace> under_;
    std::optional<InstrumentPlace> struck_;
    QTimer strike_;
};

} // namespace ghostnote::app
