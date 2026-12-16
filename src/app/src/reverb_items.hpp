// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb view's displays (ADR-0446): the decay at each frequency, and the
// tail of three bands after the pre-delay. Each a scene-graph item
// (ADR-0413, section 5) whose vertices are written over in place, never a
// QPainter image or a QML shape. Nothing in them runs on a timer: they paint
// again when the editor's curve, their size or their colours change.
#pragma once

#include "reverb_editor.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// A reverb's decay by frequency (QML `ReverbDecay`): the grid, the two
/// crossovers as lines and the curve, from `editor`.
class ReverbDecayItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(ReverbDecay)
    Q_PROPERTY(
        ghostnote::app::ReverbEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor curve READ curve WRITE setCurve NOTIFY paletteChanged)
    Q_PROPERTY(QColor crossover READ crossover WRITE setCrossover NOTIFY paletteChanged)
    Q_PROPERTY(double thickness READ thickness WRITE setThickness NOTIFY paletteChanged)

public:
    explicit ReverbDecayItem(QQuickItem* parent = nullptr);

    [[nodiscard]] ReverbEditor* editor() const noexcept { return editor_; }
    void setEditor(ReverbEditor* editor);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor curve() const { return curve_; }
    void setCurve(const QColor& colour);
    [[nodiscard]] QColor crossover() const { return crossover_; }
    void setCrossover(const QColor& colour);
    [[nodiscard]] double thickness() const noexcept { return thickness_; }
    void setThickness(double thickness);

signals:
    void editorChanged();
    void paletteChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QPointer<ReverbEditor> editor_;
    QMetaObject::Connection connection_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor curve_{Qt::white};
    QColor crossover_{0x80, 0x80, 0x80, 0x80};
    double thickness_ = 1.75;
    bool staticDirty_ = true;
    bool curveDirty_ = true;
};

/// A reverb's tail (QML `ReverbTail`): the level against time, a line for the
/// lows, the middle and the highs, each falling 60 dB in the time its band
/// takes and beginning after the pre-delay, shaded.
class ReverbTailItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(ReverbTail)
    Q_PROPERTY(
        ghostnote::app::ReverbEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor line READ line WRITE setLine NOTIFY paletteChanged)
    Q_PROPERTY(QColor gap READ gap WRITE setGap NOTIFY paletteChanged)

public:
    explicit ReverbTailItem(QQuickItem* parent = nullptr);

    [[nodiscard]] ReverbEditor* editor() const noexcept { return editor_; }
    void setEditor(ReverbEditor* editor);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor line() const { return line_; }
    void setLine(const QColor& colour);
    [[nodiscard]] QColor gap() const { return gap_; }
    void setGap(const QColor& colour);

signals:
    void editorChanged();
    void paletteChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QPointer<ReverbEditor> editor_;
    QMetaObject::Connection connection_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor line_{Qt::white};
    QColor gap_{0x80, 0x80, 0x80, 0x30};
    bool staticDirty_ = true;
    bool linesDirty_ = true;
};

} // namespace ghostnote::app
