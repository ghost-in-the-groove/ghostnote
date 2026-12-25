// SPDX-License-Identifier: AGPL-3.0-or-later
// The drawing of an effect without a graph of its own, and the drag on its
// handle (QML `EffectShape`): a scene-graph item (ADR-0413, section 5) whose
// geometry is written again only when the effect's values, the size or a
// colour change. What is dragged is heard at once and written as one undo step
// when let go, as the other effect views do it.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include "effect_editor.hpp"
#include "effect_shape.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QQuickItem>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

class EffectShapeItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(EffectShape)
    Q_PROPERTY(
        ghostnote::app::EffectEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// Instead of an editor's: an effect as it is offered, its `kind` by name and
    /// its `values` (EffectChainEditor::startingPoints()), drawn without a handle.
    Q_PROPERTY(QVariantMap sample READ sample WRITE setSample NOTIFY sampleChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor faint READ faint WRITE setFaint NOTIFY paletteChanged)
    Q_PROPERTY(QColor wave READ wave WRITE setWave NOTIFY paletteChanged)
    Q_PROPERTY(QColor fill READ fill WRITE setFill NOTIFY paletteChanged)
    Q_PROPERTY(double thickness READ thickness WRITE setThickness NOTIFY paletteChanged)
    /// Whether the open effect's kind has a drawing.
    Q_PROPERTY(bool draws READ draws NOTIFY shapeChanged)
    /// The handle: whether there is one, where it stands (shares of the item),
    /// the places its two ways move (-1 for none), the one it is named for, and
    /// the values shown at them.
    Q_PROPERTY(bool handleShown READ handleShown NOTIFY shapeChanged)
    Q_PROPERTY(double handleX READ handleX NOTIFY shapeChanged)
    Q_PROPERTY(double handleY READ handleY NOTIFY shapeChanged)
    Q_PROPERTY(int xPlace READ xPlace NOTIFY shapeChanged)
    Q_PROPERTY(int yPlace READ yPlace NOTIFY shapeChanged)
    Q_PROPERTY(int place READ place NOTIFY shapeChanged)
    Q_PROPERTY(double xValue READ xValue NOTIFY shapeChanged)
    Q_PROPERTY(double yValue READ yValue NOTIFY shapeChanged)
    /// Whether a move is under way: the pointer's, or one the wheel or the keys
    /// have not rested into a step yet. Escape gives it up.
    Q_PROPERTY(bool held READ held NOTIFY heldChanged)

public:
    /// How long after the wheel or a key stops a move is one step.
    static constexpr int kSettleMs = 400;

    explicit EffectShapeItem(QQuickItem* parent = nullptr);

    [[nodiscard]] EffectEditor* editor() const noexcept { return editor_; }
    void setEditor(EffectEditor* editor);
    [[nodiscard]] const QVariantMap& sample() const noexcept { return sample_; }
    void setSample(const QVariantMap& sample);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour) { setColour(grid_, colour); }
    [[nodiscard]] QColor faint() const { return faint_; }
    void setFaint(const QColor& colour) { setColour(faint_, colour); }
    [[nodiscard]] QColor wave() const { return wave_; }
    void setWave(const QColor& colour) { setColour(wave_, colour); }
    [[nodiscard]] QColor fill() const { return fill_; }
    void setFill(const QColor& colour) { setColour(fill_, colour); }
    [[nodiscard]] double thickness() const noexcept { return thickness_; }
    void setThickness(double thickness);

    [[nodiscard]] bool draws() const noexcept { return draws_; }
    [[nodiscard]] bool handleShown() const noexcept { return shape_.handle.has_value(); }
    [[nodiscard]] double handleX() const noexcept;
    [[nodiscard]] double handleY() const noexcept;
    [[nodiscard]] int xPlace() const noexcept;
    [[nodiscard]] int yPlace() const noexcept;
    [[nodiscard]] int place() const noexcept;
    [[nodiscard]] double xValue() const noexcept { return valueAt(xPlace()); }
    [[nodiscard]] double yValue() const noexcept { return valueAt(yPlace()); }
    [[nodiscard]] bool held() const noexcept { return gesture_.has_value(); }

    /// The handle pressed: a drag begins.
    Q_INVOKABLE void grab();
    /// The pointer (dx, dy) pixels from where it pressed.
    Q_INVOKABLE void drag(double dx, double dy, bool fine);
    /// The handle let go: one undo step.
    Q_INVOKABLE void release();
    /// The gesture given up: the song's values heard and drawn again.
    Q_INVOKABLE void cancel();
    /// The wheel or the arrows: notches to the right and up; one step once
    /// they rest kSettleMs.
    Q_INVOKABLE void nudge(double stepsX, double stepsY, bool fine);

signals:
    void editorChanged();
    void sampleChanged();
    void paletteChanged();
    void shapeChanged();
    void heldChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    struct Gesture {
        std::vector<double> from;
        std::vector<double> now;
        std::vector<bool> heard; // previewed, to be ended
        bool settling = false;   // the wheel or keys: committed once they rest
    };

    [[nodiscard]] double valueAt(int place) const noexcept;
    void setColour(QColor& member, const QColor& colour);
    void redraw();
    /// Reads the open effect again, the gesture's values over the song's.
    void sync();
    void rebuild();
    void apply(const std::vector<double>& base, std::span<const core::ParameterValue> changes);
    void commit();
    void stopGesture(bool endPreview);
    void onHistoryStepping();

    QPointer<EffectEditor> editor_;
    QVariantMap sample_;
    std::vector<QMetaObject::Connection> connections_;
    core::EffectKind kind_ = core::EffectKind::Utility;
    bool draws_ = false;
    std::vector<double> values_;
    std::optional<Gesture> gesture_;
    EffectShape shape_;
    QTimer settle_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor faint_{0x80, 0x80, 0x80, 0x60};
    QColor wave_{Qt::white};
    QColor fill_{0xff, 0xff, 0xff, 0x28};
    double thickness_ = 1.75;
    bool dirty_ = true;
};

} // namespace ghostnote::app
