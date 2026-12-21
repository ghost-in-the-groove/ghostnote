// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/chat/message_context.hpp>

#include "audio_controller.hpp"
#include "chat_host.hpp"
#include "chat_log.hpp"
#include "chat_permissions.hpp"
#include "chat_process.hpp"
#include "chat_server.hpp"
#include "chat_socket.hpp"
#include "document_set.hpp"
#include <QPointer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::app {
class ChatController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QAbstractItemModel* messages READ messages CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString destination READ destination NOTIFY changed)
    Q_PROPERTY(QString speakerName READ speakerName NOTIFY changed)
    Q_PROPERTY(QString usage READ usage NOTIFY changed)
    Q_PROPERTY(QVariantList choices READ choices NOTIFY choicesChanged)
    Q_PROPERTY(QString ask READ ask NOTIFY changed)
    Q_PROPERTY(quint32 requestNumber READ requestNumber NOTIFY changed)
    Q_PROPERTY(bool repeatable READ repeatable NOTIFY changed)
    Q_PROPERTY(int contextScope MEMBER contextScope_ NOTIFY changed)
    Q_PROPERTY(QString instructions MEMBER instructions_ NOTIFY changed)
    Q_PROPERTY(QStringList askTools READ askTools WRITE setAskTools NOTIFY askToolsChanged)
    Q_PROPERTY(bool allowEditsForService READ serviceEdits WRITE setServiceEdits NOTIFY changed)
    Q_PROPERTY(bool externalEnabled MEMBER externalEnabled_ NOTIFY externalChanged)
    Q_PROPERTY(QString externalCommand READ externalCommand CONSTANT)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(int undoRow READ undoRow NOTIFY changed)
    Q_PROPERTY(bool historyOnly READ historyOnly NOTIFY changed)
    Q_PROPERTY(QVariantList options MEMBER options_ NOTIFY changed)
public:
    explicit ChatController(QObject* parent = nullptr);
    ~ChatController() override;
    QAbstractItemModel* messages() { return &log_; }
    bool canUndo() const { return host_ && !readOnly_ && !active_ && host_->canUndoTurn(); }
    bool historyOnly() const { return readOnly_; }
    int undoRow() const { return canUndo() ? undoRow_ : -1; }
    QStringList askTools() const { return permissions_.askTools; }
    void setAskTools(QStringList tools) {
        if (permissions_.askTools != tools) {
            permissions_.askTools = std::move(tools);
            emit askToolsChanged();
        }
    }
    bool serviceEdits() const { return permissions_.service; }
    void setServiceEdits(bool enabled);
    QString externalCommand() const;
    Q_INVOKABLE bool listen(DocumentSet* documents, AudioController* audio);
    bool busy() const { return active_; }
    QString destination() const { return destination_; }
    QString speakerName() const { return readOnly_ ? log_.provider : destination_; }
    Q_INVOKABLE void copyReply(int row) const;
    Q_INVOKABLE QString promptBefore(int row) const;
    Q_INVOKABLE QVariantMap previewEdit(quint32 number) const;
    QString usage() const;
    QVariantList choices() const { return choices_; }
    QString ask() const { return asks_.empty() ? QString() : asks_.front().title; }
    quint32 requestNumber() const { return asks_.empty() ? 0 : asks_.front().number; }
    bool repeatable() const { return !asks_.empty() && asks_.front().repeatable; }
    Q_INVOKABLE void attach(DocumentSet* documents, AudioController* audio);
    Q_INVOKABLE void discover();
    Q_INVOKABLE void choose(int index);
    Q_INVOKABLE void chooseCustom(const QString& command);
    Q_INVOKABLE void chooseServer(const QString& url, const QString& model, int tokens,
                                  const QString& key);
    Q_INVOKABLE void eraseKey();
    Q_INVOKABLE void setOption(const QString& id, const QString& value);
    Q_INVOKABLE void newChat();
    Q_INVOKABLE QStringList history() const { return log_.titles(); }
    Q_INVOKABLE void openHistory(int index);
    Q_INVOKABLE void removeHistory(int index);
    Q_INVOKABLE QString previewContext(const QString& prompt) const;
    Q_INVOKABLE QStringList contextSuggestions(const QString& prefix) const;
    Q_INVOKABLE bool send(const QString& prompt);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void undo();
    void answer(bool yes, bool remember);
    Q_INVOKABLE void decide(quint32 number, bool yes, bool remember) {
        if (number == requestNumber()) {
            answer(yes, remember);
        }
    }
signals:
    void changed();
    void choicesChanged();
    void externalChanged();
    void askToolsChanged();
    void outsideRequest();
    void fileRequested(const QString& action, const QString& format);

private:
    struct Ask {
        QString title;
        bool repeatable;
        std::function<void(bool)> respond;
        QString socketId;
        quint32 number;
        std::optional<chat::PreparedCall> prepared;
        std::vector<std::string> editSteps;
    };
    void fail(const QString& error);
    void finish();
    void update(const chat::LoopUpdate& event);
    void acp(const chat::AcpEvent& event);
    void tool(chat::LoopCall call);
    void select(ChatProgram program, const QString& session);
    void request(QString title, bool repeatable, std::function<void(bool)> respond,
                 QString socketId = {}, std::optional<chat::PreparedCall> prepared = std::nullopt,
                 std::vector<std::string> editSteps = {});
    void watchRequests(DocumentSet* documents);
    QMetaObject::Connection historyChanged_;
    quint32 nextRequest_ = 0;
    void clearConversation();
    bool allowed(const chat::ToolRequest& request);
    void restorePermissions(const QString& identity);
    int contextScope_ = 1;
    chat::MessageContext context_;
    ChatLog log_;
    ChatServer server_;
    std::unique_ptr<ChatHost> host_;
    std::unique_ptr<ChatSocket> socket_;
    std::unique_ptr<ChatProcess> process_;
    ChatProgram program_;
    QList<ChatProgram> programs_;
    QVariantList choices_;
    QVariantList options_;
    QString destination_;
    QString instructions_;
    ChatPermissions permissions_;
    QString serviceKey_;
    bool externalEnabled_ = false;
    std::deque<Ask> asks_;
    chat::LoopOptions settings_{};
    bool active_ = false;
    bool local_ = false;
    int undoRow_ = -1;
    bool readOnly_ = false;
    qint64 bytes_ = 0;
    QString usage_;
};
} // namespace ghostnote::app
