// SPDX-License-Identifier: AGPL-3.0-or-later
// The delay view's display (ADR-0446): the repeats as bars over the beats of
// the tempo where the caret is, a tick on each for what the cuts leave of its
// highs and its lows. A scene-graph item (ADR-0413, section 5) whose vertices
// are written over in place, never a QPainter image or a QML shape. Nothing
// in it runs on a timer: it paints again when the editor's repeats, its size
// or its colours change.
#pragma once

#include "delay_editor.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// A delay's repeats (QML `DelayRepeats`): the grid of levels and beats, a bar
/// for each repeat (those on the right in ping-pong in their own colour) and
/// the ticks.
class DelayRepeatsItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(DelayRepeats)
    Q_PROPERTY(ghostnote::app::DelayEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(QColor grid READ grid WRITE setGrid NOTIFY paletteChanged)
    Q_PROPERTY(QColor bar READ bar WRITE setBar NOTIFY paletteChanged)
    Q_PROPERTY(QColor rightBar READ rightBar WRITE setRightBar NOTIFY paletteChanged)
    Q_PROPERTY(QColor tick READ tick WRITE setTick NOTIFY paletteChanged)

public:
    explicit DelayRepeatsItem(QQuickItem* parent = nullptr);

    [[nodiscard]] DelayEditor* editor() const noexcept { return editor_; }
    void setEditor(DelayEditor* editor);
    [[nodiscard]] QColor grid() const { return grid_; }
    void setGrid(const QColor& colour);
    [[nodiscard]] QColor bar() const { return bar_; }
    void setBar(const QColor& colour);
    [[nodiscard]] QColor rightBar() const { return rightBar_; }
    void setRightBar(const QColor& colour);
    [[nodiscard]] QColor tick() const { return tick_; }
    void setTick(const QColor& colour);

signals:
    void editorChanged();
    void paletteChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    QPointer<DelayEditor> editor_;
    QMetaObject::Connection connection_;
    QColor grid_{0x80, 0x80, 0x80, 0x40};
    QColor bar_{Qt::white};
    QColor rightBar_{0x80, 0x80, 0x80, 0x80};
    QColor tick_{Qt::white};
    bool dirty_ = true;
};

} // namespace ghostnote::app
