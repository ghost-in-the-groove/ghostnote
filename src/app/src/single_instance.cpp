// SPDX-License-Identifier: AGPL-3.0-or-later
#include "single_instance.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QThread>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <utility>

namespace ghostnote::app {
namespace {

constexpr qint64 kLongest = 1 << 20; // bytes: thousands of paths
constexpr int kStarts = 5000;        // ms a start has to begin listening
constexpr int kAnswers = 5000;       // ms it has to take the files, its window opening

} // namespace

// A message is the URL of each file and a line's end, and an empty line.

SingleInstance::SingleInstance(QString name)
    : name_(std::move(name)),
      lock_(QDir(QDir::tempPath()).filePath(name_ + QStringLiteral(".lock"))) {
    lock_.setStaleLockTime(0); // it is held for as long as its process lives
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server_, &QLocalServer::newConnection, this, &SingleInstance::accept);
}

QString SingleInstance::ownName(const QString& folder) {
    const QString place = QCoreApplication::applicationFilePath() +
                          QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
                          folder;
    return QStringLiteral("ghostnote-") +
           QString::fromLatin1(QCryptographicHash::hash(place.toUtf8(), QCryptographicHash::Sha256)
                                   .toHex()
                                   .left(16));
}

bool SingleInstance::first() {
    if (!lock_.tryLock(0)) {
        return false;
    }
    QLocalServer::removeServer(name_); // left by one that ended badly
    server_.listen(name_);             // else each later start has its own window
    return true;
}

bool SingleInstance::handOver(const QList<QUrl>& files) {
    if (first()) {
        return false;
    }
    // Several files opened together from the desktop start one each: the first
    // of them may not listen yet.
    QLocalSocket socket;
    QElapsedTimer clock;
    clock.start();
    while (true) {
        socket.connectToServer(name_);
        if (socket.waitForConnected(200)) {
            break;
        }
        if (first()) {
            return false; // the other ended meanwhile
        }
        if (clock.elapsed() > kStarts) {
            return false;
        }
        QThread::msleep(50);
    }
#ifdef Q_OS_WIN
    // Windows lets only the program a person just started come to the front.
    AllowSetForegroundWindow(ASFW_ANY);
#endif
    QByteArray message;
    for (const QUrl& file : files) {
        message += file.toEncoded() + '\n';
    }
    socket.write(message + '\n');
    if (socket.waitForReadyRead(kAnswers) && socket.read(1) == "1") {
        return true;
    }
    static_cast<void>(first());
    return false;
}

void SingleInstance::listen(Asked asked) {
    asked_ = std::move(asked);
    for (const QList<QUrl>& files : std::exchange(waiting_, {})) {
        asked_(files);
    }
}

void SingleInstance::accept() {
    while (QLocalSocket* const socket = server_.nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { read(*socket); });
        read(*socket); // what came with the connection
    }
}

void SingleInstance::read(QLocalSocket& socket) {
    const QByteArray message = socket.peek(kLongest);
    if (message != "\n" && !message.endsWith("\n\n")) {
        if (message.size() == kLongest) {
            socket.abort();
        }
        return; // the rest is on its way
    }
    socket.readAll();
    QList<QUrl> files;
    for (const QByteArray& line : message.split('\n')) {
        if (const QUrl file = QUrl::fromEncoded(line); file.isLocalFile()) {
            files.append(file);
        }
    }
    if (asked_) {
        asked_(files);
    } else {
        waiting_.append(files);
    }
    socket.write("1");
    socket.flush();
}

} // namespace ghostnote::app
