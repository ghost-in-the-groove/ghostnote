// SPDX-License-Identifier: AGPL-3.0-or-later
// The equaliser view's displays (ADR-0424): its curve, a spectrum and a piano,
// each painted as scene-graph geometry from eq_geometry (ADR-0413, section 5),
// vertices written over in place, never QPainter images or QML shapes.
#pragma once

#include "eq_editor.hpp"
#include "meter_bars_item.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstdint>

namespace ghostnote::app {

/// An equaliser's response (QML `EqDisplay`): the grid, the area the bands
/// raise or lower, the chosen band's own, the band a click would add (faint)
/// and the curve heard over them, all from `editor`. It paints again only
/// when what it draws changes (EqEditor::version()).
class EqDisplayItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(EqDisplay)
    Q_PROPERTY(ghostnote::app::EqEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY coloursChanged)
    Q_PROPERTY(QColor curve READ curve WRITE setCurve NOTIFY coloursChanged)
    Q_PROPERTY(QColor area READ area WRITE setArea NOTIFY coloursChanged)
    Q_PROPERTY(QColor band READ band WRITE setBand NOTIFY coloursChanged)
    Q_PROPERTY(QColor ghost READ ghost WRITE setGhost NOTIFY coloursChanged)
    /// The curve's core, in pixels.
    Q_PROPERTY(double thickness READ thickness WRITE setThickness NOTIFY coloursChanged)

public:
    explicit EqDisplayItem(QQuickItem* parent = nullptr);

    [[nodiscard]] EqEditor* editor() const noexcept { return editor_; }
    void setEditor(EqEditor* editor);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor curve() const { return curve_; }
    void setCurve(const QColor& colour);
    [[nodiscard]] QColor area() const { return area_; }
    void setArea(const QColor& colour);
    [[nodiscard]] QColor band() const { return band_; }
    void setBand(const QColor& colour);
    [[nodiscard]] QColor ghost() const { return ghost_; }
    void setGhost(const QColor& colour);
    [[nodiscard]] double thickness() const noexcept { return thickness_; }
    void setThickness(double thickness);
    /// How many times it built its geometry, for the tests and benchmarks.
    [[nodiscard]] std::uint64_t paints() const noexcept { return paints_; }

signals:
    void editorChanged();
    void coloursChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QPointer<EqEditor> editor_;
    QMetaObject::Connection connection_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor curve_{Qt::white};
    QColor area_{0xff, 0xff, 0xff, 0x20};
    QColor band_{0xff, 0xff, 0xff, 0x30};
    QColor ghost_{0xff, 0xff, 0xff, 0x50};
    double thickness_ = 1.5;
    std::uint64_t paints_ = 0;
};

/// A point's spectrum (QML `EqSpectrum`): its third octaves filled from the
/// bottom on the frequency axis of an equaliser's display, falling as meters
/// do. It asks the hub for the spectrum too (MeterItem::spectrum), so that
/// the hub works one out only while a spectrum shows and the song plays.
class EqSpectrumItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(EqSpectrum)

public:
    explicit EqSpectrumItem(QQuickItem* parent = nullptr);

    /// Each band's level as it falls, in dB; for the tests.
    [[nodiscard]] std::span<const float, audio::kSpectrumBands> shown() const noexcept {
        return shown_;
    }

    /// How far a band falls between two of the hub's ticks, in dB.
    static constexpr float kFall = 1.5f;
    /// A band with nothing in it.
    static constexpr float kFloor = -120.0f;

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

private:
    std::array<float, audio::kSpectrumBands> shown_{};
};

/// A piano along an equaliser's frequency axis (QML `EqPiano`): its black
/// keys in `keys` over the item's own white ones (what is behind it), each at
/// its note's frequency.
class EqPianoItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(EqPiano)
    Q_PROPERTY(QColor keys READ keys WRITE setKeys NOTIFY keysChanged)

public:
    explicit EqPianoItem(QQuickItem* parent = nullptr);

    [[nodiscard]] QColor keys() const { return keys_; }
    void setKeys(const QColor& colour);

signals:
    void keysChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QColor keys_{Qt::black};
};

} // namespace ghostnote::app
