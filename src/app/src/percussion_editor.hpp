// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/core/percussion_edit.hpp>

#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <optional>
#include <vector>
namespace ghostnote::app {
class PercussionEditor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(QVariantList sources READ sources NOTIFY kitChanged)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    Q_PROPERTY(QStringList families READ families NOTIFY familiesChanged)
    Q_PROPERTY(QVariantList strokes READ strokes NOTIFY kitChanged)
    Q_PROPERTY(QVariantList active READ active NOTIFY hitsChanged)
    Q_PROPERTY(QVariantList choices READ choices NOTIFY laneChanged)
    Q_PROPERTY(bool brushes READ brushes NOTIFY kitChanged)
    Q_PROPERTY(bool padsFirst READ padsFirst NOTIFY kitChanged)
    Q_PROPERTY(double position READ position WRITE setPosition NOTIFY positionChanged)
public:
    explicit PercussionEditor(QObject* parent = nullptr) : QObject(parent) {}
    ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    void setPosition(double seconds);
    double position() const { return position_; }
    QVariantList sources() const { return sources_; }
    /// The groups in the kit, with how much each is hit and its mix level.
    QVariantList groups() const { return groups_; }
    /// The names of groups(), which hits come and go without changing.
    QStringList families() const { return families_; }
    QVariantList strokes() const { return strokes_; }
    QVariantList active() const { return active_; }
    QVariantList choices() const;
    bool brushes() const { return shape_ && shape_->brushes; }
    bool padsFirst() const { return shape_ && shape_->padsFirst; }
    Q_INVOKABLE void hit(int id);
    Q_INVOKABLE void mix(int group, int volume, int pan, bool muted, bool solo);
    Q_INVOKABLE void assignSource(int source, int id);
    Q_INVOKABLE void extract(int group);
    Q_INVOKABLE void useBrushes(bool on);
    Q_INVOKABLE QString label(int id) const;
signals:
    void documentChanged();
    /// The strokes to choose from, the source kit or how the kit is played
    /// changed, or another track is shown: not every hit written.
    void kitChanged();
    void groupsChanged();
    void familiesChanged();
    void laneChanged();
    void hitsChanged();
    void positionChanged();

private:
    /// What strokes() and the source kit's list are made from, besides the
    /// sources themselves.
    struct Shape {
        int track = -1; ///< -1 for a track that is no drum kit
        bool brushes = false;
        bool padsFirst = false;
        std::array<bool, 128> used{}; ///< the strokes the track plays
        friend bool operator==(const Shape&, const Shape&) = default;
    };
    const core::Track* track() const;
    void refresh();
    void listKit();
    void listGroups(const core::DrumUsage& usage, const core::DrumKit* kit);
    void refreshCaret();
    void lightHits();
    core::DrumIndex index_;
    QPointer<ScoreDocument> document_;
    int track_ = -1;
    int lane_ = 0;
    std::optional<Shape> shape_; ///< as strokes_ and sources_ were listed; none before that
    std::vector<core::DrumSource> kitSources_; ///< the same
    double position_ = -1.0;
    QVariantList groups_, strokes_, active_, sources_;
    QStringList families_;
};
} // namespace ghostnote::app
