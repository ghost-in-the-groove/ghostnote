// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/core/percussion_edit.hpp>

#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
namespace ghostnote::app {
class PercussionEditor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(QVariantList sources READ sources NOTIFY kitChanged)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY kitChanged)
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
    QVariantList groups() const { return groups_; }
    QVariantList strokes() const { return strokes_; }
    QVariantList active() const { return active_; }
    QVariantList choices() const;
    bool brushes() const { return brushes_; }
    bool padsFirst() const { return padsFirst_; }
    Q_INVOKABLE void hit(int id);
    Q_INVOKABLE void mix(int group, int volume, int pan, bool muted, bool solo);
    Q_INVOKABLE void assignSource(int source, int id);
    Q_INVOKABLE void extract(int group);
    Q_INVOKABLE void useBrushes(bool on);
    Q_INVOKABLE QString label(int id) const;
signals:
    void documentChanged();
    void kitChanged();
    void laneChanged();
    void hitsChanged();
    void positionChanged();

private:
    const core::Track* track() const;
    void refresh();
    void refreshCaret();
    void lightHits();
    core::DrumIndex index_;
    QPointer<ScoreDocument> document_;
    int track_ = -1;
    int lane_ = 0;
    bool brushes_ = false;
    bool padsFirst_ = false;
    double position_ = -1.0;
    QVariantList groups_, strokes_, active_, sources_;
};
} // namespace ghostnote::app
