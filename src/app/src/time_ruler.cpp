// SPDX-License-Identifier: AGPL-3.0-or-later
#include "time_ruler.hpp"

#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include <QFontMetricsF>
#include <QPainter>
#include <QPen>
#include <QQuickWindow>
#include <QSGFlatColorMaterial>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QString>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

namespace ghostnote::app {

namespace {

std::atomic<int> rulerPaints{0};

// A line `x` pixels in, on the middle of a device pixel, so that it stays one
// pixel wide.
float onPixel(float x, qreal ratio) {
    return static_cast<float>((std::floor(static_cast<qreal>(x) * ratio) + 0.5) / ratio);
}

// A node drawing lines in one colour, made empty.
QSGGeometryNode* lines() {
    auto* node = new QSGGeometryNode;
    auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 0);
    geometry->setDrawingMode(QSGGeometry::DrawLines);
    geometry->setLineWidth(1.0f);
    node->setGeometry(geometry);
    node->setMaterial(new QSGFlatColorMaterial);
    node->setFlags(QSGNode::OwnsGeometry | QSGNode::OwnsMaterial);
    return node;
}

} // namespace

// ---- ScoreTimeAxis ----------------------------------------------------------

ScoreTimeAxis::ScoreTimeAxis(QObject* parent) : TimeAxis(parent) {}

void ScoreTimeAxis::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_ != nullptr) {
        // A new sequence moves the measures; an edit that plays as before may
        // still give the sequence a newer song, a section renamed.
        connect(document_, &ScoreDocument::sequenceChanged, this, &ScoreTimeAxis::takeSequence);
        connect(document_, &ScoreDocument::songChanged, this, &ScoreTimeAxis::takeSequence);
    }
    takeSequence();
    emit documentChanged();
}

void ScoreTimeAxis::takeSequence() {
    if (document_ == nullptr) {
        setSequence(nullptr, nullptr);
        return;
    }
    setSequence(document_->sequence(), document_->sequenceSong());
}

// ---- TimeRuler --------------------------------------------------------------

TimeRuler::TimeRuler(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void TimeRuler::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::marksChanged, this, [this] { update(); });
        // Another song may number more measures, or name a section anew.
        connect(axis_, &TimeAxis::timeChanged, this, [this] {
            if (!measureNumbers()) {
                update();
            }
        });
        measureNumbers();
    }
    update();
    emit axisChanged();
}

void TimeRuler::setInk(const QColor& colour) {
    if (colour != ink_) {
        ink_ = colour;
        update();
        emit coloursChanged();
    }
}

void TimeRuler::setTick(const QColor& colour) {
    if (colour != tick_) {
        tick_ = colour;
        update();
        emit coloursChanged();
    }
}

void TimeRuler::setSection(const QColor& colour) {
    if (colour != section_) {
        section_ = colour;
        update();
        emit coloursChanged();
    }
}

void TimeRuler::setFont(const QFont& font) {
    if (font != font_) {
        font_ = font;
        metrics_ = QFontMetricsF(font_);
        measureNumbers();
        update();
        emit coloursChanged();
    }
}

int TimeRuler::paints() {
    return rulerPaints.load();
}

bool TimeRuler::measureNumbers() {
    if (axis_ == nullptr) {
        return false;
    }
    // A number as wide as the song's last, and room around it.
    const std::shared_ptr<const core::Song>& song = axis_->song();
    const double before = axis_->numberRoom();
    const double needed =
        metrics_.horizontalAdvance(QString::number(song ? song->measureCount() : 1)) + 10.0;
    axis_->setNumberRoom(needed);
    return needed != before;
}

void TimeRuler::paint(QPainter* painter) {
    rulerPaints.fetch_add(1);
    if (axis_ == nullptr || !axis_->song() || axis_->marks().empty()) {
        emit painted();
        return;
    }
    const core::Song& song = *axis_->song();
    const std::vector<TimeMark>& shown = axis_->marks();
    painter->setFont(font_);
    const QPen tickPen(tick_, 1.0);
    const QPen sectionPen(section_, 2.0);
    const qreal bottom = height();
    // Measures reach from the middle down; beats are short ticks.
    const qreal measureTop = std::round(bottom * 0.45);
    const qreal beatTop = bottom - 5.0;
    for (std::size_t index = 0; index < shown.size(); ++index) {
        const TimeMark& mark = shown[index];
        const qreal x = std::floor(static_cast<qreal>(mark.x)) + 0.5;
        painter->setPen(tickPen);
        painter->drawLine(QPointF(x, mark.beat == 0 ? measureTop : beatTop), QPointF(x, bottom));
        if (mark.beat != 0) {
            continue;
        }
        if (mark.numbered) {
            painter->setPen(ink_);
            painter->drawText(QPointF(x + 3.0, bottom - 4.0), QString::number(mark.measure + 1));
        }
        if (mark.section) {
            // Its name runs to the next section, or to the edge.
            qreal room = width() - x - 6.0;
            for (std::size_t next = index + 1; next < shown.size(); ++next) {
                if (shown[next].section) {
                    room = static_cast<qreal>(shown[next].x) - x - 6.0;
                    break;
                }
            }
            painter->setPen(sectionPen);
            painter->drawLine(QPointF(x + 0.5, 1.0), QPointF(x + 0.5, measureTop));
            const QString name = QString::fromStdString(song.measureHeader(mark.measure).section);
            painter->drawText(QPointF(x + 5.0, metrics_.ascent() + 1.0),
                              metrics_.elidedText(name, Qt::ElideRight, std::max(0.0, room)));
        }
    }
    emit painted();
}

// ---- TimeGrid ---------------------------------------------------------------

TimeGrid::TimeGrid(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void TimeGrid::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::marksChanged, this, [this] {
            update();
            emit drawn();
        });
    }
    update();
    emit axisChanged();
    emit drawn();
}

void TimeGrid::setMeasureLine(const QColor& colour) {
    if (colour != measureLine_) {
        measureLine_ = colour;
        update();
        emit coloursChanged();
    }
}

void TimeGrid::setBeatLine(const QColor& colour) {
    if (colour != beatLine_) {
        beatLine_ = colour;
        update();
        emit coloursChanged();
    }
}

int TimeGrid::lineCount() const {
    return axis_ != nullptr ? static_cast<int>(axis_->marks().size()) : 0;
}

void TimeGrid::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

QSGNode* TimeGrid::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        root->appendChildNode(lines()); // the measures
        root->appendChildNode(lines()); // their beats
    }
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const auto bottom = static_cast<float>(height());
    const std::vector<TimeMark> none;
    const std::vector<TimeMark>& shown = axis_ != nullptr ? axis_->marks() : none;
    int measures = 0;
    for (const TimeMark& mark : shown) {
        measures += mark.beat == 0 ? 1 : 0;
    }
    const int beats = static_cast<int>(shown.size()) - measures;
    const std::array colours{measureLine_, beatLine_};
    const std::array counts{measures, beats};
    for (int which = 0; which < 2; ++which) {
        auto* node = static_cast<QSGGeometryNode*>(root->childAtIndex(which));
        QSGGeometry* geometry = node->geometry();
        geometry->allocate(2 * counts.at(static_cast<std::size_t>(which)));
        QSGGeometry::Point2D* point = geometry->vertexDataAsPoint2D();
        for (const TimeMark& mark : shown) {
            if ((mark.beat == 0) != (which == 0)) {
                continue;
            }
            const float x = onPixel(mark.x, ratio);
            (point++)->set(x, 0.0f);
            (point++)->set(x, bottom);
        }
        auto* material = static_cast<QSGFlatColorMaterial*>(node->material());
        if (material->color() != colours.at(static_cast<std::size_t>(which))) {
            material->setColor(colours.at(static_cast<std::size_t>(which)));
            node->markDirty(QSGNode::DirtyMaterial);
        }
        node->markDirty(QSGNode::DirtyGeometry);
    }
    return root;
}

} // namespace ghostnote::app
