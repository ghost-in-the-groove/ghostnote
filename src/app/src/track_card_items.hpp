// SPDX-License-Identifier: AGPL-3.0-or-later
// The displays of a track's card (ADR-0413, PR 11): the small curve of its
// equalisers and the gain its dynamics take off together, each scene-graph
// geometry (section 5).
#pragma once

#include "meter_bars_item.hpp"
#include "track_card.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstdint>

namespace ghostnote::app {

/// The curve of a card's equalisers (QML `TrackCurve`): a faint 0 dB line,
/// the area the curve raises or lowers and the curve over it, painted again
/// only when the card's curve changes.
class TrackCurveItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(TrackCurve)
    Q_PROPERTY(ghostnote::app::TrackCard* card READ card WRITE setCard NOTIFY cardChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY coloursChanged)
    Q_PROPERTY(QColor curve READ curve WRITE setCurve NOTIFY coloursChanged)
    Q_PROPERTY(QColor area READ area WRITE setArea NOTIFY coloursChanged)

public:
    explicit TrackCurveItem(QQuickItem* parent = nullptr);

    [[nodiscard]] TrackCard* card() const noexcept { return card_; }
    void setCard(TrackCard* card);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor curve() const { return curve_; }
    void setCurve(const QColor& colour);
    [[nodiscard]] QColor area() const { return area_; }
    void setArea(const QColor& colour);
    /// How many times it built its geometry, for the tests.
    [[nodiscard]] std::uint64_t paints() const noexcept { return paints_; }

signals:
    void cardChanged();
    void coloursChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QPointer<TrackCard> card_;
    QMetaObject::Connection connection_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor curve_{Qt::white};
    QColor area_{0xff, 0xff, 0xff, 0x20};
    std::uint64_t paints_ = 0;
};

/// What the effects of a track's chain take off together (QML
/// `ChainReduction`): the sum of each one's deepest reduction, read at the
/// chain's point from the hub while the item shows. `lead` is the effect that
/// reduces most; it keeps the place until another reduces over half a decibel
/// more, so a door on it does not jump about.
class ChainReductionItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(ChainReduction)
    /// The total as it falls, in dB; 0 for none.
    Q_PROPERTY(double reduction READ reduction NOTIFY numbersChanged)
    /// The identifier of the effect that reduces most; 0 until one has.
    Q_PROPERTY(int lead READ lead NOTIFY numbersChanged)

public:
    explicit ChainReductionItem(QQuickItem* parent = nullptr);

    [[nodiscard]] double reduction() const noexcept { return static_cast<double>(shown_); }
    [[nodiscard]] int lead() const noexcept { return lead_; }

    /// The hysteresis of `lead`, in dB.
    static constexpr float kLeadMargin = 0.5f;

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;

private:
    float shown_ = 0.0f;
    int lead_ = 0;
};

} // namespace ghostnote::app
