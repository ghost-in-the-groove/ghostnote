// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "track_icons.hpp"
#include <QHash>
#include <QObject>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

class TrackIcons : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    using QObject::QObject;

    Q_INVOKABLE QStringList choices(const QString& instrument) const {
        return iconAlternatives(instrument);
    }

    Q_INVOKABLE QString path(const QString& key) {
        auto it = paths_.constFind(key);
        if (it != paths_.cend()) {
            return it.value();
        }
        const auto path = instrumentPath(key);
        paths_.insert(key, path);
        return path;
    }

private:
    QHash<QString, QString> paths_;
};

} // namespace ghostnote::app
