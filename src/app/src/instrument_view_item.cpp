// SPDX-License-Identifier: AGPL-3.0-or-later
#include "instrument_view_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "caret_editor.hpp"
#include "lower_panel.hpp"
#include "notes_lane.hpp"
#include "score_document.hpp"
#include <QCursor>
#include <QFontMetricsF>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRectF>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace ghostnote::app {

namespace {

std::atomic<int> instrumentViewPaints{0};

[[nodiscard]] constexpr int pitchClassOf(int midi) noexcept {
    return ((midi % core::kSemitonesPerOctave) + core::kSemitonesPerOctave) %
           core::kSemitonesPerOctave;
}

[[nodiscard]] QColor blendColour(const QColor& a, const QColor& b, float t) {
    const float u = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - u;
    return QColor::fromRgbF(a.redF() * inv + b.redF() * u, a.greenF() * inv + b.greenF() * u,
                            a.blueF() * inv + b.blueF() * u, a.alphaF() * inv + b.alphaF() * u);
}

[[nodiscard]] QColor contrastingInk(const QColor& bg) noexcept {
    return bg.lightnessF() > 0.52f ? QColor(0x14, 0x12, 0x10) : QColor(Qt::white);
}

[[nodiscard]] QColor withAlpha(QColor colour, float alpha) {
    colour.setAlphaF(std::clamp(alpha, 0.0f, 1.0f));
    return colour;
}

[[nodiscard]] QPainterPath bottomRoundedRect(const QRectF& rect, qreal radius) {
    const qreal r = std::min({radius, rect.width() * 0.5, rect.height() * 0.5});
    QPainterPath path;
    path.moveTo(rect.left(), rect.top());
    path.lineTo(rect.right(), rect.top());
    path.lineTo(rect.right(), rect.bottom() - r);
    if (r > 0.0) {
        path.quadTo(QPointF(rect.right(), rect.bottom()), QPointF(rect.right() - r, rect.bottom()));
        path.lineTo(rect.left() + r, rect.bottom());
        path.quadTo(QPointF(rect.left(), rect.bottom()), QPointF(rect.left(), rect.bottom() - r));
    } else {
        path.lineTo(rect.left(), rect.bottom());
    }
    path.closeSubpath();
    return path;
}

[[nodiscard]] QFont pixelScaledFont(QFont base, int pixelSize, bool bold = false) {
    base.setPixelSize(std::max(8, pixelSize));
    base.setBold(bold);
    return base;
}

} // namespace

InstrumentView::InstrumentView(QQuickItem* parent) : PaintedItem(parent) {
    setAntialiasing(true);
    setClip(true);
    setAcceptHoverEvents(true);
    setAcceptedMouseButtons(Qt::LeftButton);
}

void InstrumentView::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::songChanged, this, [this] { refreshSnapshot(); });
        connect(document_, &ScoreDocument::songReplaced, this, [this] { refreshSnapshot(); });
        connect(document_, &ScoreDocument::caretChanged, this, [this] { refreshSnapshot(); });
        connect(document_, &ScoreDocument::sequenceChanged, this, [this] { refreshSnapshot(); });
    }
    refreshSnapshot();
    emit documentChanged();
}

void InstrumentView::setEditor(CaretEditor* editor) {
    if (editor == editor_) {
        return;
    }
    editor_ = editor;
    emit editorChanged();
}

void InstrumentView::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::timeChanged, this, [this] { refreshSnapshot(); });
        connect(axis_, &TimeAxis::cursorChanged, this, [this] {
            if (playing_) {
                refreshSnapshot();
            }
        });
    }
    refreshSnapshot();
    emit axisChanged();
}

void InstrumentView::setPlaying(bool playing) {
    if (playing == playing_) {
        return;
    }
    playing_ = playing;
    refreshSnapshot();
    emit playingChanged();
}

void InstrumentView::setOptionsState(const QString& state) {
    if (state == optionsState_) {
        return;
    }
    optionsState_ = state;
    const InstrumentViewOptions nextOptions = InstrumentViewOptions::decode(state);
    const bool leftChanged = nextOptions.leftHanded != options_.leftHanded;
    options_ = nextOptions;
    refreshSnapshot(leftChanged);
    emit optionsStateChanged();
}

void InstrumentView::setStringHues(const QVariantList& stringHues) {
    if (stringHues_ == stringHues) {
        return;
    }
    stringHues_ = stringHues;
    update();
    emit coloursChanged();
}

void InstrumentView::setTrackHues(const QVariantList& trackHues) {
    if (trackHues == trackHues_) {
        return;
    }
    trackHues_ = trackHues;
    update();
    emit coloursChanged();
}

void InstrumentView::setSurface(const QColor& colour) {
    if (colour != surface_) {
        surface_ = colour;
        update();
        emit coloursChanged();
    }
}

void InstrumentView::setBar(const QColor& colour) {
    if (colour != bar_) {
        bar_ = colour;
        update();
        emit coloursChanged();
    }
}

void InstrumentView::setLineColour(const QColor& colour) {
    if (colour != lineColour_) {
        lineColour_ = colour;
        update();
        emit coloursChanged();
    }
}

void InstrumentView::setInk(const QColor& colour) {
    if (colour != ink_) {
        ink_ = colour;
        update();
        emit coloursChanged();
    }
}

void InstrumentView::setInkSoft(const QColor& colour) {
    if (colour != inkSoft_) {
        inkSoft_ = colour;
        update();
        emit coloursChanged();
    }
}

void InstrumentView::setAccent(const QColor& colour) {
    if (colour != accent_) {
        accent_ = colour;
        update();
        emit coloursChanged();
    }
}

void InstrumentView::setAccentInk(const QColor& colour) {
    if (colour != accentInk_) {
        accentInk_ = colour;
        update();
        emit coloursChanged();
    }
}

void InstrumentView::setAccentWash(const QColor& colour) {
    if (colour != accentWash_) {
        accentWash_ = colour;
        update();
        emit coloursChanged();
    }
}

void InstrumentView::setFont(const QFont& font) {
    if (font != font_) {
        font_ = font;
        update();
        emit coloursChanged();
    }
}

QString InstrumentView::kind() const {
    switch (snapshot_.kind) {
    case InstrumentViewKind::Fretboard:
        return QStringLiteral("fretboard");
    case InstrumentViewKind::Keyboard:
        return QStringLiteral("keyboard");
    case InstrumentViewKind::None:
        break;
    }
    return QStringLiteral("none");
}

int InstrumentView::paints() {
    return instrumentViewPaints.load();
}

void InstrumentView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    PaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        rebuildGeometry();
        if (width() > 0.0 && height() > 0.0) {
            update();
        }
    }
}

void InstrumentView::itemChange(ItemChange change, const ItemChangeData& value) {
    PaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged && value.boolValue) {
        update();
    }
}

void InstrumentView::hoverMoveEvent(QHoverEvent* event) {
    const QPointF pos = event->position();
    updateHoverAt(pos.x(), pos.y());
}

void InstrumentView::hoverLeaveEvent(QHoverEvent* /*event*/) {
    clearHover();
}

void InstrumentView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        PaintedItem::mousePressEvent(event);
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    const QPointF pos = event->position();
    if (snapshot_.kind == InstrumentViewKind::Fretboard) {
        const std::optional<FretboardHit> hit = hitFretboard(fretboardGeometry_, pos.x(), pos.y());
        if (!hit) {
            event->ignore();
            return;
        }
        if (editor_ != nullptr) {
            editor_->toggleInstrumentNote(hit->string, hit->fret, hit->midi);
        }
        emit noteAuditionRequested(hit->midi);
        event->accept();
        return;
    }
    if (snapshot_.kind == InstrumentViewKind::Keyboard) {
        const std::optional<int> hit = hitKeyboard(keyboardGeometry_, pos.x(), pos.y());
        if (!hit) {
            event->ignore();
            return;
        }
        if (editor_ != nullptr) {
            editor_->toggleInstrumentNote(0, -1, *hit);
        }
        emit noteAuditionRequested(*hit);
        event->accept();
        return;
    }
    event->ignore();
}

void InstrumentView::refreshSnapshot(bool forceGeometry) {
    InstrumentSnapshot next;
    if (document_ != nullptr) {
        // Playing, the notes the axis's sequence plays at its cursor, in its
        // own seconds, each read in the song that sequence was built from
        // (ADR-0284): never in a newer song while the sequence of an edit is
        // made, nor at another speed's seconds. Stopped, the caret's notes in
        // the song now.
        const double cursor =
            playing_ && axis_ != nullptr && axis_->song() ? axis_->cursorSeconds() : -1.0;
        const std::shared_ptr<const core::Song> song =
            cursor >= 0.0 ? axis_->song() : document_->song();
        if (song) {
            const std::shared_ptr<const audio::Sequence> seq =
                axis_ != nullptr ? axis_->sequence() : document_->sequence();
            if (seq != cachedSequence_) {
                cachedSequence_ = seq;
                maxNoteDur_ = cachedSequence_ ? maxNoteDuration(*cachedSequence_) : -1.0;
            }
            const core::Caret caret = document_->caret();
            const CaretPlace place{.track = caret.track,
                                   .staff = caret.staff,
                                   .measure = caret.measure,
                                   .voice = caret.voice,
                                   .beat = caret.beat};
            const std::optional<double> playSecOpt =
                cursor >= 0.0 ? std::optional<double>(cursor) : std::nullopt;
            next = instrumentSnapshot(*song, cachedSequence_.get(), place, playSecOpt, options_,
                                      maxNoteDur_);
        }
    }

    const bool snapChanged = (next != snapshot_);
    if (!snapChanged && !forceGeometry) {
        return;
    }

    const bool chordChanged = next.chordName != snapshot_.chordName;
    const InstrumentViewKind prevKind = snapshot_.kind;
    if (snapChanged) {
        snapshot_ = std::move(next);
    }
    rebuildGeometry();

    if (chordChanged) {
        emit chordNameChanged();
    }
    if (snapshot_.kind != prevKind) {
        emit kindChanged();
    }
    if (snapChanged) {
        if (snapshot_.kind == InstrumentViewKind::None) {
            hoveredFret_.reset();
            hoveredMidi_.reset();
            unsetCursor();
        } else if (snapshot_.kind == InstrumentViewKind::Fretboard) {
            hoveredMidi_.reset();
        } else {
            hoveredFret_.reset();
        }
    }
    if (width() > 0.0 && height() > 0.0) {
        update();
    }
}

void InstrumentView::rebuildGeometry() {
    const double w = width();
    const double h = height();
    if (!(w > 0.0) || !(h > 0.0)) {
        fretboardGeometry_ = {};
        keyboardGeometry_ = {};
        return;
    }
    if (snapshot_.kind == InstrumentViewKind::Fretboard) {
        fretboardGeometry_ = fretboardGeometry(snapshot_, w, h, options_.leftHanded);
        keyboardGeometry_ = {};
    } else if (snapshot_.kind == InstrumentViewKind::Keyboard) {
        keyboardGeometry_ = keyboardGeometry(snapshot_, w, h);
        fretboardGeometry_ = {};
    } else {
        fretboardGeometry_ = {};
        keyboardGeometry_ = {};
    }
}

void InstrumentView::clearHover() {
    const bool hadHover = hoveredFret_.has_value() || hoveredMidi_.has_value();
    hoveredFret_.reset();
    hoveredMidi_.reset();
    unsetCursor();
    if (hadHover) {
        update();
    }
}

void InstrumentView::updateHoverAt(double x, double y) {
    if (snapshot_.kind == InstrumentViewKind::Fretboard) {
        const std::optional<FretboardHit> hit = hitFretboard(fretboardGeometry_, x, y);
        if (hit == hoveredFret_ && !hoveredMidi_.has_value()) {
            return;
        }
        hoveredFret_ = hit;
        hoveredMidi_.reset();
        if (hoveredFret_) {
            setCursor(Qt::PointingHandCursor);
        } else {
            unsetCursor();
        }
        update();
        return;
    }
    if (snapshot_.kind == InstrumentViewKind::Keyboard) {
        const std::optional<int> hit = hitKeyboard(keyboardGeometry_, x, y);
        if (hit == hoveredMidi_ && !hoveredFret_.has_value()) {
            return;
        }
        hoveredMidi_ = hit;
        hoveredFret_.reset();
        if (hoveredMidi_) {
            setCursor(Qt::PointingHandCursor);
        } else {
            unsetCursor();
        }
        update();
        return;
    }
    clearHover();
}

QColor InstrumentView::stringHue(int string, std::size_t track) const {
    if (stringHues_.isEmpty() || string < 1) {
        return trackHue(track);
    }
    return stringHues_[(string - 1) % stringHues_.size()].value<QColor>();
}

QColor InstrumentView::trackHue(std::size_t track) const {
    if (trackHues_.isEmpty()) {
        return accent_;
    }
    const qsizetype count = trackHues_.size();
    const qsizetype idx = static_cast<qsizetype>(track % static_cast<std::size_t>(count));
    const QColor colour = trackHues_.at(idx).value<QColor>();
    return colour.isValid() ? colour : accent_;
}

void InstrumentView::paint(QPainter* painter) {
    instrumentViewPaints.fetch_add(1);
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QRectF bounds(0.0, 0.0, width(), height());
    if (!(bounds.width() > 0.0) || !(bounds.height() > 0.0)) {
        emit painted();
        return;
    }

    painter->fillRect(bounds, bar_);

    switch (snapshot_.kind) {
    case InstrumentViewKind::Fretboard:
        drawFretboard(painter);
        break;
    case InstrumentViewKind::Keyboard:
        drawKeyboard(painter);
        break;
    case InstrumentViewKind::None:
        drawEmptyCaption(painter);
        break;
    }

    emit painted();
}

void InstrumentView::drawEmptyCaption(QPainter* painter) const {
    const QString message = (document_ == nullptr || !document_->song())
                                ? tr("Open a score to view instrument")
                                : tr("Not available for percussion tracks");
    painter->setFont(font_);
    painter->setPen(inkSoft_);
    painter->drawText(QRectF(12.0, 0.0, std::max(0.0, width() - 24.0), height()),
                      Qt::AlignCenter | Qt::TextWordWrap, message);
}

void InstrumentView::drawFretboard(QPainter* painter) const {
    const FretboardGeometry& geom = fretboardGeometry_;
    if (geom.stringCount <= 0 || geom.fretSlots.empty()) {
        return;
    }

    const bool darkSurface = surface_.lightnessF() < 0.5f;
    const QColor boardBg =
        darkSurface ? blendColour(surface_, bar_, 0.25f) : blendColour(surface_, bar_, 0.35f);
    const QColor nutColour =
        darkSurface ? blendColour(ink_, surface_, 0.25f) : blendColour(ink_, surface_, 0.35f);
    const QColor inlayColour = withAlpha(inkSoft_, darkSurface ? 0.30f : 0.22f);

    // Fingerboard surface and subtle border.
    painter->setPen(QPen(withAlpha(lineColour_, 0.85f), 1.0));
    painter->setBrush(boardBg);
    painter->drawRect(geom.boardRect);

    // Dimmed area strictly behind capo (physical frets 1..capo-1).
    if (geom.capo > 1) {
        const std::size_t lastBehind =
            std::min(static_cast<std::size_t>(geom.capo - 1), geom.fretSlots.size() - 1);
        for (std::size_t f = 1; f <= lastBehind; ++f) {
            const FretSlot& slot = geom.fretSlots[f];
            painter->fillRect(QRectF(slot.left, geom.boardRect.top(), slot.right - slot.left,
                                     geom.boardRect.height()),
                              withAlpha(bar_, 0.55f));
        }
    }

    // Where the hand is.
    if (snapshot_.hand && static_cast<std::size_t>(snapshot_.hand->first) < geom.fretSlots.size()) {
        const FretSlot& from = geom.fretSlots[static_cast<std::size_t>(snapshot_.hand->first)];
        const FretSlot& to = geom.fretSlots[std::min(
            static_cast<std::size_t>(snapshot_.hand->second), geom.fretSlots.size() - 1)];
        const double left = std::min(from.left, to.left);
        painter->fillRect(QRectF(left, geom.boardRect.top(), std::max(from.right, to.right) - left,
                                 geom.boardRect.height()),
                          withAlpha(accentInk_, darkSurface ? 0.13f : 0.10f));
    }

    // Inlay dots.
    const double boardH = geom.boardRect.height();
    const double dotRadius = std::clamp(boardH * 0.042, 2.5, 5.5);
    painter->setPen(Qt::NoPen);
    painter->setBrush(inlayColour);
    for (const FretInlay& inlay : geom.inlays) {
        if (inlay.doubleDot && geom.stringCount >= 4) {
            const double yTop = geom.boardRect.top() + boardH * 0.28;
            const double yBot = geom.boardRect.top() + boardH * 0.72;
            painter->drawEllipse(QPointF(inlay.x, yTop), dotRadius, dotRadius);
            painter->drawEllipse(QPointF(inlay.x, yBot), dotRadius, dotRadius);
        } else {
            painter->drawEllipse(QPointF(inlay.x, geom.boardRect.center().y()), dotRadius,
                                 dotRadius);
        }
    }

    // Fret wires (`1..fretCount`).
    const QPen wirePen(withAlpha(inkSoft_, darkSurface ? 0.55f : 0.45f), 1.2);
    painter->setPen(wirePen);
    for (std::size_t f = 1; f < geom.fretX.size(); ++f) {
        const double x = geom.fretX[f];
        painter->drawLine(QPointF(x, geom.boardRect.top()), QPointF(x, geom.boardRect.bottom()));
    }

    // Nut.
    painter->setPen(Qt::NoPen);
    painter->setBrush(nutColour);
    painter->drawRect(geom.nutRect);

    // Strings (1 thin -> N thick), spanning across the nut and board.
    const double spanLeft = std::min(geom.nutRect.left(), geom.boardRect.left());
    const double spanRight = std::max(geom.nutRect.right(), geom.boardRect.right());
    const QColor stringColour = withAlpha(ink_, darkSurface ? 0.72f : 0.62f);
    for (int s = 0; s < geom.stringCount; ++s) {
        const double ratio = geom.stringCount > 1 ? static_cast<double>(s) /
                                                        static_cast<double>(geom.stringCount - 1)
                                                  : 0.0;
        const double strokeW = 1.0 + 1.8 * ratio;
        const bool lit = std::ranges::any_of(
            snapshot_.active, [&](const InstrumentNote& note) { return note.string == s + 1; });
        painter->setPen(QPen(lit ? stringHue(s + 1, snapshot_.track) : stringColour,
                             lit ? strokeW + 0.7 : strokeW, Qt::SolidLine, Qt::FlatCap));
        const double y = geom.stringY[static_cast<std::size_t>(s)];
        painter->drawLine(QPointF(spanLeft, y), QPointF(spanRight, y));
    }

    // Capo bar and label.
    if (geom.capo > 0 && !geom.capoRect.isEmpty()) {
        const QColor capoColour = blendColour(accent_, ink_, 0.35f);
        painter->setPen(QPen(withAlpha(contrastingInk(capoColour), 0.35f), 1.0));
        painter->setBrush(capoColour);
        painter->drawRoundedRect(geom.capoRect, 3.0, 3.0);

        if (height() >= 70.0) {
            const QFont capoFont = pixelScaledFont(font_, 10, true);
            painter->setFont(capoFont);
            const QFontMetricsF fm(capoFont);
            const QString capoText = tr("Capo %1").arg(geom.capo);
            const double textW = fm.horizontalAdvance(capoText) + 6.0;
            const double textX = std::clamp(geom.capoRect.center().x() - 0.5 * textW, 2.0,
                                            std::max(2.0, width() - textW - 2.0));
            const QRectF pill(textX, std::max(2.0, geom.boardRect.top() - fm.height() - 5.0), textW,
                              fm.height() + 2.0);
            painter->setPen(Qt::NoPen);
            painter->setBrush(withAlpha(surface_, 0.90f));
            painter->drawRoundedRect(pill, 3.0, 3.0);
            painter->setPen(accentInk_);
            painter->drawText(pill, Qt::AlignCenter, capoText);
        }
    }

    const double stringGap =
        geom.stringCount > 1 ? std::abs(geom.stringY[1] - geom.stringY[0]) : boardH * 0.5;
    const double markerRadius = std::clamp(stringGap * 0.38, 6.0, 12.0);

    // Open-string pitch labels beside the nut (in slot 0).
    if (!geom.fretSlots.empty()) {
        const FretSlot& openSlot = geom.fretSlots.front();
        const double openW = openSlot.right - openSlot.left;
        if (openW >= 12.0) {
            const int openPx = std::clamp(static_cast<int>(std::floor(markerRadius * 1.15)), 9, 12);
            painter->setFont(pixelScaledFont(font_, openPx, false));
            painter->setPen(inkSoft_);
            for (int s = 0; s < geom.stringCount; ++s) {
                const QString label =
                    instrumentPitchClassLabel(geom.openStringMidis[static_cast<std::size_t>(s)],
                                              snapshot_.key, InstrumentLabelMode::NoteNames);
                const double y = geom.stringY[static_cast<std::size_t>(s)];
                painter->drawText(
                    QRectF(openSlot.left, y - markerRadius, openW, markerRadius * 2.0),
                    Qt::AlignCenter, label);
            }
        }
    }

    // Fret numbers along bottom margin under inlays.
    if (height() >= 84.0) {
        const QFont fretNumFont = pixelScaledFont(font_, 10, false);
        painter->setFont(fretNumFont);
        painter->setPen(inkSoft_);
        const double numH = 13.0;
        const double numY = std::max(geom.stringY.back() + markerRadius * 0.85,
                                     std::min(height() - numH, geom.boardRect.bottom() + 2.0));
        for (const FretInlay& inlay : geom.inlays) {
            const auto slotIdx = static_cast<std::size_t>(inlay.fret);
            if (slotIdx >= geom.fretSlots.size()) {
                continue;
            }
            const FretSlot& slot = geom.fretSlots[slotIdx];
            const double slotW = slot.right - slot.left;
            if (slotW >= 11.0 && numY + numH <= height() + 1.0) {
                painter->drawText(QRectF(slot.left - 4.0, numY, slotW + 8.0, numH), Qt::AlignCenter,
                                  QString::number(inlay.fret));
            }
        }
    }

    // Scale / chord overlay halos on playable frets.
    const bool hasOverlay =
        std::ranges::any_of(snapshot_.highlightedPitchClasses, [](bool on) { return on; });
    if (hasOverlay) {
        const double overlayRadius = std::max(4.5, markerRadius * 0.72);
        const QColor haloFill = accentWash_.isValid() ? accentWash_ : withAlpha(accentInk_, 0.22f);
        const QColor haloStroke = withAlpha(accentInk_, 0.55f);
        const int labelPx = std::clamp(static_cast<int>(std::floor(overlayRadius * 1.1)), 8, 11);
        const QFont overlayFont = pixelScaledFont(font_, labelPx, false);

        const std::size_t startFret = static_cast<std::size_t>(std::max(0, geom.capo));
        for (std::size_t f = startFret; f < geom.fretSlots.size(); ++f) {
            const FretSlot& slot = geom.fretSlots[f];
            const double cx = slot.center();
            const bool fitLabel = (slot.right - slot.left) >= overlayRadius * 1.7;
            for (int s = 0; s < geom.stringCount; ++s) {
                const int midi =
                    geom.openStringMidis[static_cast<std::size_t>(s)] + static_cast<int>(f);
                const int pc = pitchClassOf(midi);
                if (!snapshot_.highlightedPitchClasses[static_cast<std::size_t>(pc)]) {
                    continue;
                }
                const double cy = geom.stringY[static_cast<std::size_t>(s)];
                painter->setPen(QPen(haloStroke, 1.0));
                painter->setBrush(haloFill);
                painter->drawEllipse(QPointF(cx, cy), overlayRadius, overlayRadius);

                if (fitLabel && options_.labelMode != InstrumentLabelMode::None) {
                    const QString& lbl =
                        snapshot_.overlayPitchClassLabels[static_cast<std::size_t>(pc)];
                    if (!lbl.isEmpty()) {
                        painter->setFont(overlayFont);
                        painter->setPen(accentInk_);
                        painter->drawText(QRectF(cx - overlayRadius, cy - overlayRadius,
                                                 overlayRadius * 2.0, overlayRadius * 2.0),
                                          Qt::AlignCenter, lbl);
                    }
                }
            }
        }
    }

    auto slotForNote = [&](const InstrumentNote& note) -> std::optional<QPointF> {
        if (note.string < 1 || note.string > geom.stringCount || note.fret < 0) {
            return std::nullopt;
        }
        const int physFret = snapshot_.capo + note.fret;
        if (physFret < 0 || static_cast<std::size_t>(physFret) >= geom.fretSlots.size()) {
            return std::nullopt;
        }
        const double x = geom.fretSlots[static_cast<std::size_t>(physFret)].center();
        const double y = geom.stringY[static_cast<std::size_t>(note.string - 1)];
        return QPointF(x, y);
    };

    // Other-track translucent markers.
    for (const InstrumentNote& note : snapshot_.otherTracks) {
        const std::optional<QPointF> pt = slotForNote(note);
        if (!pt) {
            continue;
        }
        const QColor hue = trackHue(note.track);
        const double r = markerRadius * 0.80;
        painter->setPen(QPen(withAlpha(hue, 0.55f), 1.0));
        painter->setBrush(withAlpha(hue, 0.35f));
        painter->drawEllipse(*pt, r, r);
    }

    // Upcoming-note dashed outline rings.
    for (const InstrumentNote& note : snapshot_.upcoming) {
        const std::optional<QPointF> pt = slotForNote(note);
        if (!pt) {
            continue;
        }
        const QColor hue = stringHue(note.string, note.track);
        const double r = markerRadius * 0.92;
        QPen dashPen(withAlpha(hue, 0.85f), 1.5, Qt::DashLine);
        painter->setPen(dashPen);
        painter->setBrush(withAlpha(hue, 0.14f));
        painter->drawEllipse(*pt, r, r);
    }

    // Active-note solid badges.
    const int activePx = std::clamp(static_cast<int>(std::floor(markerRadius * 1.1)), 9, 13);
    const QFont activeFont = pixelScaledFont(font_, activePx, true);
    for (const InstrumentNote& note : snapshot_.active) {
        const std::optional<QPointF> pt = slotForNote(note);
        if (!pt) {
            continue;
        }
        const QColor hue = stringHue(note.string, note.track);
        const QColor fill = note.dead ? blendColour(hue, bar_, 0.35f) : hue;
        const QColor textCol = contrastingInk(fill);

        if (note.tied) {
            painter->setPen(QPen(withAlpha(hue, 0.45f), 2.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawEllipse(*pt, markerRadius + 2.5, markerRadius + 2.5);
        }

        painter->setPen(QPen(withAlpha(textCol, 0.35f), 1.0));
        painter->setBrush(fill);
        painter->drawEllipse(*pt, markerRadius, markerRadius);

        if (note.dead) {
            const double arm = markerRadius * 0.48;
            painter->setPen(QPen(textCol, 1.8, Qt::SolidLine, Qt::RoundCap));
            painter->drawLine(QPointF(pt->x() - arm, pt->y() - arm),
                              QPointF(pt->x() + arm, pt->y() + arm));
            painter->drawLine(QPointF(pt->x() - arm, pt->y() + arm),
                              QPointF(pt->x() + arm, pt->y() - arm));
        } else {
            const QString badgeText =
                options_.labelMode != InstrumentLabelMode::None
                    ? note.label
                    : instrumentFingerLabel(note.finger, InstrumentViewKind::Fretboard);
            if (!badgeText.isEmpty()) {
                painter->setFont(activeFont);
                painter->setPen(textCol);
                painter->drawText(QRectF(pt->x() - markerRadius, pt->y() - markerRadius,
                                         markerRadius * 2.0, markerRadius * 2.0),
                                  Qt::AlignCenter, badgeText);
            }
        }
    }

    // Hover ring.
    if (hoveredFret_ && hoveredFret_->string >= 1 && hoveredFret_->string <= geom.stringCount) {
        const int physSlot = geom.capo + hoveredFret_->fret;
        if (physSlot >= 0 && static_cast<std::size_t>(physSlot) < geom.fretSlots.size()) {
            const double cx = geom.fretSlots[static_cast<std::size_t>(physSlot)].center();
            const double cy = geom.stringY[static_cast<std::size_t>(hoveredFret_->string - 1)];
            painter->setPen(QPen(withAlpha(accentInk_, 0.85f), 1.8));
            painter->setBrush(withAlpha(accent_, 0.18f));
            painter->drawEllipse(QPointF(cx, cy), markerRadius + 1.5, markerRadius + 1.5);
        }
    }
}

void InstrumentView::drawKeyboard(QPainter* painter) const {
    const KeyboardGeometry& geom = keyboardGeometry_;
    if (geom.whiteKeys.empty()) {
        return;
    }

    std::array<const InstrumentNote*, 128> activeByMidi{};
    std::array<const InstrumentNote*, 128> upcomingByMidi{};
    std::array<const InstrumentNote*, 128> otherByMidi{};
    for (const InstrumentNote& note : snapshot_.otherTracks) {
        if (core::isMidi(note.midi) &&
            otherByMidi[static_cast<std::size_t>(note.midi)] == nullptr) {
            otherByMidi[static_cast<std::size_t>(note.midi)] = &note;
        }
    }
    for (const InstrumentNote& note : snapshot_.upcoming) {
        if (core::isMidi(note.midi) &&
            upcomingByMidi[static_cast<std::size_t>(note.midi)] == nullptr) {
            upcomingByMidi[static_cast<std::size_t>(note.midi)] = &note;
        }
    }
    for (const InstrumentNote& note : snapshot_.active) {
        if (core::isMidi(note.midi) &&
            activeByMidi[static_cast<std::size_t>(note.midi)] == nullptr) {
            activeByMidi[static_cast<std::size_t>(note.midi)] = &note;
        }
    }

    const bool darkSurface = surface_.lightnessF() < 0.5f;
    const QColor whiteKeyBase = darkSurface ? surface_.lighter(132) : surface_;
    const QColor blackKeyBase = darkSurface ? QColor(0x0f, 0x0e, 0x13) : QColor(0x28, 0x25, 0x30);
    const QColor keyBorder = lineColour_;
    const QColor blackKeyBorder = darkSurface ? lineColour_.lighter(135) : QColor(0x16, 0x14, 0x1c);

    // Draw white keys first.
    for (const KeyboardKey& key : geom.whiteKeys) {
        const auto m = static_cast<std::size_t>(key.midi);
        const InstrumentNote* activeNote = activeByMidi[m];
        const InstrumentNote* upcomingNote = upcomingByMidi[m];
        const InstrumentNote* otherNote = otherByMidi[m];
        const bool isHovered = hoveredMidi_ == key.midi;

        const QRectF rect(key.rect.x(), key.rect.y() + 1.0, key.rect.width(),
                          std::max(1.0, key.rect.height() - 2.0));
        const QPainterPath shape = bottomRoundedRect(rect, 3.0);

        QColor fill = whiteKeyBase;
        if (activeNote != nullptr) {
            fill = trackHue(activeNote->track);
        } else if (otherNote != nullptr) {
            fill = blendColour(whiteKeyBase, trackHue(otherNote->track), 0.35f);
        } else if (isHovered) {
            fill = blendColour(whiteKeyBase, accent_, 0.18f);
        }

        painter->setPen(QPen(keyBorder, 1.0));
        painter->setBrush(fill);
        painter->drawPath(shape);

        if (activeNote == nullptr && upcomingNote != nullptr) {
            const QColor upHue = trackHue(upcomingNote->track);
            const QRectF inset = rect.adjusted(2.0, 2.0, -2.0, -2.0);
            painter->setPen(QPen(withAlpha(upHue, 0.85f), 1.5, Qt::DashLine));
            painter->setBrush(withAlpha(upHue, 0.14f));
            painter->drawPath(bottomRoundedRect(inset, 2.0));
        }

        const int pc = pitchClassOf(key.midi);
        if (activeNote == nullptr &&
            snapshot_.highlightedPitchClasses[static_cast<std::size_t>(pc)]) {
            const double dotR = std::clamp(rect.width() * 0.18, 2.2, 4.2);
            const QPointF dotPos(rect.center().x(), rect.bottom() - std::max(7.0, dotR * 2.2));
            painter->setPen(Qt::NoPen);
            painter->setBrush(accentInk_);
            painter->drawEllipse(dotPos, dotR, dotR);
        }

        const QRectF lowerZone(rect.left() + 1.0, rect.top() + rect.height() * 0.64,
                               std::max(0.0, rect.width() - 2.0), rect.height() * 0.32);
        if (activeNote != nullptr) {
            const QString badgeText =
                options_.labelMode != InstrumentLabelMode::None
                    ? activeNote->label
                    : instrumentFingerLabel(activeNote->finger, InstrumentViewKind::Keyboard);
            if (!badgeText.isEmpty() && rect.width() >= 12.0) {
                painter->setFont(pixelScaledFont(font_, 10, true));
                painter->setPen(contrastingInk(fill));
                painter->drawText(lowerZone, Qt::AlignCenter, badgeText);
            }
        } else if (key.midi % core::kSemitonesPerOctave == 0 && rect.width() >= 16.0) {
            const int octave = (key.midi / core::kSemitonesPerOctave) - 1;
            painter->setFont(pixelScaledFont(font_, 9, false));
            painter->setPen(inkSoft_);
            painter->drawText(QRectF(rect.left(), rect.bottom() - 16.0, rect.width(), 14.0),
                              Qt::AlignCenter, QStringLiteral("C%1").arg(octave));
        }
    }

    // Draw black keys raised on top.
    for (const KeyboardKey& key : geom.blackKeys) {
        const auto m = static_cast<std::size_t>(key.midi);
        const InstrumentNote* activeNote = activeByMidi[m];
        const InstrumentNote* upcomingNote = upcomingByMidi[m];
        const InstrumentNote* otherNote = otherByMidi[m];
        const bool isHovered = hoveredMidi_ == key.midi;

        const QRectF rect(key.rect.x(), key.rect.y() + 1.0, key.rect.width(),
                          std::max(1.0, key.rect.height() - 1.0));
        const QPainterPath shape = bottomRoundedRect(rect, 2.5);

        QColor fill = blackKeyBase;
        if (activeNote != nullptr) {
            fill = trackHue(activeNote->track);
        } else if (otherNote != nullptr) {
            fill = blendColour(blackKeyBase, trackHue(otherNote->track), 0.45f);
        } else if (isHovered) {
            fill = blendColour(blackKeyBase, accent_, 0.30f);
        }

        painter->setPen(QPen(blackKeyBorder, 1.0));
        painter->setBrush(fill);
        painter->drawPath(shape);

        if (activeNote == nullptr && upcomingNote != nullptr) {
            const QColor upHue = trackHue(upcomingNote->track);
            const QRectF inset = rect.adjusted(1.5, 1.5, -1.5, -1.5);
            painter->setPen(QPen(withAlpha(upHue, 0.90f), 1.4, Qt::DashLine));
            painter->setBrush(withAlpha(upHue, 0.22f));
            painter->drawPath(bottomRoundedRect(inset, 2.0));
        }

        const int pc = pitchClassOf(key.midi);
        if (activeNote == nullptr &&
            snapshot_.highlightedPitchClasses[static_cast<std::size_t>(pc)]) {
            const double dotR = std::clamp(rect.width() * 0.22, 2.0, 3.6);
            const QPointF dotPos(rect.center().x(), rect.bottom() - std::max(5.5, dotR * 2.0));
            painter->setPen(Qt::NoPen);
            painter->setBrush(accentInk_);
            painter->drawEllipse(dotPos, dotR, dotR);
        }

        if (activeNote != nullptr && rect.width() >= 11.0) {
            const QString badgeText =
                options_.labelMode != InstrumentLabelMode::None
                    ? activeNote->label
                    : instrumentFingerLabel(activeNote->finger, InstrumentViewKind::Keyboard);
            if (!badgeText.isEmpty()) {
                painter->setFont(pixelScaledFont(font_, 9, true));
                painter->setPen(contrastingInk(fill));
                painter->drawText(QRectF(rect.left(), rect.bottom() - 22.0, rect.width(), 16.0),
                                  Qt::AlignCenter, badgeText);
            }
        }
    }
}

} // namespace ghostnote::app
