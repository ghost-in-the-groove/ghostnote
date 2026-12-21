// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "score_document.hpp"
#include <QColor>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// A static profile of the sequenced notes. Two colours share one set of
/// levels, so advancing playback only moves a clip.
class SongProfile : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QList<double> levels MEMBER levels_ NOTIFY appearanceChanged)
    Q_PROPERTY(QColor ink MEMBER ink_ NOTIFY appearanceChanged)
    Q_PROPERTY(int mode MEMBER mode_ NOTIFY appearanceChanged)

public:
    explicit SongProfile(QQuickItem* parent = nullptr);
    Q_INVOKABLE QList<double> sample(ScoreDocument* document, int bins) const;
    void paint(QPainter* painter) override;

signals:
    void appearanceChanged();

private:
    QList<double> levels_;
    QColor ink_;
    int mode_ = 0;
};

} // namespace ghostnote::app
