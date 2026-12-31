// SPDX-License-Identifier: AGPL-3.0-or-later
// One Ghostnote for each person: a later start opens its files in it (ADR-0519).
#pragma once

#include <QList>
#include <QLocalServer>
#include <QLockFile>
#include <QObject>
#include <QString>
#include <QUrl>

#include <functional>

class QLocalSocket;

namespace ghostnote::app {

/// Whether this start is the first, or hands its files to the one that runs. It
/// opens its own window whenever the other does not answer: nothing here may
/// keep a song from opening.
class SingleInstance final : public QObject {
public:
    /// The files a later start names, none when it names none.
    using Asked = std::function<void(const QList<QUrl>& files)>;

    /// The starts of one `name` are one application's.
    explicit SingleInstance(QString name);

    /// This program's, for the person who runs it with the settings of `folder`,
    /// empty for theirs: another copy of it, such as one being developed, is
    /// another application.
    [[nodiscard]] static QString ownName(const QString& folder);

    /// Gives `files` to the start that runs. False when there is none or it does
    /// not answer, and this one is to open them.
    [[nodiscard]] bool handOver(const QList<QUrl>& files);
    /// Tells `asked` of every later start, and of those that came before this.
    void listen(Asked asked);

private:
    [[nodiscard]] bool first();
    void accept();
    void read(QLocalSocket& socket);

    QString name_;
    QLockFile lock_;
    QLocalServer server_;
    Asked asked_;
    QList<QList<QUrl>> waiting_; ///< asked before listen()
};

} // namespace ghostnote::app
