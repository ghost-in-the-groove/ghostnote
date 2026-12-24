// SPDX-License-Identifier: AGPL-3.0-or-later
#include "note_ink_item.hpp"

#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/display_list.hpp>

#include "score_painter.hpp"
#include <QPainter>
#include <QQuickWindow>

#include <algorithm>
#include <cmath>
#include <ranges>

namespace ghostnote::app {

namespace {

constexpr double kChipHeight = 1.5; // in staff spaces, as a caret's cell
constexpr double kChipWidth = 1.6;
constexpr double kChipAir = 0.3; // at each side of a long number
constexpr double kReachX = 1.4;  // a head may stand at either side of its stem
constexpr double kReachY = 0.3;

} // namespace

NoteInkItem::NoteInkItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    connect(this, &NoteInkItem::inkChanged, this, [this] { update(); });
}

void NoteInkItem::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_) {
        document_->disconnect(this);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::layoutChanged, this, [this] { update(); });
    }
    emit inkChanged();
}

void NoteInkItem::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemSceneChange) {
        if (style_) {
            style_->disconnect(this);
        }
        style_ = value.window != nullptr ? ScoreStyleSettings::forWindow(value.window) : nullptr;
        if (style_) {
            connect(style_, &ScoreStyleSettings::changed, this, [this] { update(); });
        }
    }
}

void NoteInkItem::paint(QPainter* painter) {
    const auto page = document_ ? document_->page(page_) : nullptr;
    const notation::EngravingFont* font = ScoreDocument::musicFont();
    if (!page || font == nullptr || area_.isEmpty() || width() <= 0.0) {
        return;
    }
    const QPointF centre = area_.center();
    // The item of `items` drawn nearest to the centre, if it is there.
    const auto nearest = [&centre](const auto& items, notation::Role role, const auto& ink) {
        const std::ranges::range_value_t<decltype(items)>* found = nullptr;
        double best = kReachX;
        for (const auto& item : items) {
            if (item.role != role || std::abs(item.origin.y - centre.y()) > 1.5) {
                continue;
            }
            const notation::Rect box = ink(item);
            const double across = std::abs(box.x + box.width / 2 - centre.x());
            if (across < best && std::abs(box.y + box.height / 2 - centre.y()) < kReachY) {
                best = across;
                found = &item;
            }
        }
        return found;
    };
    const double scale = width() / area_.width();
    notation::DisplayList lit;
    if (const auto* fret =
            nearest(page->texts, notation::Role::FretNumber,
                    [](const notation::TextItem& text) { return notation::textInk(text); })) {
        const notation::Rect ink = notation::textInk(*fret);
        const double wide = std::max(kChipWidth, ink.width + 2 * kChipAir);
        const QRectF chip(ink.x + (ink.width - wide) / 2 - area_.x(),
                          ink.y + (ink.height - kChipHeight) / 2 - area_.y(), wide, kChipHeight);
        painter->setPen(Qt::NoPen);
        painter->setBrush(colour_);
        painter->drawRoundedRect(
            QRectF(chip.x() * scale, chip.y() * scale, chip.width() * scale, chip.height() * scale),
            0.4 * scale, 0.4 * scale);
        lit.texts.push_back(*fret);
        lit.texts.back().knockout = false;
    } else if (const auto* head = nearest(page->glyphs, notation::Role::Notehead,
                                          [font](const notation::GlyphItem& glyph) {
                                              return notation::glyphInk(glyph, *font);
                                          })) {
        lit.glyphs.push_back(*head);
    } else {
        return;
    }
    notation::shiftDisplayList(lit, -area_.x(), -area_.y());
    const ScoreColours colours{.paper = colour_, .ink = lit.texts.empty() ? colour_ : text_};
    ScoreDocument::painter().paint(*painter, lit, scale, colours,
                                   style_ ? style_->style() : notation::ScoreStyle{});
}

} // namespace ghostnote::app
