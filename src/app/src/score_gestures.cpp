// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_gestures.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/cursor.hpp>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace ghostnote::app {

QVariantList ScoreGestures::measureNumbers(int page) const {
    QVariantList result;
    if (const auto list = document_ ? document_->page(page) : nullptr) {
        result.reserve(static_cast<qsizetype>(list->measures.size()));
        for (const auto& box : list->measures) {
            result.push_back(QVariantMap{
                {QStringLiteral("measure"), static_cast<int>(box.index)},
                {QStringLiteral("x"), box.x},
                {QStringLiteral("y"), box.y - 2.25},
                {QStringLiteral("width"), std::min(4.0, static_cast<double>(box.width))}});
        }
    }
    return result;
}

int ScoreGestures::numberAt(int page, double x, double y) const {
    if (const auto list = document_ ? document_->page(page) : nullptr) {
        for (const auto& box : list->measures) {
            if (x >= box.x && x < box.x + std::min(4.0, static_cast<double>(box.width)) &&
                y >= box.y - 2.25 && y < box.y) {
                return static_cast<int>(box.index);
            }
        }
    }
    return -1;
}

int ScoreGestures::measureUnder(int page, double x, double y) const {
    const auto list = document_ ? document_->page(page) : nullptr;
    if (!list) {
        return -1;
    }
    const auto position = notation::measurePositionAt(*list, x, y);
    return position ? static_cast<int>(position->measure) : -1;
}

QRectF ScoreGestures::systemInk(int page, int measure) const {
    const auto list = document_ ? document_->page(page) : nullptr;
    if (list && measure >= 0) {
        const auto index = static_cast<std::size_t>(measure);
        for (const auto& system : list->systems) {
            if (index >= system.firstMeasure && index - system.firstMeasure < system.measureCount) {
                return {system.x, system.top, system.width, system.bottom - system.top};
            }
        }
    }
    return {};
}

int ScoreGestures::creditUnder(int page, double x, double y) const {
    const auto list = document_ && page == 0 ? document_->page(page) : nullptr;
    if (!list || !document_->song() || (!list->systems.empty() && y > list->systems.front().y)) {
        return -1;
    }
    const auto& info = document_->song()->info();
    const std::array fields{core::Credit::Title, core::Credit::Subtitle, core::Credit::Artist,
                            core::Credit::Words, core::Credit::Music};
    std::size_t line = 0;
    int linesLeft = 0;
    for (const auto& item : list->texts) {
        if (item.role != notation::Role::Credit) {
            continue;
        }
        while (line < fields.size() && core::creditOf(info, fields[line]).empty()) {
            ++line;
        }
        if (line == fields.size()) {
            break;
        }
        const auto field = fields[line];
        if (linesLeft == 0) {
            linesLeft = 1 + static_cast<int>(std::min<std::ptrdiff_t>(
                                31, std::ranges::count(core::creditOf(info, field), '\n')));
        }
        if (--linesLeft == 0) {
            ++line;
        }
        if (y < item.origin.y - item.size || y > item.origin.y + 0.25 * item.size) {
            continue;
        }
        const double width =
            item.size * 0.6 * static_cast<double>(QString::fromStdString(item.text).size());
        const double left = item.origin.x - (item.align == notation::TextAlign::Centre  ? width / 2
                                             : item.align == notation::TextAlign::Right ? width
                                                                                        : 0.0);
        if (x >= left && x <= left + width) {
            return static_cast<int>(field);
        }
    }
    return -1;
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
