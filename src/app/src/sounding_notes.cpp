// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sounding_notes.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <utility>

namespace ghostnote::app {
namespace {
constexpr auto kNoMeasure = static_cast<std::size_t>(-1);
} // namespace

void SoundingNotes::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_) {
        document_->disconnect(this);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::layoutChanged, this, &SoundingNotes::reread);
    }
    reread();
    emit documentChanged();
}

void SoundingNotes::setSeconds(double seconds) {
    if (seconds == seconds_) {
        return;
    }
    seconds_ = seconds;
    follow();
    emit secondsChanged();
}

void SoundingNotes::setPage(int page) {
    if (page == page_) {
        return;
    }
    page_ = page;
    reread();
    emit pageChanged();
}

void SoundingNotes::reread() {
    measure_ = kNoMeasure;
    notes_.clear();
    lit_.clear();
    follow();
}

void SoundingNotes::follow() {
    next_.clear();
    const auto sequence = document_ && seconds_ >= 0.0 ? document_->sequence() : nullptr;
    const std::size_t played =
        sequence ? sequence->playedMeasureAt(seconds_) : static_cast<std::size_t>(0);
    if (sequence && page_ >= 0 && played < sequence->measures().size()) {
        const audio::PlayedMeasure& now = sequence->measures()[played];
        if (now.measure != measure_) {
            measure_ = now.measure;
            notes_.clear();
            lit_.clear();
            const auto list = document_->page(page_);
            const auto song = document_->song();
            if (list && song && measure_ < song->measureCount()) {
                notes_ = notation::scoreNotes(*list, *song, measure_);
                std::erase_if(notes_, [&song](const notation::ScoreNote& note) {
                    return !song->audible(note.ref.track);
                });
                length_ =
                    song->measureHeader(measure_).timeSignature.measureLength().toDouble();
            }
        }
        const double length = now.end - now.start;
        const double offset = length > 0.0 ? (seconds_ - now.start) / length * length_ : 0.0;
        for (std::size_t n = 0; n < notes_.size(); ++n) {
            if (notation::soundsAt(notes_[n], offset)) {
                next_.push_back(n);
            }
        }
    }
    if (next_ != lit_ || (next_.empty() && !boxes_.isEmpty())) {
        light(next_);
        std::swap(lit_, next_);
    }
}

void SoundingNotes::light(const std::vector<std::size_t>& lit) {
    QList<QRectF> boxes;
    boxes.reserve(static_cast<qsizetype>(lit.size()));
    for (const std::size_t n : lit) {
        const notation::ScoreNote& note = notes_[n];
        const double width = note.space * 1.8;
        const double height = note.space * 1.4;
        boxes.append(QRectF(note.centre.x - width / 2, note.centre.y - height / 2, width, height));
    }
    if (boxes != boxes_) {
        boxes_ = std::move(boxes);
        emit boxesChanged();
    }
}

} // namespace ghostnote::app
