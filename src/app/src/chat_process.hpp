// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/chat/acp.hpp>

#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>

namespace ghostnote::app {
class ChatSocket;

struct ChatProgram {
    QString name;
    QString executable; ///< Empty if not on PATH.
    QStringList arguments;
    QString install; ///< Instructions only, never executed.
    QString login;
    QStringList tools;
};

/// One hosted ACP conversation. The caller owns a dedicated ChatSocket
/// (separate from any external listener) and keeps it alive until destruction.
class ChatProcess final : public QObject {
    Q_OBJECT
public:
    explicit ChatProcess(ChatSocket& socket, QObject* parent = nullptr);
    ~ChatProcess() override;
    static QList<ChatProgram> programs();
    static ChatProgram custom(const QString& command);

    /// Select a program without starting it. Supply the previous session id
    /// to resume. An empty relay path selects the CLI beside Ghostnote.
    void configure(ChatProgram program, QString session = {}, QString relay = {});
    void start(const QString& context, const QString& prompt);
    void cancel();
    void answer(const QString& id, bool allowOnce);
    void setOption(const QString& id, const QString& value);
    void stop();
    bool running() const;

signals:
    void updated(const ghostnote::chat::AcpEvent& event);
    void sent(qint64 bytes);
    void failed(const QString& reason);
    void stopped();

private:
    class Private;
    std::unique_ptr<Private> d_;
};
} // namespace ghostnote::app
