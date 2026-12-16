// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_cables_item.hpp"

#include "geometry_node.hpp"
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>

namespace ghostnote::app {

namespace {

BoardColour colourOf(const QColor& colour) {
    return {.r = static_cast<std::uint8_t>(colour.red()),
            .g = static_cast<std::uint8_t>(colour.green()),
            .b = static_cast<std::uint8_t>(colour.blue()),
            .a = static_cast<std::uint8_t>(colour.alpha())};
}

} // namespace

RigCablesItem::RigCablesItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void RigCablesItem::setBoard(RigBoardModel* board) {
    if (board == board_) {
        return;
    }
    QObject::disconnect(connection_);
    board_ = board;
    if (board_) {
        connection_ = connect(board_, &RigBoardModel::cablesChanged, this, [this] {
            dirty_ = true;
            update();
        });
    }
    dirty_ = true;
    update();
    emit boardChanged();
}

void RigCablesItem::setDrag(RigBoardDrag* drag) {
    if (drag == drag_) {
        return;
    }
    for (const QMetaObject::Connection& connection : std::as_const(dragConnections_)) {
        QObject::disconnect(connection);
    }
    dragConnections_.clear();
    drag_ = drag;
    if (drag_) {
        // The cable being drawn follows the pointer; a lit cable changes only
        // with what the drop would do.
        dragConnections_.append(connect(drag_, &RigBoardDrag::moved, this, [this] {
            if (drag_ && drag_->drawing()) {
                dirty_ = true;
                update();
            }
        }));
        for (const auto signal : {&RigBoardDrag::verdictChanged, &RigBoardDrag::activeChanged}) {
            dragConnections_.append(connect(drag_, signal, this, [this] {
                dirty_ = true;
                update();
            }));
        }
    }
    dirty_ = true;
    update();
    emit dragChanged();
}

// Sets a member of the look and draws again when it changed.
template <typename Value>
void RigCablesItem::look(Value& member, const Value& value) {
    if (member == value) {
        return;
    }
    member = value;
    dirty_ = true;
    update();
    emit lookChanged();
}

void RigCablesItem::setMono(const QColor& colour) {
    look(mono_, colour);
}
void RigCablesItem::setStereo(const QColor& colour) {
    look(stereo_, colour);
}
void RigCablesItem::setLit(const QColor& colour) {
    look(lit_, colour);
}
void RigCablesItem::setThickness(qreal pixels) {
    look(thickness_, pixels);
}
void RigCablesItem::setFeather(qreal pixels) {
    look(feather_, pixels);
}
void RigCablesItem::setStereoGap(qreal pixels) {
    look(gap_, pixels);
}
void RigCablesItem::setTaper(qreal pixels) {
    look(taper_, pixels);
}
void RigCablesItem::setLitCable(int cable) {
    look(litCable_, cable);
}

QSGNode* RigCablesItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    auto* node = static_cast<QSGGeometryNode*>(old);
    if (node == nullptr) {
        node = newGeometryNode(QSGGeometry::DrawTriangleStrip);
        ++nodesMade_;
        capacity_ = 0; // a new node has no room yet
        dirty_ = true;
    }
    if (!dirty_) {
        return node;
    }
    dirty_ = false;
    std::span<const CableRoute> routes = board_ ? board_->routes() : std::span<const CableRoute>();
    const CableLook drawn{.mono = colourOf(mono_),
                          .stereo = colourOf(stereo_),
                          .lit = colourOf(lit_),
                          .thickness = static_cast<float>(thickness_),
                          .feather = static_cast<float>(feather_),
                          .stereoGap = static_cast<float>(gap_),
                          .taper = static_cast<float>(taper_)};
    std::optional<std::size_t> lit =
        litCable_ >= 0 ? std::optional<std::size_t>(static_cast<std::size_t>(litCable_))
                       : std::nullopt;
    if (drag_ && drag_->active()) {
        if (const std::optional<CableRoute> inHand = drag_->route()) {
            // The cable in the hand, after the board's, lit.
            routes_.assign(routes.begin(), routes.end());
            routes_.push_back(*inHand);
            routes = routes_;
            lit = routes_.size() - 1;
        } else if (drag_->lit() >= 0) {
            lit = static_cast<std::size_t>(drag_->lit());
        }
    }
    if (vertices_.capacity() < cableVertexBound(routes)) {
        vertices_.reserve(cableVertexBound(routes));
    }
    writeCableVertices(vertices_, routes, drawn, lit);
    appendCableMarks(vertices_, routes, drawn, lit);
    QSGGeometry* geometry = node->geometry();
    const auto count = static_cast<int>(vertices_.size());
    // The node keeps the room for the most the routes can need; a cable that
    // follows the hand writes more or fewer vertices into it, and only a node
    // with too little room (a new one, or a new cable) is allocated again.
    if (count > capacity_) {
        capacity_ = std::max(count, static_cast<int>(cableVertexBound(routes)));
        geometry->allocate(capacity_);
        ++allocations_;
    }
    geometry->setVertexCount(count);
    if (count > 0) {
        static_assert(sizeof(BoardVertex) == sizeof(QSGGeometry::ColoredPoint2D));
        std::memcpy(geometry->vertexData(), vertices_.data(),
                    vertices_.size() * sizeof(BoardVertex));
    }
    node->markDirty(QSGNode::DirtyGeometry);
    ++writes_;
    return node;
}

} // namespace ghostnote::app
