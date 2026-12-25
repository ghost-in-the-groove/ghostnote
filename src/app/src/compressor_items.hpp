// SPDX-License-Identifier: AGPL-3.0-or-later
// The compressor view's displays (ADR-0442): its transfer curve with the live
// level on it, and the level in, the level out and the gain reduction
// scrolling past. Each a scene-graph item (ADR-0413, section 5) whose
// vertices are written over in place, never a QPainter image or a QML shape,
// and each asking the window's MeterHub for its points only while it shows.
#pragma once

#include "compressor_editor.hpp"
#include "compressor_geometry.hpp"
#include "meter_bars_item.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <limits>
#include <optional>

namespace ghostnote::app {

/// Asks the hub for a point while it shows and paints nothing (QML
/// `MeterAsk`): a display that reads more points than the one it is a
/// MeterItem of keeps the others' meters alive with these.
class MeterAskItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(MeterAsk)

public:
    explicit MeterAskItem(QQuickItem* parent = nullptr);

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
};

/// A compressor's transfer curve (QML `CompressorTransfer`): the grid, the
/// diagonal of no compression, the curve as heard (from `editor`), and a dot
/// on it where the level at its point stands, falling as meters do. `point` is
/// the point before the compressor, as the meters name it. It builds its grid
/// again only when its size or the output's top changes, the curve only when
/// the editor's does; the dot, each tick.
class CompressorTransferItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(CompressorTransfer)
    Q_PROPERTY(
        ghostnote::app::CompressorEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor curve READ curve WRITE setCurve NOTIFY paletteChanged)
    Q_PROPERTY(QColor dot READ dot WRITE setDot NOTIFY paletteChanged)
    /// The level at the point as it falls, in dB; -inf for none.
    Q_PROPERTY(double level READ level NOTIFY numbersChanged)
    Q_PROPERTY(double thickness READ thickness WRITE setThickness NOTIFY paletteChanged)

public:
    explicit CompressorTransferItem(QQuickItem* parent = nullptr);

    [[nodiscard]] CompressorEditor* editor() const noexcept { return editor_; }
    void setEditor(CompressorEditor* editor);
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
    QPointer<CompressorEditor> editor_;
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

/// The levels in and out and the gain reduction of a compressor over the last
/// eight seconds (QML `CompressorHistory`), the newest at the right edge: the
/// level in a faint area, the level out a filled area with a line along its
/// top, the gain reduction hanging from the top. `point` is the point after
/// the chain (its reading carries the gain reduction of effect `effectId`);
/// `before` and `after` are the points inside the chain at the effect, which
/// the QML keeps asked for with MeterAsk. Each tick it pushes one reading and
/// writes the geometry again; paused, it keeps what it has.
class CompressorHistoryItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(CompressorHistory)
    Q_PROPERTY(int effectId READ effectId WRITE setEffectId NOTIFY effectIdChanged)
    Q_PROPERTY(QString before READ before WRITE setBefore NOTIFY pointsChanged)
    Q_PROPERTY(QString after READ after WRITE setAfter NOTIFY pointsChanged)
    /// The threshold to mark across the level, in dB; NaN for none.
    Q_PROPERTY(double threshold READ threshold WRITE setThreshold NOTIFY thresholdChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor input READ input WRITE setInput NOTIFY paletteChanged)
    Q_PROPERTY(QColor output READ output WRITE setOutput NOTIFY paletteChanged)
    Q_PROPERTY(QColor outputLine READ outputLine WRITE setOutputLine NOTIFY paletteChanged)
    Q_PROPERTY(QColor reduction READ reduction WRITE setReduction NOTIFY paletteChanged)
    Q_PROPERTY(QColor mark READ mark WRITE setMark NOTIFY paletteChanged)
    /// Whose work on four notes shows until something plays: a compressor's or a
    /// limiter's editor.
    Q_PROPERTY(ghostnote::app::HandleEditorBase* example READ example WRITE setExample NOTIFY
                   exampleChanged)
    Q_PROPERTY(bool exampleShown READ exampleShown NOTIFY exampleShownChanged)
    /// The reduction now, in dB, as it falls; 0 for none (a few times a second).
    Q_PROPERTY(double reductionNow READ reductionNow NOTIFY numbersChanged)

public:
    explicit CompressorHistoryItem(QQuickItem* parent = nullptr);

    [[nodiscard]] int effectId() const noexcept { return effectId_; }
    void setEffectId(int id);
    [[nodiscard]] QString before() const { return beforeText_; }
    void setBefore(const QString& point);
    [[nodiscard]] QString after() const { return afterText_; }
    void setAfter(const QString& point);
    [[nodiscard]] double threshold() const noexcept { return threshold_; }
    void setThreshold(double threshold);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor input() const { return input_; }
    void setInput(const QColor& colour);
    [[nodiscard]] QColor output() const { return output_; }
    void setOutput(const QColor& colour);
    [[nodiscard]] QColor outputLine() const { return outputLine_; }
    void setOutputLine(const QColor& colour);
    [[nodiscard]] QColor reduction() const { return reduction_; }
    void setReduction(const QColor& colour);
    [[nodiscard]] QColor mark() const { return mark_; }
    void setMark(const QColor& colour);
    [[nodiscard]] double reductionNow() const noexcept { return reductionNow_; }
    [[nodiscard]] HandleEditorBase* example() const noexcept { return example_; }
    void setExample(HandleEditorBase* editor);
    [[nodiscard]] bool exampleShown() const noexcept {
        return example_ != nullptr && history_.size() == 0;
    }
    /// What it holds, for the tests.
    [[nodiscard]] const LevelHistory& history() const noexcept { return history_; }

signals:
    void exampleChanged();
    void exampleShownChanged();
    void effectIdChanged();
    void pointsChanged();
    void thresholdChanged();
    void paletteChanged();

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    void forget();
    void exampleAgain();

    int effectId_ = 0;
    QString beforeText_;
    QString afterText_;
    std::optional<audio::MeterPoint> before_;
    std::optional<audio::MeterPoint> after_;
    double threshold_ = std::numeric_limits<double>::quiet_NaN();
    bool staticDirty_ = true;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor input_{0x80, 0x80, 0x80, 0x30};
    QColor output_{Qt::white};
    QColor outputLine_{Qt::white};
    QColor reduction_{Qt::red};
    QColor mark_{Qt::white};
    LevelHistory history_;
    double reductionNow_ = 0.0;
    QPointer<HandleEditorBase> example_;
    QMetaObject::Connection exampleConnection_;
    LevelHistory exampleHistory_;
    bool exampleDirty_ = false;
};

} // namespace ghostnote::app
