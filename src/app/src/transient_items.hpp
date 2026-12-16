// SPDX-License-Identifier: AGPL-3.0-or-later
// The transient shaper view's displays (ADR-0449): the level and its two
// followers scrolling past with the gain the shaper asks for, and the response
// with the live point on it. Each a scene-graph item (ADR-0413, section 5)
// whose vertices are written over in place, asking the window's MeterHub for
// the point before the shaper only while it shows, and having the hub run
// core's followers over that point's frames with the shaper's own values.
#pragma once

#include "meter_bars_item.hpp"
#include "transient_editor.hpp"
#include "transient_geometry.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QtQml/qqmlregistration.h>

#include <optional>

namespace ghostnote::app {

/// What both items share: the shaper's editor, and the followers asked for
/// at their point while they show.
class FollowersItem : public MeterItem {
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(
        ghostnote::app::TransientEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)

public:
    [[nodiscard]] TransientEditor* editor() const noexcept { return editor_; }
    void setEditor(TransientEditor* editor);

signals:
    void editorChanged();

protected:
    explicit FollowersItem(QQuickItem* parent = nullptr);

    /// Hands the hub the shaper's values to run its followers with, for the
    /// point it asks for; none while it does not ask.
    void listen();
    /// The editor's values changed: what is drawn from them is dirty.
    virtual void valuesChanged() {}

private:
    QPointer<TransientEditor> editor_;
    QMetaObject::Connection connection_;
};

/// The level in, the shaper's two followers and the gain it asks for over the
/// last eight seconds (QML `TransientHistory`), the newest at the right edge:
/// the level a faint area, the stretches where the attack and where the
/// sustain act marked between the followers, a line each for the followers, the
/// gain under them. Paused, it keeps what it has.
class TransientHistoryItem : public FollowersItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(TransientHistory)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor peak READ peak WRITE setPeak NOTIFY paletteChanged)
    Q_PROPERTY(QColor fast READ fast WRITE setFast NOTIFY paletteChanged)
    Q_PROPERTY(QColor slow READ slow WRITE setSlow NOTIFY paletteChanged)
    Q_PROPERTY(QColor attackZone READ attackZone WRITE setAttackZone NOTIFY paletteChanged)
    Q_PROPERTY(QColor sustainZone READ sustainZone WRITE setSustainZone NOTIFY paletteChanged)
    Q_PROPERTY(QColor gain READ gain WRITE setGain NOTIFY paletteChanged)
    /// The gain asked for now, in dB; 0 for none (a few times a second).
    Q_PROPERTY(double gainNow READ gainNow NOTIFY numbersChanged)

public:
    explicit TransientHistoryItem(QQuickItem* parent = nullptr);

    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor peak() const { return peak_; }
    void setPeak(const QColor& colour);
    [[nodiscard]] QColor fast() const { return fast_; }
    void setFast(const QColor& colour);
    [[nodiscard]] QColor slow() const { return slow_; }
    void setSlow(const QColor& colour);
    [[nodiscard]] QColor attackZone() const { return attackZone_; }
    void setAttackZone(const QColor& colour);
    [[nodiscard]] QColor sustainZone() const { return sustainZone_; }
    void setSustainZone(const QColor& colour);
    [[nodiscard]] QColor gain() const { return gain_; }
    void setGain(const QColor& colour);
    [[nodiscard]] double gainNow() const noexcept { return gainNow_; }
    /// What it holds, for the tests.
    [[nodiscard]] const FollowerHistory& history() const noexcept { return history_; }

signals:
    void paletteChanged();

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor peak_{0x80, 0x80, 0x80, 0x30};
    QColor fast_{Qt::white};
    QColor slow_{Qt::gray};
    QColor attackZone_{Qt::green};
    QColor sustainZone_{Qt::blue};
    QColor gain_{Qt::white};
    FollowerHistory history_;
    double gainNow_ = 0.0;
    bool staticDirty_ = true;
};

/// A shaper's response (QML `TransientResponse`): the gain for how far the fast
/// follower stands over the slow one, the curve as the shaper's values give it
/// (core::transientGainDb()), and a dot where the followers are now. It builds
/// the grid again only when its size changes, the curve only when the shaper's
/// attack or sustain does; the dot, each tick.
class TransientResponseItem : public FollowersItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(TransientResponse)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor curve READ curve WRITE setCurve NOTIFY paletteChanged)
    Q_PROPERTY(QColor dot READ dot WRITE setDot NOTIFY paletteChanged)
    Q_PROPERTY(double thickness READ thickness WRITE setThickness NOTIFY paletteChanged)
    /// Where the followers stand now: how far apart, and the gain asked for, in
    /// dB; `lit` while a sound is heard.
    Q_PROPERTY(double difference READ difference NOTIFY numbersChanged)
    Q_PROPERTY(double dotGain READ dotGain NOTIFY numbersChanged)
    Q_PROPERTY(bool lit READ lit NOTIFY numbersChanged)

public:
    explicit TransientResponseItem(QQuickItem* parent = nullptr);

    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor curve() const { return curve_; }
    void setCurve(const QColor& colour);
    [[nodiscard]] QColor dot() const { return dot_; }
    void setDot(const QColor& colour);
    [[nodiscard]] double thickness() const noexcept { return thickness_; }
    void setThickness(double thickness);
    [[nodiscard]] double difference() const noexcept { return difference_; }
    [[nodiscard]] double dotGain() const noexcept { return dotGain_; }
    [[nodiscard]] bool lit() const noexcept { return lit_; }

signals:
    void paletteChanged();

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    void valuesChanged() override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor curve_{Qt::white};
    QColor dot_{Qt::white};
    double thickness_ = 1.75;
    double difference_ = 0.0;
    double dotGain_ = 0.0;
    bool lit_ = false;
    bool staticDirty_ = true;
    bool curveDirty_ = true;
};

} // namespace ghostnote::app
