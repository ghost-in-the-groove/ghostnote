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
        dirty_ = true;
    }
    if (!dirty_) {
        return node;
    }
    dirty_ = false;
    const std::span<const CableRoute> routes =
        board_ ? board_->routes() : std::span<const CableRoute>();
    const CableLook drawn{.mono = colourOf(mono_),
                          .stereo = colourOf(stereo_),
                          .lit = colourOf(lit_),
                          .thickness = static_cast<float>(thickness_),
                          .feather = static_cast<float>(feather_),
                          .stereoGap = static_cast<float>(gap_),
                          .taper = static_cast<float>(taper_)};
    const std::optional<std::size_t> lit =
        litCable_ >= 0 ? std::optional<std::size_t>(static_cast<std::size_t>(litCable_))
                       : std::nullopt;
    if (vertices_.capacity() < cableVertexBound(routes)) {
        vertices_.reserve(cableVertexBound(routes));
    }
    writeCableVertices(vertices_, routes, drawn, lit);
    appendCableMarks(vertices_, routes, drawn, lit);
    QSGGeometry* geometry = node->geometry();
    const auto count = static_cast<int>(vertices_.size());
    if (geometry->vertexCount() != count) {
        geometry->allocate(count);
    }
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
