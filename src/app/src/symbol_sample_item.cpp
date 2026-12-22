// SPDX-License-Identifier: AGPL-3.0-or-later
#include "symbol_sample_item.hpp"

#include "score_document.hpp"
#include <QPainter>

#include <algorithm>

namespace ghostnote::app {

SymbolSampleItem::SymbolSampleItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void SymbolSampleItem::set(QString& member, const QString& value) {
    if (member != value) {
        member = value;
        sample_.reset();
        update();
        emit sampleChanged();
    }
}

void SymbolSampleItem::set(QColor& member, const QColor& value) {
    if (member != value) {
        member = value;
        update();
        emit coloursChanged();
    }
}

void SymbolSampleItem::setSymbol(const QString& symbol) {
    set(symbol_, symbol);
}
void SymbolSampleItem::setDrawing(const QString& drawing) {
    set(drawing_, drawing);
}
void SymbolSampleItem::setDrawings(const QString& drawings) {
    set(drawings_, drawings);
}
void SymbolSampleItem::setPaper(const QColor& paper) {
    set(inks_.paper, paper);
}
void SymbolSampleItem::setInk(const QColor& ink) {
    set(inks_.ink, ink);
}
void SymbolSampleItem::setStaff(const QColor& staff) {
    set(inks_.staff, staff);
}

void SymbolSampleItem::setColours(const QString& colours) {
    if (colours_ != colours) {
        colours_ = colours;
        inks_.symbols = notation::SymbolColours::parse(colours.toStdString())
                            .value_or(notation::SymbolColours{});
        update();
        emit coloursChanged();
    }
}

void SymbolSampleItem::paint(QPainter* painter) {
    const notation::EngravingFont* font = ScoreDocument::musicFont();
    if (font == nullptr || width() <= 0.0 || height() <= 0.0) {
        return;
    }
    if (!sample_) {
        auto drawn = notation::SymbolDrawings::parse(drawings_.toStdString())
                         .value_or(notation::SymbolDrawings{});
        if (!drawing_.isEmpty()) {
            (void)drawn.choose(symbol_.toStdString(), drawing_.toStdString());
        }
        sample_ = symbolSample(symbol_.toStdString(), drawn, *font);
    }
    const notation::DisplayList& list = sample_->list;
    const double wide = sample_->right - sample_->left;
    const double high = list.bottom - list.top;
    if (wide <= 0.0 || high <= 0.0) {
        return;
    }
    const double scale = std::min(width() / wide, height() / high);
    painter->fillRect(QRectF(0.0, 0.0, width(), height()), inks_.paper);
    // The lines go on to both sides of a sample narrower than the item.
    const double spare = (width() - wide * scale) / 2;
    painter->setPen(Qt::NoPen);
    painter->setBrush(inks_.staff.isValid() ? inks_.staff : inks_.ink);
    const double top = (height() - high * scale) / 2 - list.top * scale;
    for (const notation::LineItem& line : list.lines) {
        if (line.role == notation::Role::StaffLine) {
            painter->drawRect(QRectF(0.0, top + (line.from.y - line.thickness / 2) * scale, width(),
                                     line.thickness * scale));
        }
    }
    painter->setClipRect(QRectF(spare, 0.0, wide * scale, height()));
    painter->translate(spare - sample_->left * scale, top);
    ScoreDocument::painter().paint(*painter, list, scale, inks_);
}

} // namespace ghostnote::app
