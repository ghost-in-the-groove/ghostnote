// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_controller.hpp"

#include "chat_preview.hpp"
#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

namespace ghostnote::app {
namespace {
QString asText(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}
QString describe(const chat::ToolRequest& request) {
    auto title = asText(request.name);
    if (!request.action.empty()) {
        title += QStringLiteral(" · ") + asText(request.action);
    }
    for (const auto& path : request.paths) {
        title += QLatin1Char('\n') + asText(path);
    }
    if (request.kind == chat::Kind::Change || request.kind == chat::Kind::Files) {
        title += QLatin1Char('\n') + asText(request.arguments);
    }
    return title;
}
} // namespace
ChatController::ChatController(QObject* parent)
    : QObject(parent),
      log_(QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
               .filePath(QStringLiteral("chats"))) {
    connect(
        &server_, &ChatServer::found, this,
        [this](const QString& service, const QString& address, const QString& model, int tokens) {
            choices_.append(QVariantMap{{"name", service + QStringLiteral(" · ") + model},
                                        {"url", address},
                                        {"model", model},
                                        {"tokens", tokens},
                                        {"installed", true}});
            emit choicesChanged();
        });
    connect(&server_, &ChatServer::updated, this, &ChatController::update);
    connect(&server_, &ChatServer::failed, this, &ChatController::fail);
    connect(&server_, &ChatServer::sent, this, [this](qint64 n) { bytes_ += n; });
    connect(&server_, &ChatServer::keyStored, this, [this](bool stored) {
        if (!stored) {
            log_.append(QStringLiteral("notice"),
                        tr("The key will only be available until the application closes."));
        }
    });
}
ChatController::~ChatController() {
    if (active_) {
        stop();
    }
    if (socket_) {
        socket_->setRetire({});
    }
    process_.reset();
    socket_.reset();
}
QString ChatController::externalCommand() const {
    QString path = QCoreApplication::applicationDirPath() + QStringLiteral("/ghostnote-cli");
#ifdef Q_OS_WIN
    path += QStringLiteral(".exe");
#endif
    return QStringLiteral("\"%1\" mcp").arg(QDir::toNativeSeparators(path));
}
void ChatController::restorePermissions(const QString& identity) {
    serviceKey_ =
        QStringLiteral("chat/edit/") +
        QString::fromLatin1(
            QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha256).toHex());
    permissions_.service = QSettings().value(serviceKey_, false).toBool();
}
void ChatController::setServiceEdits(bool enabled) {
    if (serviceKey_.isEmpty() || active_) {
        return;
    }
    permissions_.service = enabled;
    permissions_.conversation = false;
    QSettings().setValue(serviceKey_, enabled);
    emit changed();
}
void ChatController::watchRequests(DocumentSet* documents) {
    auto watchHistory = [this, documents] {
        disconnect(historyChanged_);
        host_->forgetUndo();
        historyChanged_ = connect(documents->current(), &ScoreDocument::historyChanged, this,
                                  &ChatController::changed, Qt::QueuedConnection);
        emit changed();
    };
    watchHistory();
    connect(documents, &DocumentSet::currentChanged, this, watchHistory);
    socket_->setRetire([this](const QString& id) {
        if (std::erase_if(asks_, [&](const Ask& ask) { return ask.socketId == id; })) {
            if (socket_->external()) {
                host_->finishTurn();
            }
            emit changed();
        }
    });
}
bool ChatController::listen(DocumentSet* documents, AudioController* audio) {
    if (!documents || host_) {
        return false;
    }
    destination_ = tr("From outside");
    log_.provider = destination_;
    host_ = std::make_unique<ChatHost>(*documents, audio, [this](const chat::ToolRequest& r) {
        if (!asks_.empty()) {
            return false;
        }
        host_->beginTurn(r.name);
        log_.append(QStringLiteral("tool"), asText(r.name), asText(r.arguments));
        emit outsideRequest();
        return permissions_.allows(r.kind, r.name);
    });
    host_->setFileDialog([this](const QString& action, const QString& format) {
        emit fileRequested(action, format);
        return true;
    });
    socket_ = std::make_unique<ChatSocket>(*host_);
    watchRequests(documents);
    socket_->setAsk([this](const QString& id, const chat::ToolRequest& r) {
        if (!asks_.empty()) {
            return false;
        }
        // Outside callers share a listener, never a conversation grant.
        request(
            describe(r), false,
            [this, id](bool yes) {
                (void)socket_->answer(id, yes);
                host_->finishTurn();
            },
            id);
        return true;
    });
    connect(documents, &DocumentSet::currentChanged, this, [this] {
        if (!asks_.empty()) {
            answer(false, false);
        }
        permissions_.conversation = false;
    });
    return socket_->setExternal(true);
}
void ChatController::attach(DocumentSet* documents, AudioController* audio) {
    if (!documents || host_) {
        return;
    }
    host_ = std::make_unique<ChatHost>(*documents, audio,
                                       [this](const chat::ToolRequest& r) { return allowed(r); });
    host_->setFileDialog([this](const QString& action, const QString& format) {
        emit fileRequested(action, format);
        return true;
    });
    socket_ = std::make_unique<ChatSocket>(*host_);
    watchRequests(documents);
    socket_->setAsk([this](const QString& id, const chat::ToolRequest& r) {
        if (!active_) {
            return false;
        }
        std::vector<std::string> editSteps;
        if (r.kind == chat::Kind::Change && !r.steps.empty()) {
            editSteps.assign(r.steps.begin(), r.steps.end());
        }
        request(
            describe(r), r.kind == chat::Kind::Change,
            [this, id](bool yes) { (void)socket_->answer(id, yes); }, id, std::nullopt,
            std::move(editSteps));
        return true;
    });
    process_ = std::make_unique<ChatProcess>(*socket_);
    connect(process_.get(), &ChatProcess::updated, this, &ChatController::acp);
    connect(process_.get(), &ChatProcess::sent, this, [this](qint64 n) { bytes_ += n; });
    connect(process_.get(), &ChatProcess::failed, this, &ChatController::fail);
    connect(documents, &DocumentSet::currentChanged, this, [this] {
        if (active_) {
            stop();
        }
        newChat();
    });
}
void ChatController::copyReply(int row) const {
    const auto index = log_.index(row);
    if (log_.data(index, ChatLog::Speaker).toString() == QStringLiteral("answer")) {
        QGuiApplication::clipboard()->setText(log_.data(index, ChatLog::Body).toString());
    }
}

QString ChatController::promptBefore(int row) const {
    for (int i = row - 1; i >= 0; --i) {
        const auto index = log_.index(i);
        if (log_.data(index, ChatLog::Speaker).toString() == QStringLiteral("player")) {
            return log_.data(index, ChatLog::Body).toString();
        }
    }
    return {};
}

QVariantMap ChatController::previewEdit(quint32 number) const {
    if (!host_ || !number || number != requestNumber() || !repeatable()) {
        return {};
    }
    const auto& pending = asks_.front();
    const auto steps = pending.prepared ? pending.prepared->editSteps()
                                        : std::span<const std::string>(pending.editSteps);
    return steps.empty() ? QVariantMap{} : chatPreview(*host_, steps);
}

QString ChatController::usage() const {
    const auto sent = tr("%1 bytes sent").arg(bytes_);
    return usage_.isEmpty() ? sent : sent + QStringLiteral("  ") + usage_;
}
void ChatController::discover() {
    if (active_) {
        return;
    }
    choices_.clear();
    programs_ = ChatProcess::programs();
    for (const auto& program : programs_) {
        choices_.append(QVariantMap{{"name", program.name},
                                    {"installed", !program.executable.isEmpty()},
                                    {"install", program.install}});
    }
    emit choicesChanged();
    server_.discover();
}
void ChatController::select(ChatProgram program, const QString& session) {
    program_ = std::move(program);
    local_ = false;
    destination_ = program_.name;
    restorePermissions(QStringLiteral("acp/") + program_.executable + QChar(0) +
                       program_.arguments.join(QChar(0)));
    process_->configure(program_, session);
    emit changed();
}
void ChatController::choose(int index) {
    if (active_ || !process_ || index < 0 || index >= choices_.size()) {
        return;
    }
    if (index < programs_.size()) {
        const auto program = programs_[index];
        if (program.executable.isEmpty()) {
            return;
        }
        clearConversation();
        select(program, {});
    } else {
        const auto item = choices_[index].toMap();
        chooseServer(item["url"].toString(), item["model"].toString(), item["tokens"].toInt(), {});
    }
}
void ChatController::chooseCustom(const QString& command) {
    if (active_ || !process_ || command.trimmed().isEmpty()) {
        return;
    }
    auto custom = ChatProcess::custom(command);
    if (custom.executable.isEmpty()) {
        fail(tr("The selected program could not be found."));
        return;
    }
    clearConversation();
    select(std::move(custom), {});
}
void ChatController::chooseServer(const QString& url, const QString& model, int tokens,
                                  const QString& key) {
    if (active_ || !process_) {
        return;
    }
    if (!chat::allowedChatAddress(url.toStdString()) || model.trimmed().isEmpty() || tokens <= 0) {
        fail(tr("Enter a secure address, a model and a context size."));
        return;
    }
    clearConversation();
    local_ = true;
    settings_ = {url.toStdString(), model.toStdString(), static_cast<std::size_t>(tokens),
                 instructions_.toStdString()};
    server_.configure(settings_);
    if (!key.isEmpty()) {
        server_.setKey(key.toUtf8());
    }
    restorePermissions(QStringLiteral("server/") + url + QChar(0) + model);
    destination_ = QUrl(url).host() + QStringLiteral(" · ") + model;
    emit changed();
}
void ChatController::eraseKey() {
    if (local_ && !active_) {
        server_.eraseKey();
    }
}
void ChatController::setOption(const QString& id, const QString& value) {
    if (process_ && !local_ && !active_) {
        process_->setOption(id, value);
    }
}
void ChatController::clearConversation() {
    context_.reset();
    if (host_) {
        host_->forgetUndo();
    }
    if (process_) {
        process_->stop();
    }
    server_.cancel();
    asks_.clear();
    permissions_.conversation = false;
    readOnly_ = false;
    undoRow_ = -1;
    options_.clear();
    log_.clear();
    bytes_ = 0;
    usage_.clear();
}
void ChatController::newChat() {
    if (active_) {
        return;
    }
    clearConversation();
    if (local_) {
        settings_.playerInstructions = instructions_.toStdString();
        server_.configure(settings_);
    } else if (process_ && !program_.executable.isEmpty()) {
        process_->configure(program_);
    }
    emit changed();
}
void ChatController::openHistory(int index) {
    if (active_ || !process_) {
        return;
    }
    clearConversation();
    if (!log_.load(index)) {
        newChat();
        return;
    }
    if (!log_.session.isEmpty()) {
        for (const auto& program : ChatProcess::programs()) {
            if (program.name == log_.provider && !program.executable.isEmpty()) {
                select(program, log_.session);
                return;
            }
        }
    }
    readOnly_ = true;
    emit changed();
}
void ChatController::removeHistory(int index) {
    if (active_) {
        return;
    }
    if (index < 0) {
        log_.eraseAll();
    } else {
        log_.erase(index);
    }
    if (!log_.rowCount()) {
        newChat();
    }
}
QString ChatController::previewContext(const QString& prompt) const {
    try {
        return host_ ? asText(context_.preview(*host_, prompt.toStdString(), contextScope_))
                     : QString{};
    } catch (const std::exception&) {
        return {};
    }
}
QStringList ChatController::contextSuggestions(const QString& prefix) const {
    QStringList items;
    if (host_ && contextScope_ && prefix.startsWith('@')) {
        try {
            for (const auto& suggestion : context_.suggestions(*host_, prefix.toStdString())) {
                items.append(asText(suggestion));
            }
        } catch (const std::exception&) {
            return {};
        }
    }
    return items;
}
bool ChatController::send(const QString& prompt) {
    if (active_ || !host_ || prompt.trimmed().isEmpty() || destination_.isEmpty()) {
        return false;
    }
    if (readOnly_) {
        return false;
    }
    try {
        const auto context = asText(context_.compose(*host_, prompt.toStdString(), contextScope_));
        host_->beginTurn(prompt.toStdString());
        active_ = true;
        bytes_ = 0;
        usage_.clear();
        log_.provider = destination_;
        log_.append(QStringLiteral("player"), prompt);
        emit changed();
        if (local_) {
            server_.start(context, prompt);
        } else {
            const auto payload =
                instructions_.isEmpty() ? prompt : instructions_ + QStringLiteral("\n\n") + prompt;
            process_->start(context, payload);
        }
        return true;
    } catch (const std::exception&) {
        context_.rollback();
        fail(tr("Open a score to start a conversation."));
        return false;
    }
}
void ChatController::finish() {
    log_.flush();
    active_ = false;
    if (socket_) {
        socket_->denyPending();
    }
    asks_.clear();
    host_->finishTurn();
    if (host_->turnEdited()) {
        std::size_t count = 0;
        for (const auto& range : host_->lastMeasures()) {
            count += range.last - range.first + 1;
        }
        undoRow_ = log_.rowCount();
        log_.append(QStringLiteral("edit"),
                    count ? tr("Measures edited: %1").arg(count) : tr("Score edited"), usage());
    } else {
        log_.append(QStringLiteral("usage"), usage());
    }
    emit changed();
}
void ChatController::fail(const QString& error) {
    if (active_) {
        context_.rollback();
    }
    if (active_ && !host_->failTurn()) {
        log_.append(QStringLiteral("notice"), tr("An intervening edit prevented a full undo."));
    }
    active_ = false;
    if (socket_) {
        socket_->denyPending();
    }
    asks_.clear();
    log_.append(QStringLiteral("notice"), error);
    emit changed();
}
void ChatController::stop() {
    if (!active_) {
        return;
    }
    context_.rollback();
    finish();
    if (local_) {
        server_.cancel();
    } else {
        process_->cancel();
    }
    log_.append(QStringLiteral("notice"), tr("Stopped. Completed edits are still in the score."));
}
void ChatController::undo() {
    if (!active_ && host_ && !readOnly_) {
        log_.append(QStringLiteral("notice"), host_->undoTurn()
                                                  ? tr("Undid the turn.")
                                                  : tr("This turn is no longer the latest edit."));
        emit changed();
    }
}
bool ChatController::allowed(const chat::ToolRequest& r) {
    if (!active_) {
        return false;
    }
    if (!local_) {
        log_.append(QStringLiteral("tool"), asText(r.name), asText(r.arguments));
    }
    return permissions_.allows(r.kind, r.name);
}
void ChatController::request(QString title, bool repeat, std::function<void(bool)> respond,
                             QString socketId, std::optional<chat::PreparedCall> prepared,
                             std::vector<std::string> editSteps) {
    asks_.push_back({std::move(title), repeat, std::move(respond), std::move(socketId),
                     ++nextRequest_, std::move(prepared), std::move(editSteps)});
    emit changed();
}
void ChatController::answer(bool yes, bool remember) {
    if (asks_.empty()) {
        return;
    }
    auto pending = std::move(asks_.front());
    asks_.pop_front();
    if (!pending.socketId.isEmpty() && !socket_->pending(pending.socketId)) {
        emit changed();
        return;
    }
    if (pending.repeatable && yes && remember &&
        !permissions_.askTools.contains(QStringLiteral("edit"))) {
        permissions_.conversation = true;
    }
    if (pending.prepared) {
        if (!yes) {
            server_.reply({"Permission denied", true});
        } else {
            const auto reply = pending.prepared->execute(*host_);
            log_.append(QStringLiteral("tool"), asText(pending.prepared->name()),
                        asText(pending.prepared->arguments()) + "\n" + asText(reply.text));
            server_.reply(reply);
        }
    } else {
        pending.respond(yes);
    }
    emit changed();
}
void ChatController::tool(chat::LoopCall call) {
    if (!active_) {
        return;
    }
    auto prepared = chat::prepareTool(call.name, std::move(call.arguments));
    if (!prepared) {
        log_.append(QStringLiteral("tool"), asText(call.name), asText(prepared.error().text));
        server_.reply(prepared.error());
        return;
    }
    if (!allowed(prepared->request())) {
        const bool repeat = prepared->kind() == chat::Kind::Change;
        const auto title = describe(prepared->request());
        request(title, repeat, {}, {}, std::move(*prepared));
        return;
    }
    const auto reply = prepared->execute(*host_);
    log_.append(QStringLiteral("tool"), asText(prepared->name()),
                asText(prepared->arguments()) + "\n" + asText(reply.text));
    server_.reply(reply);
}
void ChatController::update(const chat::LoopUpdate& event) {
    if (!active_) {
        return;
    }
    if (!event.text.empty()) {
        log_.stream(asText(event.text));
    }
    if (event.promptTokens || event.completionTokens) {
        usage_ =
            tr("%1 input, %2 output tokens").arg(event.promptTokens).arg(event.completionTokens);
    }
    if (event.call) {
        tool(*event.call);
    } else if (event.done) {
        finish();
    }
}
void ChatController::acp(const chat::AcpEvent& event) {
    const auto id = asText(event.id);
    const auto text = asText(event.text);
    const auto details = asText(event.details);
    if (event.kind == "ready") {
        log_.session = id;
    }
    if (event.kind == "ready" || event.kind == "options") {
        const auto data = QJsonDocument::fromJson(details.toUtf8());
        options_ = data.isArray() ? data.array().toVariantList()
                                  : data.object().value("configOptions").toArray().toVariantList();
        emit changed();
        return;
    }
    if (!active_) {
        return;
    }
    if (event.kind == "message" || event.kind == "thought") {
        log_.stream(text, event.kind == "thought");
    } else if (event.kind == "permission") {
        request(text + "\n" + details, false, [this, id](bool yes) { process_->answer(id, yes); });
    } else if (event.kind == "usage") {
        usage_ = details;
    } else if (event.kind == "done") {
        if (!details.isEmpty()) {
            usage_ = details;
        }
        finish();
    } else if (event.kind == "error" || event.kind == "login" || event.kind == "readOnly") {
        readOnly_ = event.kind == "readOnly";
        fail(text.isEmpty() ? tr("Start a new chat to continue.") : text);
    } else if (event.kind == "tool" || event.kind == "plan") {
        log_.append(QStringLiteral("tool"), text.isEmpty() ? asText(event.kind) : text, details);
    }
}
} // namespace ghostnote::app
