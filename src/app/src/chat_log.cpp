// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_log.hpp"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

namespace ghostnote::app {
namespace {
constexpr int kKeep = 200;
constexpr qint64 kLineLimit = 4 * 1024 * 1024;
QJsonObject readLine(QFile& file) {
    return QJsonDocument::fromJson(file.readLine(kLineLimit)).object();
}
} // namespace
ChatLog::ChatLog(QString directory) : directory_(std::move(directory)) {
    frame_.setSingleShot(true);
    connect(&frame_, &QTimer::timeout, this, &ChatLog::publish);
}
ChatLog::~ChatLog() {
    flush();
}
int ChatLog::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(lines_.size());
}
QVariant ChatLog::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) {
        return {};
    }
    const auto& line = lines_.at(index.row());
    switch (role) {
    case Speaker:
        return line.role;
    case Body:
        return line.body;
    case Details:
        return line.details;
    case Time:
        return line.time.toString(QStringLiteral("HH:mm"));
    default:
        return {};
    }
}
QHash<int, QByteArray> ChatLog::roleNames() const {
    return {{Speaker, "speaker"}, {Body, "bodyText"}, {Details, "details"}, {Time, "replyTime"}};
}
QStringList ChatLog::files() const {
    if (directory_.isEmpty()) {
        return {};
    }
    const QDir folder(directory_);
    const auto names =
        folder.entryList({QStringLiteral("*.jsonl")}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    QStringList paths;
    for (const auto& name : names) {
        if (!QUuid(name.chopped(6)).isNull()) {
            paths.append(folder.filePath(name));
        }
    }
    return paths;
}
void ChatLog::saveLine(const Line& line) {
    if (directory_.isEmpty()) {
        return;
    }
    if (path_.isEmpty()) {
        QDir folder(directory_);
        if (!folder.mkpath(QStringLiteral("."))) {
            return;
        }
        const auto old = files();
        for (qsizetype i = kKeep - 1; i < old.size(); ++i) {
            QFile::remove(old[i]);
        }
        path_ = folder.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) +
                                QStringLiteral(".jsonl"));
    }
    QFile file(path_);
    if (file.open(QIODevice::WriteOnly | QIODevice::Append,
                  QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        QJsonObject entry{{QStringLiteral("role"), line.role},
                          {QStringLiteral("text"), line.body},
                          {QStringLiteral("details"), line.details},
                          {QStringLiteral("session"), session},
                          {QStringLiteral("provider"), provider}};
        if (line.time.isValid()) {
            entry.insert(QStringLiteral("time"), line.time.toString(Qt::ISODate));
        }
        file.write(QJsonDocument(entry).toJson(QJsonDocument::Compact) + '\n');
    }
}
void ChatLog::append(QString role, QString text, QString details) {
    flush();
    beginInsertRows({}, rowCount(), rowCount());
    lines_.append(Line{std::move(role), std::move(text), std::move(details)});
    endInsertRows();
    saveLine(lines_.back());
}
void ChatLog::stream(const QString& piece, bool thought) {
    if (piece.isEmpty()) {
        return;
    }
    if (thought_ != thought) {
        flush();
        thought_ = thought;
    }
    pending_ += piece;
    if (!frame_.isActive()) {
        frame_.start(16);
    }
}
void ChatLog::publish() {
    if (pending_.isEmpty()) {
        return;
    }
    if (!streaming_) {
        beginInsertRows({}, rowCount(), rowCount());
        lines_.append(
            thought_
                ? Line{QStringLiteral("thought"), {}, std::move(pending_)}
                : Line{QStringLiteral("answer"), std::move(pending_), {}, QTime::currentTime()});
        streaming_ = true;
        endInsertRows();
    } else {
        (thought_ ? lines_.back().details : lines_.back().body) += pending_;
        const auto last = index(rowCount() - 1);
        emit dataChanged(last, last, {thought_ ? Details : Body});
    }
    pending_.clear();
}
void ChatLog::flush() {
    frame_.stop();
    publish();
    if (streaming_) {
        saveLine(lines_.back());
        streaming_ = false;
    }
}
void ChatLog::clear() {
    flush();
    beginResetModel();
    lines_.clear();
    path_.clear();
    session.clear();
    provider.clear();
    endResetModel();
}
QStringList ChatLog::titles() const {
    QStringList result;
    for (const auto& path : files()) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            result.append(
                readLine(file).value(QStringLiteral("text")).toString().simplified().left(80));
        } else {
            result.append(QString());
        }
    }
    return result;
}
bool ChatLog::load(int row) {
    flush();
    const auto paths = files();
    if (row < 0 || row >= paths.size()) {
        return false;
    }
    QFile file(paths[row]);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024 * 1024) {
        return false;
    }
    clear();
    beginResetModel();
    path_ = paths[row];
    while (!file.atEnd() && lines_.size() < 20000) {
        const auto entry = readLine(file);
        if (entry.isEmpty()) {
            continue;
        }
        session = entry.value(QStringLiteral("session")).toString();
        provider = entry.value(QStringLiteral("provider")).toString();
        lines_.append(
            Line{entry.value(QStringLiteral("role")).toString(),
                 entry.value(QStringLiteral("text")).toString(),
                 entry.value(QStringLiteral("details")).toString(),
                 QTime::fromString(entry.value(QStringLiteral("time")).toString(), Qt::ISODate)});
    }
    endResetModel();
    return true;
}
void ChatLog::erase(int row) {
    const auto paths = files();
    if (row < 0 || row >= paths.size()) {
        return;
    }
    if (path_ == paths[row]) {
        clear();
    }
    QFile::remove(paths[row]);
}
void ChatLog::eraseAll() {
    clear();
    for (const auto& path : files()) {
        QFile::remove(path);
    }
}
} // namespace ghostnote::app
