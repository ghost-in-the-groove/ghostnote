// SPDX-License-Identifier: AGPL-3.0-or-later
// The order Tab walks the rows of a list view in, and whether the keyboard moved
// by Tab or by a press.
#pragma once

#include <QGuiApplication>
#include <QList>
#include <QObject>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include <algorithm>

namespace ghostnote::app {

/// `TabOrder.byPosition(list.contentItem)` in QML. A list view makes its rows as
/// they come into view and adds each one last, whichever end it is at, and Tab
/// walks them as they were added.
class TabOrder : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    using QObject::QObject;

    /// Whether a button of the mouse is down: what takes the keyboard meanwhile
    /// was pressed, and is under the hand.
    Q_INVOKABLE [[nodiscard]] bool pressing() const {
        return QGuiApplication::mouseButtons() != Qt::NoButton;
    }

    /// Stacks the children of `parent` as they show, from the top and then from
    /// the left. Nothing moves when they already are.
    Q_INVOKABLE void byPosition(QQuickItem* parent) const {
        if (parent == nullptr) {
            return;
        }
        const QList<QQuickItem*> children = parent->childItems();
        QList<QQuickItem*> ordered = children;
        std::stable_sort(ordered.begin(), ordered.end(),
                         [](const QQuickItem* first, const QQuickItem* second) {
                             if (first->y() < second->y()) {
                                 return true;
                             }
                             return !(second->y() < first->y()) && first->x() < second->x();
                         });
        // A row still being made for the part out of sight has no place yet and
        // stands where the first one is: it goes last. What lights a row up is
        // there too, under it.
        const auto unplaced = [](const QQuickItem* row, const QQuickItem* item) {
            return row->z() > 0.0 && item->z() > 0.0 && row->position() == item->position();
        };
        for (qsizetype at = 1, end = ordered.size(); at < end;) {
            if (unplaced(ordered.at(at - 1), ordered.at(at))) {
                std::rotate(ordered.begin() + at, ordered.begin() + at + 1, ordered.begin() + end);
                --end;
            } else {
                ++at;
            }
        }
        if (ordered == children) {
            return;
        }
        for (qsizetype at = 1; at < ordered.size(); ++at) {
            ordered.at(at)->stackAfter(ordered.at(at - 1));
        }
    }
};

} // namespace ghostnote::app
