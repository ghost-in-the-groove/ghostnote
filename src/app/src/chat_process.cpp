// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_process.hpp"

#include "chat_socket.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace ghostnote::app {
namespace {
constexpr int kIdleMs = 10 * 60 * 1000;
constexpr qint64 kLineLimit = (1 << 20) + 2;

ChatProgram program(const QString& name, const QString& exe, const QStringList& arguments,
                    const QString& install, const QString& login, const QString& prefix) {
    ChatProgram result{name, QStandardPaths::findExecutable(exe), arguments, install, login, {}};
    for (const auto* tool : {"context", "read", "find", "edit", "play", "view", "render", "file"}) {
        result.tools.append(prefix + QString::fromLatin1(tool));
    }
    return result;
}

QString cli() {
#ifdef Q_OS_WIN
    return QCoreApplication::applicationDirPath() + QStringLiteral("/ghostnote-cli.exe");
#else
    return QCoreApplication::applicationDirPath() + QStringLiteral("/ghostnote-cli");
#endif
}

// Group the process at creation so even a relay spawned before the first
// response is owned by this conversation.
class Children {
public:
#ifdef Q_OS_WIN
    bool prepare(QProcess& process) {
        job_ = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job_ || !SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &info,
                                              sizeof(info))) {
            return false;
        }
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 2, 0, &bytes);
        attributes_.resize(bytes);
        auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes_.data());
        if (!InitializeProcThreadAttributeList(list, 2, 0, &bytes)) {
            return false;
        }
        start_.lpAttributeList = list;
        if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job_, sizeof(job_),
                                       nullptr, nullptr)) {
            return false;
        }
        process.setCreateProcessArgumentsModifier([this](QProcess::CreateProcessArguments* args) {
            start_.StartupInfo = *args->startupInfo;
            start_.StartupInfo.cb = sizeof(start_);
            handles_ = {start_.StartupInfo.hStdInput, start_.StartupInfo.hStdOutput,
                        start_.StartupInfo.hStdError};
            if (!UpdateProcThreadAttribute(start_.lpAttributeList, 0,
                                           PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles_.data(),
                                           sizeof(handles_), nullptr, nullptr)) {
                // Refuse to start if inherited handles cannot be restricted.
                start_.StartupInfo.cb = 0;
            }
            args->startupInfo = &start_.StartupInfo;
            args->flags |= EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW;
        });
        return true;
    }
    void close() {
        if (job_) {
            CloseHandle(std::exchange(job_, nullptr));
        }
        if (start_.lpAttributeList) {
            DeleteProcThreadAttributeList(std::exchange(start_.lpAttributeList, nullptr));
        }
    }

private:
    HANDLE job_ = nullptr;
    STARTUPINFOEXW start_{};
    std::array<HANDLE, 3> handles_{};
    std::vector<unsigned char> attributes_;
#else
    bool prepare(QProcess& process) {
        process.setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession |
                                         QProcess::UnixProcessFlag::CloseFileDescriptors);
        QObject::connect(&process, &QProcess::started, &process,
                         [this, &process] { group_ = static_cast<pid_t>(process.processId()); });
        return true;
    }
    void close() {
        if (group_ > 0) {
            ::kill(-group_, SIGKILL);
            group_ = 0;
        }
    }

private:
    pid_t group_ = 0;
#endif
};
} // namespace

QList<ChatProgram> ChatProcess::programs() {
    QList<ChatProgram> available{
        program(QStringLiteral("Claude Code"), QStringLiteral("claude-acp"), {},
                QStringLiteral("npm install -g @agentclientprotocol/claude-agent-acp"),
                QStringLiteral("claude auth login"), QStringLiteral("mcp__ghostnote__")),
        program(QStringLiteral("Codex"), QStringLiteral("codex-acp"), {},
                QStringLiteral("npm install -g @agentclientprotocol/codex-acp"),
                QStringLiteral("codex login"), QStringLiteral("mcp__ghostnote__")),
        program(QStringLiteral("Gemini CLI"), QStringLiteral("gemini"), {QStringLiteral("--acp")},
                QStringLiteral("npm install -g @google/gemini-cli"), QStringLiteral("gemini"),
                QStringLiteral("ghostnote__")),
        program(QStringLiteral("OpenCode"), QStringLiteral("opencode"), {QStringLiteral("acp")},
                QStringLiteral("npm install -g opencode-ai"), QStringLiteral("opencode auth login"),
                QStringLiteral("ghostnote_"))};
    // The registry's short name and the npm package's executable differ.
    if (available.first().executable.isEmpty()) {
        available.first().executable =
            QStandardPaths::findExecutable(QStringLiteral("claude-agent-acp"));
    }
    return available;
}

ChatProgram ChatProcess::custom(const QString& command) {
    auto parts = QProcess::splitCommand(command);
    if (parts.empty()) {
        return {};
    }
    const auto executable = parts.takeFirst();
    return {QFileInfo(executable).fileName(), executable, parts, {}, {}, {}};
}

class ChatProcess::Private {
public:
    Private(ChatProcess& owner, ChatSocket& listener)
        : self(owner), socket(listener), idle(&owner) {
        idle.setSingleShot(true);
        connect(&idle, &QTimer::timeout, &self, &ChatProcess::stop);
    }

    void close() {
        idle.stop();
        client.reset();
        context.clear();
        words.clear();
        waiting = false;
        cancelling = false;
        if (auto* child = std::exchange(process, nullptr)) {
            child->disconnect();
            children.close();
            if (child->state() != QProcess::NotRunning) {
                child->kill();
                child->waitForFinished(1000);
            }
            child->deleteLater();
        } else {
            children.close();
        }
        socket.stop();
    }

    void fail(const QString& reason) {
        close();
        emit self.failed(reason);
    }

    void dispatch(chat::AcpBatch batch) {
        auto* active = process;
        for (const auto& line : batch.lines) {
            auto bytes = QByteArray::fromStdString(line);
            bytes.append('\n');
            if (process->write(bytes) < 0) {
                fail(ChatProcess::tr("Cannot write to the chat program."));
                return;
            }
            emit self.sent(bytes.size());
            if (process != active) {
                return;
            }
        }
        for (const auto& event : batch.events) {
            if (event.kind == "ready") {
                session = QString::fromStdString(event.id);
            } else if (event.kind == "done") {
                cancelling = false;
                idle.start(kIdleMs);
            } else if (event.kind == "error" || event.kind == "login" || event.kind == "readOnly") {
                close();
                emit self.updated(event);
                return;
            }
            emit self.updated(event);
            if (process != active) {
                return;
            }
            if ((event.kind == "ready" || event.kind == "options") && waiting) {
                sendPrompt();
            }
        }
    }

    void sendPrompt() {
        auto batch = client->prompt(context.toStdString(), words.toStdString());
        // A session/set_config_option reply can still be in flight.
        waiting = batch.lines.empty();
        if (waiting) {
            return;
        }
        context.clear();
        words.clear();
        dispatch(std::move(batch));
    }

    void read() {
        auto* active = process;
        while (process == active && active->canReadLine()) {
            const auto line = active->readLine(kLineLimit);
            if (line.isEmpty() || !line.endsWith('\n')) {
                fail(ChatProcess::tr("The chat program sent an oversized message."));
                return;
            }
            dispatch(
                client->receive({line.constData(), static_cast<std::size_t>(line.size() - 1)}));
        }
        if (process == active && active->bytesAvailable() >= kLineLimit) {
            fail(ChatProcess::tr("The chat program sent an oversized message."));
        }
    }

    void launch() {
        const auto data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (!folder && !data.isEmpty() && QDir().mkpath(data)) {
            folder.emplace(data + QStringLiteral("/chat-XXXXXX"));
        }
        if (!folder || !folder->isValid() || program.executable.isEmpty() || !socket.start()) {
            fail(ChatProcess::tr("Cannot start the chat program."));
            return;
        }
        chat::AcpConfig config{folder->path().toStdString(),
                               relay.toStdString(),
                               socket.name().toStdString(),
                               socket.token().toStdString(),
                               session.toStdString(),
                               program.login.toStdString(),
                               {}};
        for (const auto& tool : program.tools) {
            config.ownTools.push_back(tool.toStdString());
        }
        client.emplace(std::move(config));
        process = new QProcess(&self);
        if (!children.prepare(*process)) {
            fail(ChatProcess::tr("Cannot start the chat program."));
            return;
        }
        process->setWorkingDirectory(folder->path());
        process->setStandardErrorFile(QProcess::nullDevice());
        connect(process, &QProcess::started, &self, [this] { dispatch(client->start()); });
        connect(process, &QProcess::readyReadStandardOutput, &self, [this] { read(); });
        connect(process, &QProcess::errorOccurred, &self, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                fail(ChatProcess::tr("Cannot start the chat program."));
            }
        });
        connect(process, &QProcess::finished, &self,
                [this] { fail(ChatProcess::tr("The chat program exited unexpectedly.")); });
        process->start(program.executable, program.arguments);
    }

    ChatProcess& self;
    ChatSocket& socket;
    QTimer idle;
    QProcess* process = nullptr;
    Children children;
    ChatProgram program;
    std::optional<QTemporaryDir> folder;
    std::optional<chat::AcpClient> client;
    QString session;
    QString relay;
    QString context;
    QString words;
    bool waiting = false;
    bool cancelling = false;
};

ChatProcess::ChatProcess(ChatSocket& socket, QObject* parent)
    : QObject(parent), d_(std::make_unique<Private>(*this, socket)) {}
ChatProcess::~ChatProcess() {
    d_->close();
}

void ChatProcess::configure(ChatProgram program, QString session, QString relay) {
    d_->close();
    d_->folder.reset();
    d_->program = std::move(program);
    d_->session = std::move(session);
    d_->relay = relay.isEmpty() ? cli() : std::move(relay);
}

void ChatProcess::start(const QString& context, const QString& prompt) {
    if (d_->cancelling) {
        d_->close();
    }
    if (running() && !d_->idle.isActive()) {
        return;
    }
    d_->idle.stop();
    d_->context = context;
    d_->words = prompt;
    if (running()) {
        d_->sendPrompt();
    } else {
        d_->waiting = true;
        d_->launch();
    }
}

void ChatProcess::cancel() {
    if (d_->waiting) {
        stop();
    } else if (d_->client) {
        auto batch = d_->client->cancel();
        if (!batch.lines.empty()) {
            // Give the peer a moment to acknowledge cancellation, even
            // when its relay was waiting on a permission the player closed.
            d_->cancelling = true;
            d_->idle.start(1500);
            d_->dispatch(std::move(batch));
        }
    }
}

void ChatProcess::answer(const QString& id, bool allowOnce) {
    if (d_->client) {
        d_->dispatch(d_->client->answer(id.toStdString(), allowOnce));
    }
}

void ChatProcess::setOption(const QString& id, const QString& value) {
    if (d_->client) {
        d_->dispatch(d_->client->setOption(id.toStdString(), value.toStdString()));
    }
}

void ChatProcess::stop() {
    if (running()) {
        d_->close();
        emit stopped();
    }
}

bool ChatProcess::running() const {
    return d_->process != nullptr;
}
} // namespace ghostnote::app
