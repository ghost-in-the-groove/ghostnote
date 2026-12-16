// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/chat/mcp.hpp>

#include <QLocalServer>
#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <utility>

class QLocalSocket;

namespace ghostnote::app {

/// One private endpoint per conversation. A separate instance serves
/// outside programs, only while the player has opted in (ADR-0452).
class ChatSocket final : public QObject {
public:
    using Ask = std::function<bool(const QString& id, const chat::ToolRequest&)>;
    explicit ChatSocket(chat::Host& host, QObject* parent = nullptr);
    ~ChatSocket() override;

    [[nodiscard]] bool start();
    void stop();
    [[nodiscard]] bool listening() const { return server_.isListening(); }
    [[nodiscard]] QString name() const { return server_.fullServerName(); }
    [[nodiscard]] QString token() const { return QString::fromLatin1(token_); }
    [[nodiscard]] bool external() const { return !file_.isEmpty(); }
    [[nodiscard]] bool setExternal(bool enabled, const QString& file = {});
    void setAsk(Ask ask) { ask_ = std::move(ask); }
    [[nodiscard]] bool answer(const QString& id, bool allow);

private:
    struct Client;
    void accept();
    void read(QLocalSocket& socket);
    static void send(QLocalSocket& socket, const std::string& answer);

    chat::Host& host_;
    QLocalServer server_;
    QByteArray token_;
    QString file_;
    Ask ask_;
    std::uint64_t next_ = 0;
    std::unordered_map<QLocalSocket*, std::shared_ptr<Client>> clients_;
};

} // namespace ghostnote::app
