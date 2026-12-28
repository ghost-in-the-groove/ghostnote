// SPDX-License-Identifier: AGPL-3.0-or-later
#include "menu_picture.hpp"

#include <ghostnote/core/document.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/steps/edit_steps.hpp>

#include <QFont>
#include <QPainter>
#include <QSvgRenderer>

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

bool drawableSvg(const QString& svg) {
    return QSvgRenderer(svg.toUtf8()).isValid();
}

MenuPicture::MenuPicture(QQuickItem* parent) : PaintedItem(parent) {
    setAntialiasing(true);
}

void MenuPicture::setSvg(const QString& svg) {
    if (svg == svg_) {
        return;
    }
    svg_ = svg;
    emit svgChanged();
    update();
}

void MenuPicture::paint(QPainter* painter) {
    if (svg_.isEmpty()) {
        return;
    }
    QSvgRenderer renderer(svg_.toUtf8());
    renderer.setAspectRatioMode(Qt::KeepAspectRatio);
    renderer.render(painter, QRectF(0.0, 0.0, width(), height()));
}

MeasurePeek::MeasurePeek(QQuickItem* parent) : PaintedItem(parent) {
    setAntialiasing(true);
    connect(this, &MeasurePeek::coloursChanged, this, [this] { update(); });
}

void MeasurePeek::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    document_ = document;
    layOut();
}

void MeasurePeek::setScene(const QVariantMap& scene) {
    scene_ = scene;
    layOut();
}

int MeasurePeek::measures() const {
    return list_ ? static_cast<int>(list_->measures.size()) : 0;
}

void MeasurePeek::layOut() {
    list_.reset();
    const notation::EngravingFont* font = ScoreDocument::musicFont();
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    const int track = document_ ? document_->caretTrack() : -1;
    if (!scene_.isEmpty() && song != nullptr && font != nullptr && track >= 0) {
        const auto at = static_cast<std::size_t>(track);
        core::Document tried(*song);
        steps::StepState state;
        state.session = document_->session();
        state.session.endTyping();
        state.font = font;
        try {
            for (const QString& step : scene_.value(QStringLiteral("steps")).toStringList()) {
                if (step == QStringLiteral("paste-over") || step == QStringLiteral("paste-new")) {
                    state.session.paste(tried, step == QStringLiteral("paste-new")
                                                   ? core::PasteMode::Insert
                                                   : core::PasteMode::Replace);
                } else {
                    steps::runStep(tried, step.toStdString(), state);
                }
            }
        } catch (const std::exception&) {
            // The measure stays as it is: the command itself says why not.
        }
        const QString view = scene_.value(QStringLiteral("view")).toString();
        const ScoreDocument::View own = document_->trackView(track);
        const notation::TrackView shown =
            view == QStringLiteral("standard") ||
                    (view.isEmpty() && own == ScoreDocument::View::Standard)
                ? notation::TrackView::Standard
            : view == QStringLiteral("tab") ||
                    (view.isEmpty() && own == ScoreDocument::View::Tablature)
                ? notation::TrackView::Tablature
                : notation::TrackView::Both;
        const auto first =
            static_cast<std::size_t>(std::max(0, scene_.value(QStringLiteral("first")).toInt()));
        const auto count =
            static_cast<std::size_t>(std::max(1, scene_.value(QStringLiteral("count"), 1).toInt()));
        if (at < tried.song().trackCount() && first < tried.song().measureCount()) {
            list_ = std::make_shared<notation::DisplayList>(notation::layoutSystem(
                tried.song(), notation::selectTracks(tried.song(), std::span(&at, 1), shown), *font,
                {.firstMeasure = first, .measureCount = count}));
        }
    }
    emit sceneChanged();
    update();
}

void MeasurePeek::paint(QPainter* painter) {
    painter->fillRect(QRectF(0.0, 0.0, width(), height()), paper_);
    if (!list_ || list_->measures.empty() || width() <= 0.0 || height() <= 0.0) {
        return;
    }
    constexpr double kAir = 1.2;     // around the system, in staff spaces
    constexpr double kNumbers = 2.0; // over it, for the measures' numbers
    constexpr double kLeast = 5.0;   // pixels a staff space: under it, nothing is read
    const double top = list_->top - kAir - kNumbers;
    const double high = list_->bottom - top + kAir;
    // The clef goes before the notes do: what is pointed at is a measure.
    double left = -kAir;
    double wide = list_->width + 2 * kAir;
    if (width() / wide < kLeast) {
        left = list_->measures.front().x - kAir;
        wide = list_->width - left + kAir;
    }
    const double scale = std::clamp(std::min(width() / wide, height() / high), kLeast * 0.8, 9.0);
    const double x = std::max(0.0, (width() - wide * scale) / 2) - left * scale;
    const double y = std::max(0.0, (height() - high * scale) / 2) - top * scale;

    const QStringList marks = scene_.value(QStringLiteral("marks")).toStringList();
    const auto boxOf = [&](const notation::MeasureBox& measure) {
        return QRectF(x + measure.x * scale, y + measure.y * scale - scale, measure.width * scale,
                      measure.height * scale + 2 * scale);
    };
    // The numbers in the room left for them, over what is written over the staff.
    const double numbers = y + list_->top * scale;
    QFont small = painter->font();
    small.setPixelSize(std::max(9, static_cast<int>(1.7 * scale)));
    for (std::size_t i = 0; i < list_->measures.size(); ++i) {
        const QString mark = marks.value(static_cast<qsizetype>(i));
        const QRectF box = boxOf(list_->measures[i]);
        if (!mark.isEmpty() && mark != QStringLiteral("gone")) {
            QColor wash = accent_;
            wash.setAlphaF(mark == QStringLiteral("here") ? 0.10F : 0.20F);
            painter->fillRect(box, wash);
            if (mark == QStringLiteral("selected")) {
                painter->setPen(QPen(accent_, 1.2));
                painter->drawRect(box);
            }
        }
        painter->setFont(small);
        painter->setPen(mark == QStringLiteral("new") ? accent_ : staff_.isValid() ? staff_ : ink_);
        painter->drawText(QPointF(box.left() + 2.0, std::min(box.top(), numbers) - 3.0),
                          QString::number(list_->measures[i].index + 1));
    }
    painter->save();
    painter->translate(x, y);
    ScoreDocument::painter().paint(
        *painter, *list_, scale,
        ScoreColours{.paper = paper_, .ink = ink_, .staff = staff_, .measureNumbers = false});
    painter->restore();
    for (std::size_t i = 0; i < list_->measures.size(); ++i) {
        if (marks.value(static_cast<qsizetype>(i)) != QStringLiteral("gone")) {
            continue;
        }
        const QRectF box = boxOf(list_->measures[i]);
        QColor veil = paper_;
        veil.setAlphaF(0.6F);
        painter->fillRect(box, veil);
        painter->setPen(QPen(warning_, 2.4, Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(box.bottomLeft() + QPointF(8.0, -4.0),
                          box.topRight() + QPointF(-8.0, 4.0));
    }
}

} // namespace ghostnote::app
