// SPDX-License-Identifier: AGPL-3.0-or-later
#include "quiet_texts.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariant>

namespace ghostnote::app {

QuietTexts::QuietTexts(QObject* parent) : QObject(parent) {
    QCoreApplication::instance()->installEventFilter(this);
}

int QuietTexts::quiet(QQuickItem* item) {
    int found = 0;
    if (item->flags().testFlag(QQuickItem::ItemObservesViewport) && item->inherits("QQuickText") &&
        item->property("text").toString().isEmpty()) {
        item->setFlag(QQuickItem::ItemObservesViewport, false);
        ++found;
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        found += quiet(child);
    }
    return found;
}

bool QuietTexts::eventFilter(QObject* watched, QEvent* event) {
    bool due = false;
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::TouchBegin:
        held_ = true;
        break;
    case QEvent::MouseButtonRelease:
    case QEvent::TouchEnd:
        held_ = false;
        break;
    case QEvent::MouseMove:
    case QEvent::TouchUpdate:
        due = held_;
        break;
    case QEvent::Resize:
        due = !resized_.isValid() || resized_.elapsed() > 1000;
        resized_.start();
        break;
    default:
        break;
    }
    if (due) {
        if (const auto* window = qobject_cast<QQuickWindow*>(watched); window != nullptr) {
            held_ = false;
            quiet(window->contentItem());
        }
    }
    return QObject::eventFilter(watched, event);
}

} // namespace ghostnote::app
