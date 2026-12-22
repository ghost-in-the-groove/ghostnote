// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_page.hpp"

#include "when_done.hpp"
#include <QFuture>
#include <QQuickWindow>
#include <QRectF>
#include <QSGImageNode>
#include <QSGTexture>
#include <QSize>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <exception>
#include <memory>
#include <utility>

namespace ghostnote::app {

namespace {

// How long the size must stay put before the page is painted again.
constexpr int kSettleMilliseconds = 120;
// The largest texture painted, in device pixels: past it a page is painted at
// a lower resolution and stretched (tiles would lift this limit).
constexpr double kMaxSide = 8192.0;
constexpr double kMaxPixels = 32.0 * 1024 * 1024;

std::atomic<int> paints{0};
std::atomic<int> kept{0};
std::atomic<int> painting{0};
std::atomic<int> activePaints{0};

} // namespace

ScorePage::ScorePage(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
    followStyle(window());
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMilliseconds);
    connect(&settle_, &QTimer::timeout, this, &ScorePage::repaint);
}

int ScorePage::paintCount() {
    return paints.load();
}

int ScorePage::keptCount() {
    return kept.load();
}

int ScorePage::paintingCount() {
    return painting.load();
}

int ScorePage::activePaintCount() {
    return activePaints.load();
}

// A page deleted while a worker paints it cancels its ticket and never hears
// back from the paint.
ScorePage::~ScorePage() {
    cancelActive();
    const int outstanding = (running_ ? 1 : 0) + (pending_ ? 1 : 0);
    if (outstanding != 0) {
        painting -= outstanding;
    }
}

void ScorePage::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::layoutChanged, this, &ScorePage::repaint);
    }
    emit documentChanged();
    repaint();
}

void ScorePage::setPaper(const QColor& paper) {
    if (paper == colours_.paper) {
        return;
    }
    colours_.paper = paper;
    emit coloursChanged();
    repaint();
}

void ScorePage::setInk(const QColor& ink) {
    if (ink == colours_.ink) {
        return;
    }
    colours_.ink = ink;
    emit coloursChanged();
    repaint();
}

void ScorePage::setStaff(const QColor& staff) {
    if (staff == colours_.staff) {
        return;
    }
    colours_.staff = staff;
    emit coloursChanged();
    repaint();
}

void ScorePage::setActiveVoice(int voice) {
    if (voice == colours_.activeVoice) {
        return;
    }
    colours_.activeVoice = voice;
    emit coloursChanged();
    repaint();
}

QList<QColor> ScorePage::voiceInks() const {
    QList<QColor> inks;
    for (const QColor& ink : colours_.voiceInks) {
        if (ink.isValid()) {
            inks.append(ink);
        }
    }
    return inks;
}

void ScorePage::setVoiceInks(const QList<QColor>& inks) {
    std::array<QColor, 3> voices{};
    for (std::size_t at = 0; at < voices.size() && at < static_cast<std::size_t>(inks.size());
         ++at) {
        voices[at] = inks[static_cast<qsizetype>(at)];
    }
    if (voices == colours_.voiceInks) {
        return;
    }
    colours_.voiceInks = voices;
    emit coloursChanged();
    repaint();
}

void ScorePage::setTriedInk(const QColor& ink) {
    if (ink == colours_.tried) {
        return;
    }
    colours_.tried = ink;
    emit coloursChanged();
    repaint();
}

void ScorePage::setMeasureNumbers(bool painted) {
    if (painted == colours_.measureNumbers) {
        return;
    }
    colours_.measureNumbers = painted;
    emit coloursChanged();
    repaint();
}

void ScorePage::setIndex(int index) {
    if (index == index_) {
        return;
    }
    index_ = index;
    emit indexChanged();
    repaint();
}

void ScorePage::setBand(int band) {
    if (band == band_) {
        return;
    }
    band_ = band;
    emit bandChanged();
    repaint();
}

std::shared_ptr<const notation::DisplayList> ScorePage::shownList() {
    if (band_ < 0) {
        cut_.reset();
        return document_->page(index_);
    }
    cut_ = document_->bands(index_);
    if (!cut_ || std::cmp_greater_equal(band_, cut_->bands.size())) {
        return nullptr;
    }
    return cut_->bands[static_cast<std::size_t>(band_)].list;
}

void ScorePage::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        schedule();
    }
}

// Made by QML, it paints once its properties are all set: set one by one,
// each would start a paint of its own, the first of the whole page before its
// band is set.
void ScorePage::componentComplete() {
    QQuickItem::componentComplete();
    repaint();
}

// ItemSceneChange is dispatched virtually, so destruction of the QQuickItem
// base cannot call back into an already destroyed styleSettings_ member.
void ScorePage::followStyle(QQuickWindow* target) {
    if (styleSettings_) {
        disconnect(styleSettings_, nullptr, this, nullptr);
    }
    styleSettings_ = ScoreStyleSettings::forWindow(target);
    if (styleSettings_) {
        connect(styleSettings_, &ScoreStyleSettings::changed, this, &ScorePage::repaint);
    }
}

void ScorePage::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickItem::itemChange(change, value);
    if (change == ItemSceneChange) {
        followStyle(value.window);
    }
    if (change == ItemDevicePixelRatioHasChanged ||
        (change == ItemSceneChange && value.window != nullptr)) {
        schedule();
    }
}

// Before the first paint, paint now; afterwards, or while the first paint is
// on its way, wait for the size to settle, the texture drawn meanwhile in its
// shape. The view zooms over a few frames, and a paint started at each would
// be thrown away for the next: a page coming into view would show nothing,
// and a note typed meanwhile would not be seen, until the zoom stopped.
void ScorePage::schedule() {
    if (painted_ || running_ || pending_) {
        settle_.start();
    } else {
        repaint();
    }
}

void ScorePage::cancelActive() {
    ++ticket_;
    if (activeTicket_) {
        activeTicket_->store(ticket_, std::memory_order_release);
    }
}

void ScorePage::setPending(bool next) {
    if (pending_ == next) {
        return;
    }
    pending_ = next;
    painting += next ? 1 : -1;
}

void ScorePage::repaint() {
    settle_.stop();
    // A page out of any window shows nothing: when the page count changes the
    // old pages leave the scene before they are deleted, and they still hear
    // the relayout. One that comes into a window paints then (itemChange()).
    if (!isComponentComplete() || document_ == nullptr || window() == nullptr || width() <= 0.0 ||
        height() <= 0.0) {
        if (document_ == nullptr || running_ || pending_) {
            cancelActive();
            setPending(false);
            shown_.reset();
            cut_.reset();
        }
        return;
    }
    auto page = shownList();
    if (!page || page->width <= 0.0) {
        cancelActive();
        setPending(false);
        shown_.reset();
        cut_.reset();
        return;
    }
    const double ratio = window()->effectiveDevicePixelRatio();
    double scale = width() / page->width;
    const double side = std::max(page->width, page->bottom - page->top) * scale * ratio;
    const double pixels = page->width * (page->bottom - page->top) * scale * scale * ratio * ratio;
    scale *= std::min({1.0, kMaxSide / side, std::sqrt(kMaxPixels / pixels)});
    ScoreColours effective = colours_;
    if (effective.activeVoice >= 1 && effective.activeVoice <= 4) {
        const std::uint8_t activeBit = static_cast<std::uint8_t>(1U << (effective.activeVoice - 1));
        if ((page->voiceMask & ~activeBit) == 0) {
            effective.activeVoice = 0;
        }
    }
    // A page of voice 1 alone has nothing to colour: it keeps its texture
    // when the voices' inks come and go.
    if ((page->voiceMask & 0b1110U) == 0) {
        effective.voiceInks = {};
    }
    // Keep the texture or its pending paint, including the ticket. A band
    // added for the first credit can hear the very layout change that
    // started its first paint. Unchanged pages (ADR-0244) match by address,
    // and a band that only moved down the page matches by value.
    const auto style = styleSettings_ ? styleSettings_->style() : notation::ScoreStyle{};
    if (styleSettings_) {
        effective.symbols = styleSettings_->symbols();
    }
    if (shown_ && style == shownStyle_ && scale == shownScale_ && ratio == shownRatio_ &&
        effective == shownColours_ && (page == shown_ || *page == *shown_)) {
        shown_ = std::move(page); // lets the previous layout go
        ++kept;
        return;
    }
    cancelActive();
    shown_ = std::move(page);
    shownScale_ = scale;
    shownRatio_ = ratio;
    shownStyle_ = style;
    shownColours_ = effective;
    if (running_) {
        setPending(true);
        return;
    }
    startPaint();
}

void ScorePage::startPaint() {
    if (!shown_) {
        return;
    }
    const std::uint64_t ticket = ticket_;
    if (activeTicket_) {
        activeTicket_->store(ticket, std::memory_order_release);
    }
    running_ = true;
    ++painting;
    ++activePaints;
    std::shared_ptr<void> activeGuard(nullptr, [](void*) { --activePaints; });
    const bool opaque = shownColours_.paper.alpha() == 255;
    whenDone(
        QtConcurrent::run([activeGuard = std::move(activeGuard), page = shown_, scale = shownScale_,
                           ratio = shownRatio_, style = shownStyle_, colours = shownColours_,
                           activeTicket = activeTicket_, ticket]() mutable {
            struct GuardReset {
                std::shared_ptr<void>& guard;
                ~GuardReset() { guard.reset(); }
            } reset{activeGuard};
            return ScoreDocument::painter().render(*page, scale, ratio, colours, style,
                                                   *activeTicket, ticket);
        }),
        this,
        [this, ticket, opaque](const QImage& image) {
            const bool apply = (ticket == ticket_ && !image.isNull());
            const bool wasPainted = painted_;
            if (ticket == ticket_ && image.isNull()) {
                shown_.reset();
            }
            if (apply) {
                image_ = image;
                imageOpaque_ = opaque;
                ++paints;
            }
            finishPaint();
            if (apply) {
                update();
                if (!wasPainted) {
                    painted_ = true;
                    emit paintedChanged();
                }
            }
        },
        [this, ticket](const std::exception_ptr&) {
            // The page shown stays; this one is painted again when asked
            // for again, not taken for the one shown.
            if (ticket == ticket_) {
                shown_.reset();
            }
            finishPaint();
        });
}

void ScorePage::finishPaint() {
    if (pending_) {
        pending_ = false;
        if (shown_) {
            startPaint();
        } else {
            running_ = false;
        }
        painting -= 2;
    } else {
        running_ = false;
        --painting;
    }
}

QSGNode* ScorePage::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    auto* node = static_cast<QSGImageNode*>(old);
    if (!image_.isNull()) {
        if (node == nullptr) {
            node = window()->createImageNode();
            node->setOwnsTexture(true);
            node->setFiltering(QSGTexture::Linear);
        }
        // A page painted on opaque paper is opaque everywhere: its texture
        // goes into the scene graph's opaque pass, drawn without blending and
        // hiding the paper under it instead of being blended over it.
        QQuickWindow::CreateTextureOptions options;
        if (imageOpaque_) {
            options |= QQuickWindow::TextureIsOpaque;
        }
        // The node deletes the texture it replaces.
        node->setTexture(window()->createTextureFromImage(image_, options));
        image_ = QImage();
    }
    if (node != nullptr && node->texture() != nullptr) {
        // The texture keeps the shape it was painted in: while a band that
        // grew or shrank waits for its new paint, the old one is not
        // stretched. Zooming changes both sides alike, so it fills the item.
        const QSize size = node->texture()->textureSize();
        node->setRect(QRectF(0.0, 0.0, width(),
                             size.width() > 0 ? width() * size.height() / size.width() : height()));
    }
    return node;
}

} // namespace ghostnote::app
