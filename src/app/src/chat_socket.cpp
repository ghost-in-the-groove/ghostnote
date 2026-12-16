// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_socket.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <sddl.h>
#endif

#include <array>
#include <string_view>

namespace ghostnote::app {
namespace {

constexpr qint64 kLineLimit = (1 << 20) + 2;

QByteArray makeToken() {
    std::array<quint32, 8> bytes{};
    QRandomGenerator::system()->fillRange(bytes.data(), static_cast<qsizetype>(bytes.size()));
    return QByteArray(reinterpret_cast<const char*>(bytes.data()), sizeof(bytes)).toHex();
}

bool matches(const QByteArray& token, const QByteArray& input) {
    if (input.size() != token.size()) {
        return false;
    }
    volatile unsigned diff = 0;
    for (qsizetype i = 0; i < token.size(); ++i) {
        diff = diff | static_cast<unsigned>(input[i] ^ token[i]);
    }
    return diff == 0;
}

bool publish(const QString& path, const QByteArray& contents) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return false;
    }
#ifdef Q_OS_WIN
    // QFile permissions alone change only the read-only attribute on Windows.
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;OW)", SDDL_REVISION_1,
                                                              &descriptor, nullptr)) {
        return false;
    }
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    const auto temporary = (path + QUuid::createUuid().toString(QUuid::Id128)).toStdWString();
    const HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, &security, CREATE_NEW,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(descriptor);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const auto length = static_cast<DWORD>(contents.size());
    const bool saved =
        WriteFile(handle, contents.constData(), length, &written, nullptr) && written == length;
    CloseHandle(handle);
    if (!saved ||
        !MoveFileExW(temporary.c_str(), path.toStdWString().c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(temporary.c_str());
        return false;
    }
    return true;
#else
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) &&
           file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
           file.write(contents) == contents.size() && file.commit();
#endif
}

} // namespace

struct ChatSocket::Client {
    Client(ChatSocket& owner, QString prefix)
        : key(std::move(prefix)),
          server(owner.host_,
                 [this, &owner](std::string_view id, const chat::ToolRequest& request) {
                     return owner.ask_ &&
                            owner.ask_(key + QString::fromStdString(std::string(id)), request);
                 }) {}
    QString key;
    chat::McpServer server;
    bool authenticated = false;
};

ChatSocket::ChatSocket(chat::Host& host, QObject* parent) : QObject(parent), host_(host) {
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server_, &QLocalServer::newConnection, this, &ChatSocket::accept);
}

ChatSocket::~ChatSocket() {
    stop();
}

bool ChatSocket::start() {
    if (listening()) {
        return true;
    }
    token_ = makeToken();
    return server_.listen(QStringLiteral("ghostnote-") +
                          QUuid::createUuid().toString(QUuid::Id128));
}

void ChatSocket::stop() {
    if (external()) {
        QFile file(file_);
        if (file.open(QIODevice::ReadOnly) &&
            file.read(4096) == name().toUtf8() + '\n' + token_ + '\n') {
            file.remove();
        }
        file_.clear();
    }
    for (const auto& entry : clients_) {
        auto* socket = entry.first;
        disconnect(socket, nullptr, this, nullptr);
        socket->abort();
        socket->deleteLater();
    }
    clients_.clear();
    server_.close();
    token_.clear();
}

bool ChatSocket::setExternal(bool enabled, const QString& file) {
    if (!enabled) {
        stop();
        return true;
    }
    if (external()) {
        return true;
    }
    const auto path =
        file.isEmpty()
            ? QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
                  .filePath(QStringLiteral("mcp"))
            : file;
    if (!start() || !publish(path, name().toUtf8() + '\n' + token_ + '\n')) {
        stop();
        return false;
    }
    file_ = path;
    return true;
}

void ChatSocket::accept() {
    while (auto* socket = server_.nextPendingConnection()) {
        if (clients_.size() >= 16) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        clients_.emplace(
            socket, std::make_shared<Client>(*this, QString::number(++next_) + QLatin1Char('/')));
        socket->setReadBufferSize(kLineLimit);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { read(*socket); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
            clients_.erase(socket);
            socket->deleteLater();
        });
        read(*socket);
    }
}

void ChatSocket::read(QLocalSocket& socket) {
    const auto it = clients_.find(&socket);
    if (it == clients_.end()) {
        return;
    }
    const auto client = it->second;
    while (socket.canReadLine()) {
        QByteArray line = socket.readLine(kLineLimit);
        if (!line.endsWith('\n')) {
            socket.abort();
            return;
        }
        line.chop(1);
        if (line.endsWith('\r')) {
            line.chop(1);
        }
        if (!client->authenticated) {
            if (!matches(token_, line)) {
                socket.abort();
                return;
            }
            client->authenticated = true;
            continue;
        }
        const auto result =
            client->server.receive({line.constData(), static_cast<std::size_t>(line.size())});
        if (socket.state() != QLocalSocket::ConnectedState) {
            return;
        }
        send(socket, result);
    }
    if (socket.bytesAvailable() >= (client->authenticated ? kLineLimit : token_.size() + 2)) {
        socket.abort();
    }
}

void ChatSocket::send(QLocalSocket& socket, const std::string& answer) {
    if (!answer.empty()) {
        const auto count = static_cast<qint64>(answer.size());
        if (socket.bytesToWrite() > 8 * kLineLimit || socket.write(answer.data(), count) != count ||
            socket.write("\n", 1) != 1) {
            socket.abort();
        }
    }
}

bool ChatSocket::answer(const QString& id, bool allow) {
    for (const auto& [socket, client] : clients_) {
        if (id.startsWith(client->key)) {
            const auto token = id.mid(client->key.size()).toStdString();
            if (client->server.pending(token)) {
                send(*socket, client->server.answer(token, allow));
                return true;
            }
            return false;
        }
    }
    return false;
}

} // namespace ghostnote::app
