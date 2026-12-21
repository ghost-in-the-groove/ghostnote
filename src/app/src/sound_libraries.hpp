// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "job_lane.hpp"
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <memory>

namespace ghostnote::app {

class SoundLibraries : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(LibraryDiscovery)
    Q_PROPERTY(QStringList folders READ folders NOTIFY foldersChanged)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY resultsChanged)
    Q_PROPERTY(bool partial READ partial NOTIFY resultsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit SoundLibraries(QObject* parent = nullptr);
    ~SoundLibraries() override;
    const QStringList& folders() const { return folders_; }
    const QVariantList& entries() const { return result_.entries; }
    bool partial() const { return result_.partial; }
    bool busy() const { return lane_.busy(); }

    Q_INVOKABLE void openLibrary(bool remember);
    Q_INVOKABLE void addFolder(const QUrl& folder);
    Q_INVOKABLE void forgetFolder(const QString& folder);
    Q_INVOKABLE void rescan();

signals:
    void foldersChanged();
    void resultsChanged();
    void busyChanged();

private:
    struct Result {
        QVariantList entries;
        bool partial = false;
    };

    void saveFolders();
    bool remember_ = false;
    QStringList folders_;
    Result result_;
    std::shared_ptr<std::atomic<bool>> stop_;
    JobLane<Result> lane_;
};

} // namespace ghostnote::app
