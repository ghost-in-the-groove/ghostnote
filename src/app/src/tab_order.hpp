// SPDX-License-Identifier: AGPL-3.0-or-later
// The order Tab walks the rows of a list view in.
#pragma once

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
        if (ordered == children) {
            return;
        }
        for (qsizetype at = 1; at < ordered.size(); ++at) {
            ordered.at(at)->stackAfter(ordered.at(at - 1));
        }
    }
};

} // namespace ghostnote::app
