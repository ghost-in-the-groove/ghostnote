// SPDX-License-Identifier: AGPL-3.0-or-later
#include "still_watch.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlIncubationController>

namespace ghostnote::app {

StillWatch::StillWatch(QObject* parent) : QObject(parent) {
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, [this] {
        if (QGuiApplication::mouseButtons() != Qt::NoButton) {
            startAgain(); // a drag held in place
        } else {
            setStill(true);
        }
    });
    connect(this, &StillWatch::busyChanged, this, &StillWatch::startAgain);
    connect(this, &StillWatch::waitChanged, this, &StillWatch::startAgain);
    connect(this, &StillWatch::watchingChanged, this, [this] {
        if (watching_) {
            QCoreApplication::instance()->installEventFilter(this);
        } else {
            QCoreApplication::instance()->removeEventFilter(this);
        }
        startAgain();
    });
}

bool StillWatch::making() const {
    const QQmlEngine* engine = qmlEngine(this);
    const QQmlIncubationController* slices =
        engine != nullptr ? engine->incubationController() : nullptr;
    return slices != nullptr && slices->incubatingObjectCount() > 0;
}

bool StillWatch::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::ShortcutOverride: // all that is seen of the key of a command
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TabletPress:
    case QEvent::TabletMove:
        startAgain();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void StillWatch::startAgain() {
    setStill(false);
    if (watching_ && !busy_) {
        timer_.start(wait_);
    } else {
        timer_.stop();
    }
}

void StillWatch::setStill(bool still) {
    if (still_ != still) {
        still_ = still;
        emit stillChanged();
    }
}

} // namespace ghostnote::app
