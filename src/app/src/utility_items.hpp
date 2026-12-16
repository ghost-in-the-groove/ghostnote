// SPDX-License-Identifier: AGPL-3.0-or-later
// The utility view's live display (ADR-0449): the stereo correlation before and
// after the utility on one strip, from -1 (opposed) through 0 (unrelated) to
// +1 (the same), as the meters read it. A scene-graph item (ADR-0413,
// section 5) asking the hub for its points only while it shows.
#pragma once

#include "meter_bars_item.hpp"
#include <QColor>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <limits>
#include <optional>

namespace ghostnote::app {

/// Two dots on a strip (QML `UtilityCorrelation`): where the correlation
/// stands after the utility (`point`) and, smaller, before it (`before`, which
/// the QML keeps asked for with MeterAsk). The numbers are the meters' own
/// (audio::MeterReading::correlation).
class UtilityCorrelationItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(UtilityCorrelation)
    Q_PROPERTY(QString before READ before WRITE setBefore NOTIFY pointsChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor afterDot READ afterDot WRITE setAfterDot NOTIFY paletteChanged)
    Q_PROPERTY(QColor beforeDot READ beforeDot WRITE setBeforeDot NOTIFY paletteChanged)
    /// The correlations now, -1 to 1; `lit` while both points are read.
    Q_PROPERTY(double afterNow READ afterNow NOTIFY numbersChanged)
    Q_PROPERTY(double beforeNow READ beforeNow NOTIFY numbersChanged)
    Q_PROPERTY(bool lit READ lit NOTIFY numbersChanged)

public:
    explicit UtilityCorrelationItem(QQuickItem* parent = nullptr);

    [[nodiscard]] QString before() const { return beforeText_; }
    void setBefore(const QString& point);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor afterDot() const { return afterDot_; }
    void setAfterDot(const QColor& colour);
    [[nodiscard]] QColor beforeDot() const { return beforeDot_; }
    void setBeforeDot(const QColor& colour);
    [[nodiscard]] double afterNow() const noexcept { return afterNow_; }
    [[nodiscard]] double beforeNow() const noexcept { return beforeNow_; }
    [[nodiscard]] bool lit() const noexcept { return lit_; }

signals:
    void pointsChanged();
    void paletteChanged();

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QString beforeText_;
    std::optional<audio::MeterPoint> before_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor afterDot_{Qt::white};
    QColor beforeDot_{Qt::gray};
    double afterNow_ = 0.0;
    double beforeNow_ = 0.0;
    bool lit_ = false;
    bool staticDirty_ = true;
};

} // namespace ghostnote::app
