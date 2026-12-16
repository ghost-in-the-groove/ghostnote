// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/chat/loop.hpp>
#include <ghostnote/chat/tools.hpp>

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QUrl>

#include <array>
#include <memory>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;

namespace ghostnote::app {
class ChatKeys;

/// Only created for an open panel. No discovery, key access or connection
/// until the caller explicitly requests it.
class ChatServer final : public QObject {
    Q_OBJECT
public:
    explicit ChatServer(QObject* parent = nullptr, std::shared_ptr<ChatKeys> keys = {});
    ~ChatServer() override;

    /// Called only when the picker opens. Zero disables a service.
    void discover(std::array<quint16, 3> ports = {11434, 1234, 8080});
    /// Start a new conversation at this URL. A zero context size means
    /// the picker needs to ask for it before sending a message.
    void configure(chat::LoopOptions options);
    void setKey(const QByteArray& key);
    void eraseKey();
    void start(const QString& context, const QString& prompt);
    void reply(const chat::Reply& result);
    void cancel();

signals:
    void found(const QString& service, const QString& address, const QString& model,
               int contextTokens);
    void updated(const ghostnote::chat::LoopUpdate& update);
    void sent(qint64 bytes);
    void keyStored(bool persistent);
    void keyErased(bool removed);
    void failed(const QString& reason);

private:
    void changeKey(const QByteArray& key, bool erase);
    void deliver(chat::LoopUpdate update);
    void post(const std::string& body);
    void discardReply();
    QNetworkAccessManager* manager(bool local);
    std::shared_ptr<ChatKeys> keys_;
    std::optional<chat::Loop> loop_;
    QUrl address_;
    QByteArray key_;
    QNetworkAccessManager* local_ = nullptr;
    QNetworkAccessManager* remote_ = nullptr;
    QNetworkReply* request_ = nullptr;
    quint64 generation_ = 0;
    quint64 discovery_ = 0;
};
} // namespace ghostnote::app
