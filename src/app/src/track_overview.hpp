// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "lower_panel.hpp"
#include "painted_item.hpp"
#include <QColor>
#include <QList>
#include <QPointer>
#include <QQuickItem>
#include <QRectF>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <cstddef>
#include <memory>
#include <vector>

namespace ghostnote::app {

/// One viewport for all visible tracks: a block wherever a track plays, begun
/// anew at each section, with its notes on it. The cursor is a separate item,
/// so playback only repaints the notes when the axis turns a page. As a map it
/// shows only the blocks, those of the whole song.
class TrackOverview : public PaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(QList<QColor> hues MEMBER hues_ NOTIFY displayChanged)
    Q_PROPERTY(int currentTrack MEMBER currentTrack_ NOTIFY displayChanged)
    Q_PROPERTY(double rowHeight MEMBER rowHeight_ NOTIFY displayChanged)
    Q_PROPERTY(double scroll MEMBER scroll_ NOTIFY displayChanged)
    Q_PROPERTY(QColor ink MEMBER ink_ NOTIFY displayChanged)
    /// The colour of a track that is not heard.
    Q_PROPERTY(QColor quiet MEMBER quiet_ NOTIFY displayChanged)
    /// Draws each track's volume over its notes where it changes.
    Q_PROPERTY(bool volumes MEMBER volumes_ NOTIFY displayChanged)
    Q_PROPERTY(bool map MEMBER map_ NOTIFY displayChanged)
public:
    /// A stretch of measures one after the other in which a track plays, in
    /// seconds.
    struct Clip {
        double start = 0;
        double end = 0;
        friend bool operator==(const Clip&, const Clip&) = default;
    };
    explicit TrackOverview(QQuickItem* parent = nullptr);
    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    void paint(QPainter* painter) override;
    /// How many times the notes were painted so far.
    [[nodiscard]] int paints() const noexcept { return paints_; }
    [[nodiscard]] std::vector<Clip> clips(std::size_t track) const;

signals:
    void axisChanged();
    void displayChanged();

private:
    struct Row {
        int low = 127;
        int high = 0;
        bool audible = true;
        bool levels = false;     // its volume changes during the song
        std::size_t reached = 0; // while indexing: played measures, one past its last clip's
        std::vector<Clip> clips{};
    };
    void refresh();
    void paintMap(QPainter& painter) const;
    QPointer<TimeAxis> axis_;
    QList<QColor> hues_;
    int currentTrack_ = -1;
    double rowHeight_ = 0;
    double scroll_ = 0;
    std::weak_ptr<const audio::Sequence> indexed_;
    double longest_ = 0;
    std::vector<Row> rows_;
    QColor ink_;
    QColor quiet_;
    bool volumes_ = true;
    bool map_ = false;
    std::atomic<int> paints_{0}; // painted on the render thread
};

/// What is marked behind the notes of a TrackOverview, across every track: the
/// caret's measure and the measures selected, each time they are played. Apart
/// from the notes, so that moving the caret paints none of them again.
class TrackWashes : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(int currentMeasure MEMBER currentMeasure_ NOTIFY displayChanged)
    Q_PROPERTY(QColor highlight MEMBER highlight_ NOTIFY displayChanged)
    Q_PROPERTY(int selectedFrom MEMBER selectedFrom_ NOTIFY displayChanged)
    Q_PROPERTY(int selectedTo MEMBER selectedTo_ NOTIFY displayChanged)
    Q_PROPERTY(QColor rangeTint MEMBER rangeTint_ NOTIFY displayChanged)
public:
    struct Wash {
        QRectF area{};
        QColor colour{};
    };

    explicit TrackWashes(QQuickItem* parent = nullptr);
    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    /// What is drawn now, from the bottom up, within the item; measures played
    /// one after the other share one.
    [[nodiscard]] std::vector<Wash> washes() const;

signals:
    void axisChanged();
    void displayChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

private:
    QPointer<TimeAxis> axis_;
    int currentMeasure_ = -1;
    QColor highlight_;
    int selectedFrom_ = -1;
    int selectedTo_ = -1;
    QColor rangeTint_;
};

} // namespace ghostnote::app
