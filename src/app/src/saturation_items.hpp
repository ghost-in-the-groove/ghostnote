// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation view's displays (ADR-0444): its transfer curve with the live
// level on it, and the harmonics a sine at the present level comes out with.
// Each a scene-graph item (ADR-0413, section 5) whose vertices are written
// over in place, never a QPainter image or a QML shape; the transfer display
// asks the window's MeterHub for its point only while it shows.
#pragma once

#include "meter_bars_item.hpp"
#include "saturation_editor.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include <limits>

namespace ghostnote::app {

/// A saturation's transfer curve (QML `SaturationTransfer`): the grid, the
/// diagonal of no saturation, the curve as heard (from `editor`), and the live
/// level on it: a dot at the level and at its opposite, with a line from each
/// to the axes, falling as meters do. `point` is the point before the
/// saturation, as the meters name it. It builds its grid again only when its
/// size or the output's top changes, the curve only when the editor's does;
/// the dots, each tick. It tells the editor the level a few times a second,
/// for the harmonics.
class SaturationTransferItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(SaturationTransfer)
    Q_PROPERTY(
        ghostnote::app::SaturationEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor curve READ curve WRITE setCurve NOTIFY paletteChanged)
    Q_PROPERTY(QColor dot READ dot WRITE setDot NOTIFY paletteChanged)
    /// The level at the point as it falls, in dB; -inf for none.
    Q_PROPERTY(double level READ level NOTIFY numbersChanged)
    Q_PROPERTY(double thickness READ thickness WRITE setThickness NOTIFY paletteChanged)

public:
    explicit SaturationTransferItem(QQuickItem* parent = nullptr);

    [[nodiscard]] SaturationEditor* editor() const noexcept { return editor_; }
    void setEditor(SaturationEditor* editor);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor curve() const { return curve_; }
    void setCurve(const QColor& colour);
    [[nodiscard]] QColor dot() const { return dot_; }
    void setDot(const QColor& colour);
    [[nodiscard]] double thickness() const noexcept { return thickness_; }
    void setThickness(double thickness);
    [[nodiscard]] double level() const noexcept { return shown_; }

    /// A level with nothing in it, in dB.
    static constexpr double kNothing = -std::numeric_limits<double>::infinity();

signals:
    void editorChanged();
    void paletteChanged();

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QPointer<SaturationEditor> editor_;
    QMetaObject::Connection connection_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor curve_{Qt::white};
    QColor dot_{Qt::white};
    double thickness_ = 1.75;
    double shown_ = kNothing;
    bool staticDirty_ = true;
    bool curveDirty_ = true;
    double builtTop_ = -1.0;
};

/// The harmonics of a sine through a saturation as bars (QML
/// `SaturationHarmonics`): the first the fundamental, in a paler colour, the
/// others in the curve's, up a scale of dB full scale (HarmonicScale). Painted
/// again only when the editor's harmonics change; nothing runs while hidden.
class SaturationHarmonicsItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(SaturationHarmonics)
    Q_PROPERTY(
        ghostnote::app::SaturationEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor bar READ bar WRITE setBar NOTIFY paletteChanged)
    Q_PROPERTY(QColor fundamental READ fundamental WRITE setFundamental NOTIFY paletteChanged)

public:
    explicit SaturationHarmonicsItem(QQuickItem* parent = nullptr);

    [[nodiscard]] SaturationEditor* editor() const noexcept { return editor_; }
    void setEditor(SaturationEditor* editor);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor bar() const { return bar_; }
    void setBar(const QColor& colour);
    [[nodiscard]] QColor fundamental() const { return fundamental_; }
    void setFundamental(const QColor& colour);

signals:
    void editorChanged();
    void paletteChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QPointer<SaturationEditor> editor_;
    QMetaObject::Connection connection_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor bar_{Qt::white};
    QColor fundamental_{0x80, 0x80, 0x80, 0x80};
    bool staticDirty_ = true;
    bool barsDirty_ = true;
};

} // namespace ghostnote::app
