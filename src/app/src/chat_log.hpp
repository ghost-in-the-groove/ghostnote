// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <QAbstractListModel>
#include <QStringList>
#include <QTime>
#include <QTimer>
#include <QVector>

namespace ghostnote::app {
class ChatLog final : public QAbstractListModel {
public:
    enum Role { Speaker = Qt::UserRole + 1, Body, Details, Time };
    explicit ChatLog(QString directory);
    ~ChatLog() override;
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void append(QString role, QString text, QString details = {});
    void stream(const QString& piece, bool thought = false);
    void flush();
    void clear();
    /// Redirect a measurement to a temporary directory before the first turn.
    void isolate(const QString& directory) {
        clear();
        directory_ = directory;
    }
    QStringList titles() const;
    bool load(int row);
    void erase(int row);
    void eraseAll();
    QString session;
    QString provider;

private:
    struct Line {
        QString role, body, details;
        QTime time{};
    };
    void publish();
    QStringList files() const;
    void saveLine(const Line& line);
    QString directory_;
    QString path_;
    QVector<Line> lines_;
    QTimer frame_;
    QString pending_;
    bool thought_ = false;
    bool streaming_ = false;
};
} // namespace ghostnote::app
