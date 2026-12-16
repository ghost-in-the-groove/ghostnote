// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_socket.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QPointer>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <sddl.h>
#endif

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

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
                     std::string token(id);
                     if (!owner.ask_ || !owner.ask_(key + QString::fromStdString(token), request)) {
                         return false;
                     }
                     tokens.push_back(std::move(token));
                     return true;
                 }) {}

    // Keep only local tokens, never the arguments or peer-selected ids.
    // Collect first: dismissing one prompt can close the conversation.
    QStringList takeRetired(bool all) {
        QStringList ids;
        std::erase_if(tokens, [&](const std::string& token) {
            if (!all && server.pending(token)) {
                return false;
            }
            ids.append(key + QString::fromStdString(token));
            return true;
        });
        return ids;
    }

    QString key;
    std::vector<std::string> tokens;
    chat::McpServer server;
    bool authenticated = false;
};

ChatSocket::ChatSocket(chat::Host& host, QObject* parent) : QObject(parent), host_(host) {
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server_, &QLocalServer::newConnection, this, &ChatSocket::accept);
}

ChatSocket::~ChatSocket() {
    retire_ = {};
    stop();
}

void ChatSocket::retire(const QStringList& ids) {
    for (const auto& id : ids) {
        if (retire_) {
            retire_(id);
        }
    }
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
    QStringList retired;
    for (const auto& entry : clients_) {
        retired.append(entry.second->takeRetired(true));
        auto* socket = entry.first;
        disconnect(socket, nullptr, this, nullptr);
        socket->abort();
        socket->deleteLater();
    }
    clients_.clear();
    server_.close();
    token_.clear();
    retire(retired);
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
            const auto gone = clients_.extract(socket);
            socket->deleteLater();
            if (gone) {
                retire(gone.mapped()->takeRetired(true));
            }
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
        auto result =
            client->server.receive({line.constData(), static_cast<std::size_t>(line.size())});
        if (result.empty() && !client->tokens.empty()) {
            retire(client->takeRetired(false));
        }
        if (socket.state() != QLocalSocket::ConnectedState) {
            return;
        }
        send(socket, std::move(result));
    }
    if (socket.bytesAvailable() >= (client->authenticated ? kLineLimit : token_.size() + 2)) {
        socket.abort();
    }
}

void ChatSocket::send(QLocalSocket& socket, std::string answer) {
    if (!answer.empty()) {
        // A single write also delivers the terminator. Otherwise a waiting
        // client can wake up twice for every response.
        answer.push_back('\n');
        const auto count = static_cast<qint64>(answer.size());
        if (socket.bytesToWrite() > 8 * kLineLimit || socket.write(answer.data(), count) != count) {
            socket.abort();
        }
    }
}

void ChatSocket::denyPending() {
    QStringList ids;
    for (const auto& entry : clients_) {
        const auto& client = entry.second;
        for (const auto& token : client->tokens) {
            ids.append(client->key + QString::fromStdString(token));
        }
    }
    for (const auto& id : ids) {
        if (answer(id, false) && retire_) {
            retire_(id);
        }
    }
}

bool ChatSocket::pending(const QString& id) const {
    for (const auto& [socket, client] : clients_) {
        if (id.startsWith(client->key)) {
            return socket->state() == QLocalSocket::ConnectedState &&
                   client->server.pending(id.mid(client->key.size()).toStdString());
        }
    }
    return false;
}

bool ChatSocket::answer(const QString& id, bool allow) {
    for (const auto& [socket, connection] : clients_) {
        if (!id.startsWith(connection->key)) {
            continue;
        }
        const auto token = id.mid(connection->key.size()).toStdString();
        if (socket->state() != QLocalSocket::ConnectedState || !connection->server.pending(token)) {
            return false;
        }
        // An approved action can itself close this connection.
        const auto client = connection;
        QPointer<QLocalSocket> peer = socket;
        std::erase(client->tokens, token);
        auto reply = client->server.answer(token, allow);
        if (peer && peer->state() == QLocalSocket::ConnectedState) {
            send(*peer, std::move(reply));
        }
        return true;
    }
    return false;
}

} // namespace ghostnote::app
