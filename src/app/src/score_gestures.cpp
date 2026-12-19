// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_gestures.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/cursor.hpp>

#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace ghostnote::app {

int ScoreGestures::measureUnder(int page, double x, double y) const {
    const auto list = document_ ? document_->page(page) : nullptr;
    if (!list) {
        return -1;
    }
    const auto position = notation::measurePositionAt(*list, x, y);
    return position ? static_cast<int>(position->measure) : -1;
}

QString ScoreGestures::creditUnder(int page, double x, double y) const {
    const auto list = document_ && page == 0 ? document_->page(page) : nullptr;
    if (!list) {
        return {};
    }
    for (const auto& item : list->texts) {
        if (item.role != notation::Role::Credit || y < item.origin.y - item.size ||
            y > item.origin.y + 0.25 * item.size) {
            continue;
        }
        const QString text = QString::fromStdString(item.text);
        const double width = item.size * 0.6 * static_cast<double>(text.size());
        const double left = item.origin.x - (item.align == notation::TextAlign::Centre  ? width / 2
                                             : item.align == notation::TextAlign::Right ? width
                                                                                        : 0.0);
        if (x >= left && x <= left + width) {
            if (text == document_->songTitle()) {
                return QStringLiteral("title");
            }
            if (text == document_->artist()) {
                return QStringLiteral("artist");
            }
        }
    }
    return {};
}

void ScoreGestures::selectMeasure(int measure, bool extend) {
    if (!document_ || measure < 0 || measure >= document_->measureCount()) {
        return;
    }
    if (!extend) {
        document_->caretToMeasure(measure);
    }
    const int delta = measure - document_->caretMeasure();
    if (delta != 0) {
        document_->extendSelection(delta);
    } else if (!document_->hasSelection()) {
        // Shift-arrow establishes the anchor even at a document boundary.
        document_->extendSelection(measure == 0 ? -1 : 1);
        if (document_->caretMeasure() != measure) {
            document_->extendSelection(-1);
        }
    }
}

void ScoreGestures::changeBreak(int measure, int kind) {
    if (!document_ || measure <= 0 || measure >= document_->measureCount() || kind < 0 ||
        kind > static_cast<int>(core::Break::Keep)) {
        return;
    }
    const std::array changes{
        std::pair{static_cast<std::size_t>(measure), static_cast<core::Break>(kind)}};
    document_->executeEdit(
        core::changeBreaks(*document_->song(), document_->shownScope(), changes));
}

void ScoreGestures::groupMeasures(int count) {
    if (!document_ || count < 0 || (count == 0 && !document_->hasSelection())) {
        return;
    }
    const int first = document_->hasSelection() ? document_->selectionFirst() : 0;
    const int last =
        document_->hasSelection() ? document_->selectionLast() : document_->measureCount() - 1;
    if (last <= first) {
        return;
    }
    std::vector<std::pair<std::size_t, core::Break>> changes;
    changes.reserve(static_cast<std::size_t>(last - first));
    const auto song = document_->song();
    const auto scope = document_->shownScope();
    int start = first;
    for (int i = first + 1; i <= last; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if (song->measureLayout(scope, index).breakBefore == core::Break::Page) {
            start = i;
            continue;
        }
        const bool next = count > 0 && (i - start) % count == 0;
        changes.emplace_back(index, next ? core::Break::System : core::Break::Keep);
    }
    document_->executeEdit(core::changeBreaks(*song, scope, changes));
}

} // namespace ghostnote::app
