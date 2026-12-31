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
    /// The levels the track gives the microphones of its sampled kit, by
    /// controller; those left out are as the kit has them (ADR-0515).
    Q_PROPERTY(QVariantMap microphones READ microphones NOTIFY microphonesChanged)
    Q_PROPERTY(QStringList families READ families NOTIFY familiesChanged)
    Q_PROPERTY(QVariantList strokes READ strokes NOTIFY kitChanged)
    Q_PROPERTY(QVariantList active READ active NOTIFY hitsChanged)
    Q_PROPERTY(QVariantList pattern READ pattern NOTIFY patternChanged)
    Q_PROPERTY(int currentStep READ currentStep NOTIFY currentStepChanged)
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
    QVariantMap microphones() const { return microphones_; }
    /// The names of groups(), which hits come and go without changing.
    QStringList families() const { return families_; }
    QVariantList strokes() const { return strokes_; }
    QVariantList active() const { return active_; }
    QVariantList pattern() const { return pattern_; }
    int currentStep() const { return currentStep_; }
    Q_INVOKABLE void goToStep(int index);
    QVariantList choices() const;
    bool brushes() const { return shape_ && shape_->brushes; }
    bool padsFirst() const { return shape_ && shape_->padsFirst; }
    Q_INVOKABLE void hit(int id);
    Q_INVOKABLE void mix(int group, int volume, int pan, bool muted, bool solo);
    /// Plays those microphones at `level`, 0 to 127, or as the kit has them for -1.
    Q_INVOKABLE void mixMicrophone(int controller, int level);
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
    void microphonesChanged();
    void familiesChanged();
    void laneChanged();
    void hitsChanged();
    void patternChanged();
    void currentStepChanged();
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
    void updatePattern(const core::Track* current);
    // Cache one voice of the measures shown. Moving the playhead inside them
    // only changes currentStep, never the delegates.
    bool patternDirty_ = true;
    core::Caret patternAt_{};
    std::size_t patternFrom_ = 0; ///< the measures shown, up to patternTo_
    std::size_t patternTo_ = 0;
    std::size_t patternPage_ = 0;  ///< the first beat shown of a single one
    std::size_t patternStart_ = 0; ///< steps before those of the current one
    std::vector<double> starts_;
    QVariantList pattern_;
    int currentStep_ = -1;
    core::DrumIndex index_;
    QPointer<ScoreDocument> document_;
    int track_ = -1;
    int lane_ = 0;
    std::optional<Shape> shape_; ///< as strokes_ and sources_ were listed; none before that
    std::vector<core::DrumSource> kitSources_; ///< the same
    double position_ = -1.0;
    QVariantList groups_, strokes_, active_, sources_;
    QVariantMap microphones_;
    QStringList families_;
};
} // namespace ghostnote::app
