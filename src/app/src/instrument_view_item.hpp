// SPDX-License-Identifier: AGPL-3.0-or-later
// Painted interactive fretboard and keyboard item for the lower panel
// (ADR-0378): reads ScoreDocument and TimeAxis::sequence() without copying
// musical state, and skips repaints whenever InstrumentSnapshot is unchanged.
#pragma once

#include "instrument_view.hpp"
#include "painted_item.hpp"
#include <QColor>
#include <QFont>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QtQmlIntegration>

#include <cstddef>
#include <memory>
#include <optional>

class QHoverEvent;
class QMouseEvent;
class QPainter;

namespace ghostnote::audio {
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::app {

class CaretEditor;
class ScoreDocument;
class TimeAxis;

/// Interactive painted fretboard or keyboard view in the lower panel.
/// Repaints only when `InstrumentSnapshot`, geometry, colours, font,
/// left-handed orientation, or hover target changes — never on playback ticks
/// within the same sounding state. While playing it shows what the axis's
/// sequence plays where the axis's cursor stands, read in the song that
/// sequence was built from; stopped, what is at the caret.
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
    /// The colours of the strings, from the first: a neck's notes and the
    /// strings that sound take them; empty, the track's.
    Q_PROPERTY(QVariantList stringHues READ stringHues WRITE setStringHues NOTIFY coloursChanged)
    Q_PROPERTY(QVariantList trackHues READ trackHues WRITE setTrackHues NOTIFY coloursChanged)
    Q_PROPERTY(QColor surface READ surface WRITE setSurface NOTIFY coloursChanged)
    Q_PROPERTY(QColor bar READ bar WRITE setBar NOTIFY coloursChanged)
    Q_PROPERTY(QColor lineColour READ lineColour WRITE setLineColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor inkSoft READ inkSoft WRITE setInkSoft NOTIFY coloursChanged)
    Q_PROPERTY(QColor accent READ accent WRITE setAccent NOTIFY coloursChanged)
    Q_PROPERTY(QColor accentInk READ accentInk WRITE setAccentInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor accentWash READ accentWash WRITE setAccentWash NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    Q_PROPERTY(QString kind READ kind NOTIFY kindChanged)
    Q_PROPERTY(QString chordName READ chordName NOTIFY chordNameChanged)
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

    [[nodiscard]] QVariantList stringHues() const { return stringHues_; }
    void setStringHues(const QVariantList& stringHues);

    [[nodiscard]] QVariantList trackHues() const { return trackHues_; }
    void setTrackHues(const QVariantList& trackHues);

    [[nodiscard]] QColor surface() const { return surface_; }
    void setSurface(const QColor& colour);

    [[nodiscard]] QColor bar() const { return bar_; }
    void setBar(const QColor& colour);

    [[nodiscard]] QColor lineColour() const { return lineColour_; }
    void setLineColour(const QColor& colour);

    [[nodiscard]] QColor ink() const { return ink_; }
    void setInk(const QColor& colour);

    [[nodiscard]] QColor inkSoft() const { return inkSoft_; }
    void setInkSoft(const QColor& colour);

    [[nodiscard]] QColor accent() const { return accent_; }
    void setAccent(const QColor& colour);

    [[nodiscard]] QColor accentInk() const { return accentInk_; }
    void setAccentInk(const QColor& colour);

    [[nodiscard]] QColor accentWash() const { return accentWash_; }
    void setAccentWash(const QColor& colour);

    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);

    [[nodiscard]] QString kind() const;
    [[nodiscard]] static int paints();

    [[nodiscard]] const QString& chordName() const noexcept { return snapshot_.chordName; }
    [[nodiscard]] const InstrumentSnapshot& snapshot() const noexcept { return snapshot_; }
    [[nodiscard]] const FretboardGeometry& fretboard() const noexcept { return fretboardGeometry_; }
    [[nodiscard]] const KeyboardGeometry& keyboard() const noexcept { return keyboardGeometry_; }

    void paint(QPainter* painter) override;

signals:
    void documentChanged();
    void editorChanged();
    void axisChanged();
    void playingChanged();
    void optionsStateChanged();
    void coloursChanged();
    void kindChanged();
    void chordNameChanged();
    void painted();
    void noteAuditionRequested(int midi);

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void refreshSnapshot(bool forceGeometry = false);
    void rebuildGeometry();
    void clearHover();
    void updateHoverAt(double x, double y);
    [[nodiscard]] QColor trackHue(std::size_t track) const;
    [[nodiscard]] QColor stringHue(int string, std::size_t track) const;

    void drawEmptyCaption(QPainter* painter) const;
    void drawFretboard(QPainter* painter) const;
    void drawKeyboard(QPainter* painter) const;

    QPointer<ScoreDocument> document_;
    QPointer<CaretEditor> editor_;
    QPointer<TimeAxis> axis_;
    bool playing_ = false;
    QString optionsState_;
    InstrumentViewOptions options_{};

    QVariantList stringHues_;
    QVariantList trackHues_;
    QColor surface_{Qt::white};
    QColor bar_{Qt::lightGray};
    QColor lineColour_{Qt::gray};
    QColor ink_{Qt::black};
    QColor inkSoft_{Qt::darkGray};
    QColor accent_{Qt::blue};
    QColor accentInk_{Qt::blue};
    QColor accentWash_{QColor(0, 0, 255, 32)};
    QFont font_;

    std::shared_ptr<const audio::Sequence> cachedSequence_;
    double maxNoteDur_ = -1.0;
    InstrumentSnapshot snapshot_{};
    FretboardGeometry fretboardGeometry_{};
    KeyboardGeometry keyboardGeometry_{};

    std::optional<FretboardHit> hoveredFret_;
    std::optional<int> hoveredMidi_;
};

} // namespace ghostnote::app
