// SPDX-License-Identifier: AGPL-3.0-or-later
// The multiband view's display (ADR-0413, ADR-0450): the bands as columns
// between the crossovers over the spectrum behind it, each with its gain as a
// line and the gain reduction its compressor takes off, as the hub reads it,
// hanging from that line; all scene-graph geometry from multiband_geometry.
#pragma once

#include "meter_bars_item.hpp"
#include "multiband_editor.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QtQml/qqmlregistration.h>

#include <cstdint>

namespace ghostnote::app {

/// A multiband's bands (QML `MultibandDisplay`). The reduction of each band is
/// the processor's own (ReductionMeterItem: the point after the chain or a
/// rig, the effect's identifier); the item works out nothing else, and paints
/// again only on a tick of the hub or when the editor's values change.
class MultibandDisplayItem : public ReductionMeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(MultibandDisplay)
    Q_PROPERTY(
        ghostnote::app::MultibandEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY coloursChanged)
    /// The columns of the bands, and of the one picked.
    Q_PROPERTY(QColor region READ region WRITE setRegion NOTIFY coloursChanged)
    Q_PROPERTY(QColor picked READ picked WRITE setPicked NOTIFY coloursChanged)
    Q_PROPERTY(QColor gainLine READ gainLine WRITE setGainLine NOTIFY coloursChanged)
    Q_PROPERTY(QColor taken READ taken WRITE setTaken NOTIFY coloursChanged)
    Q_PROPERTY(QColor crossover READ crossover WRITE setCrossover NOTIFY coloursChanged)

public:
    explicit MultibandDisplayItem(QQuickItem* parent = nullptr);

    [[nodiscard]] MultibandEditor* editor() const noexcept { return editor_; }
    void setEditor(MultibandEditor* editor);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor region() const { return region_; }
    void setRegion(const QColor& colour);
    [[nodiscard]] QColor picked() const { return picked_; }
    void setPicked(const QColor& colour);
    [[nodiscard]] QColor gainLine() const { return gainLine_; }
    void setGainLine(const QColor& colour);
    [[nodiscard]] QColor taken() const { return taken_; }
    void setTaken(const QColor& colour);
    [[nodiscard]] QColor crossover() const { return crossover_; }
    void setCrossover(const QColor& colour);
    /// Band `band`'s reduction as it falls, in dB (0 for none); read after
    /// the `reduction` signal, a few times a second.
    Q_INVOKABLE [[nodiscard]] double reductionOf(int band) const noexcept;
    /// How many times it built its geometry, for the tests and benchmarks.
    [[nodiscard]] std::uint64_t paints() const noexcept { return paints_; }

signals:
    void editorChanged();
    void coloursChanged();

protected:
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QPointer<MultibandEditor> editor_;
    QMetaObject::Connection connection_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor region_{0xff, 0xff, 0xff, 0x10};
    QColor picked_{0xff, 0xff, 0xff, 0x24};
    QColor gainLine_{Qt::white};
    QColor taken_{0xff, 0x80, 0x00, 0x80};
    QColor crossover_{Qt::white};
    std::uint64_t paints_ = 0;
};

} // namespace ghostnote::app
