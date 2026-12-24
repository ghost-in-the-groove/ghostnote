// SPDX-License-Identifier: AGPL-3.0-or-later
// All the cables of a rig's board (ADR-0441, section 6; ADR-0413, section 5):
// one scene-graph item with one geometry node, whose vertices (a core and a
// feather of coloured ones for each line, one line for a mono signal and two
// for a stereo one, a mark where two become one) are written over in place from
// the routes of the board's model. The node is made once; the geometry is
// allocated again only when the number of vertices changes. No `Shape`, no
// `Canvas`, no shadow or blur. Nothing in it runs on a timer: it paints again
// when the cables or its look change.
#pragma once

#include "rig_board_drag.hpp"
#include "rig_board_geometry.hpp"
#include "rig_board_model.hpp"
#include <QColor>
#include <QList>
#include <QMetaObject>
#include <QPointer>
#include <QQuickItem>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <vector>

namespace ghostnote::app {

/// The cables of a board (QML `RigCables`).
class RigCablesItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(RigCables)
    Q_PROPERTY(ghostnote::app::RigBoardModel* board READ board WRITE setBoard NOTIFY boardChanged)
    /// The colours of a cable of one line, of two, and of the one a block would
    /// be dropped into.
    Q_PROPERTY(QColor mono READ mono WRITE setMono NOTIFY lookChanged)
    Q_PROPERTY(QColor stereo READ stereo WRITE setStereo NOTIFY lookChanged)
    Q_PROPERTY(QColor lit READ lit WRITE setLit NOTIFY lookChanged)
    /// Pixels: a line's core, the feather beyond it, the gap between a stereo
    /// cable's two lines, and the length over which two lines become one.
    Q_PROPERTY(qreal thickness READ thickness WRITE setThickness NOTIFY lookChanged)
    Q_PROPERTY(qreal feather READ feather WRITE setFeather NOTIFY lookChanged)
    Q_PROPERTY(qreal stereoGap READ stereoGap WRITE setStereoGap NOTIFY lookChanged)
    Q_PROPERTY(qreal taper READ taper WRITE setTaper NOTIFY lookChanged)
    /// The drag in course: the cable it draws is drawn after the board's, and
    /// the cable a block would go into is lit (RigBoardDrag).
    Q_PROPERTY(ghostnote::app::RigBoardDrag* drag READ drag WRITE setDrag NOTIFY dragChanged)
    /// The cable lit, by its place in the board's cables; -1 for none.
    Q_PROPERTY(int litCable READ litCable WRITE setLitCable NOTIFY lookChanged)
    /// How many times the node was made and its vertices written (tests and
    /// the smoke test: the node is made once for the item's life).
    Q_PROPERTY(int nodesMade READ nodesMade)
    Q_PROPERTY(QVariantList paths READ paths NOTIFY pathsChanged)
    Q_PROPERTY(int vertexWrites READ vertexWrites)

public:
    explicit RigCablesItem(QQuickItem* parent = nullptr);

    [[nodiscard]] RigBoardModel* board() const noexcept { return board_; }
    void setBoard(RigBoardModel* board);
    [[nodiscard]] QColor mono() const { return mono_; }
    void setMono(const QColor& colour);
    [[nodiscard]] QColor stereo() const { return stereo_; }
    void setStereo(const QColor& colour);
    [[nodiscard]] QColor lit() const { return lit_; }
    void setLit(const QColor& colour);
    [[nodiscard]] qreal thickness() const noexcept { return thickness_; }
    void setThickness(qreal pixels);
    [[nodiscard]] qreal feather() const noexcept { return feather_; }
    void setFeather(qreal pixels);
    [[nodiscard]] qreal stereoGap() const noexcept { return gap_; }
    void setStereoGap(qreal pixels);
    [[nodiscard]] qreal taper() const noexcept { return taper_; }
    void setTaper(qreal pixels);
    [[nodiscard]] RigBoardDrag* drag() const noexcept { return drag_; }
    void setDrag(RigBoardDrag* drag);
    [[nodiscard]] int litCable() const noexcept { return litCable_; }
    void setLitCable(int cable);
    /// Polylines for Qt Quick's software renderer, which cannot draw custom geometry.
    [[nodiscard]] QVariantList paths() const;
    [[nodiscard]] int nodesMade() const noexcept { return nodesMade_; }
    [[nodiscard]] int vertexWrites() const noexcept { return writes_; }
    /// How many times the geometry was given room; a warm drag gives none.
    [[nodiscard]] int allocations() const noexcept { return allocations_; }

signals:
    void pathsChanged();
    void boardChanged();
    void dragChanged();
    void lookChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

private:
    template <typename Value>
    void look(Value& member, const Value& value);

    QPointer<RigBoardModel> board_;
    QPointer<RigBoardDrag> drag_;
    QMetaObject::Connection connection_;
    QList<QMetaObject::Connection> dragConnections_;
    QColor mono_{0x80, 0x80, 0x80};
    QColor stereo_{0x80, 0x80, 0x80};
    QColor lit_{Qt::white};
    qreal thickness_ = 2.0;
    qreal feather_ = 1.0;
    qreal gap_ = 4.0;
    qreal taper_ = 10.0;
    int litCable_ = -1;
    bool dirty_ = true;
    // Written on the render thread while the interface thread waits.
    std::atomic<int> nodesMade_ = 0;
    std::atomic<int> writes_ = 0;
    std::atomic<int> allocations_ = 0;
    int capacity_ = 0; ///< vertices the node's geometry has room for (render thread)
    std::vector<BoardVertex> vertices_;
    // The board's routes and the cable being dragged, while one is.
    std::vector<CableRoute> routes_;
};

} // namespace ghostnote::app
