// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_server.hpp"

#include "chat_keys.hpp"
#include <QFutureWatcher>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace ghostnote::app {
namespace {

// Keychain access can block on a system prompt. Serialize writes, lookups and
// deletion, including across conversations, with no worker when idle.
QThreadPool* keyWorker() {
    static QThreadPool pool;
    static const bool configured = [] {
        pool.setMaxThreadCount(1);
        pool.setExpiryTimeout(0);
        return true;
    }();
    Q_UNUSED(configured)
    return &pool;
}

std::shared_ptr<ChatKeys> sessionKeys() {
    static auto keys = std::make_shared<ChatKeys>();
    return keys;
}

bool validKey(const QByteArray& key) {
    return key.size() <= 4096 &&
           std::ranges::all_of(key, [](char c) { return c >= '!' && c <= '~'; });
}

QNetworkRequest makeRequest(const QUrl& url) {
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    return request;
}

bool success(const QNetworkReply* reply) {
    const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    return reply->error() == QNetworkReply::NoError && status >= 200 && status < 300;
}

struct Discovery {
    int pending = 0;
    QMap<QString, int> models;
};

// Ollama reports installed and active entries separately. LM Studio may
// report a smaller context for the loaded instance than for the file.
void collect(Discovery& list, const QByteArray& bytes) {
    const auto root = QJsonDocument::fromJson(bytes).object();
    const auto entries =
        root.contains("data") ? root.value("data").toArray() : root.value("models").toArray();
    for (const auto& entry : entries) {
        const auto row = entry.toObject();
        const auto type = row.value("type").toString();
        if (type == "embedding" || type == "decision") {
            continue;
        }
        const auto id =
            row.value("id").toString(row.value("key").toString(row.value("name").toString()));
        if (id.isEmpty() || id.size() > 512 || list.models.size() >= 512) {
            continue;
        }
        const auto config =
            row.value("loaded_instances").toArray().at(0).toObject().value("config").toObject();
        const auto meta = row.value("meta").toObject();
        const int tokens = config.value("context_length")
                               .toInt(row.value("context_length")
                                          .toInt(row.value("max_context_length")
                                                     .toInt(meta.value("n_ctx_train").toInt())));
        list.models[id] = std::max(list.models.value(id), tokens);
    }
}
} // namespace

ChatServer::ChatServer(QObject* parent, std::shared_ptr<ChatKeys> keys)
    : QObject(parent), keys_(keys ? std::move(keys) : sessionKeys()) {}

ChatServer::~ChatServer() {
    cancel();
}

QNetworkAccessManager* ChatServer::manager(bool local) {
    auto*& client = local ? local_ : remote_;
    if (!client) {
        client = new QNetworkAccessManager(this);
        if (local) {
            client->setProxy(QNetworkProxy::NoProxy);
        }
    }
    return client;
}

void ChatServer::discover(std::array<quint16, 3> ports) {
    const auto current = ++discovery_;
    const std::array<QString, 3> services{"Ollama", "LM Studio", "llama.cpp"};
    const std::array<QStringList, 3> paths{QStringList{"/api/tags", "/api/ps"},
                                           QStringList{"/api/v1/models"},
                                           QStringList{"/v1/models"}};
    constexpr qint64 kMaxBytes = 1024 * 1024;
    for (std::size_t i = 0; i < ports.size(); ++i) {
        if (ports[i] == 0) {
            continue;
        }
        const auto base = QStringLiteral("http://127.0.0.1:%1").arg(ports[i]);
        const auto list = std::make_shared<Discovery>();
        list->pending = static_cast<int>(paths[i].size());
        for (const auto& path : paths[i]) {
            auto* probe = manager(true)->get(makeRequest(QUrl(base + path)));
            probe->setReadBufferSize(kMaxBytes + 1);
            QTimer::singleShot(250, probe, &QNetworkReply::abort);
            connect(probe, &QNetworkReply::finished, this,
                    [this, current, list, base, service = services[i], probe] {
                        probe->deleteLater();
                        if (current != discovery_) {
                            return;
                        }
                        if (success(probe) && probe->bytesAvailable() <= kMaxBytes) {
                            collect(*list, probe->readAll());
                        }
                        if (--list->pending == 0) {
                            for (auto it = list->models.cbegin(); it != list->models.cend(); ++it) {
                                emit found(service, base + "/v1/chat/completions", it.key(),
                                           it.value());
                            }
                        }
                    });
        }
    }
}

void ChatServer::configure(chat::LoopOptions options) {
    cancel();
    loop_.reset();
    address_.clear();
    QUrl address(QString::fromStdString(options.address), QUrl::StrictMode);
    if (!address.isValid() || address.host().isEmpty() || !address.userInfo().isEmpty() ||
        !chat::allowedChatAddress(options.address)) {
        return;
    }
    // Never resolve a plain HTTP name through DNS.
    if (address.scheme() == "http" && address.host() == "localhost") {
        address.setHost("127.0.0.1");
    }
    address_ = address;
    loop_.emplace(std::move(options));
}

void ChatServer::changeKey(const QByteArray& key, bool erase) {
    if (!loop_ || (!erase && (key.isEmpty() || !validKey(key)))) {
        emit failed(tr("Check the chat address and key."));
        return;
    }
    cancel();
    const auto address = address_.toEncoded();
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, address, erase] {
        watcher->deleteLater();
        if (address_.toEncoded() == address) {
            if (erase) {
                emit keyErased(watcher->result());
            } else {
                emit keyStored(watcher->result());
            }
        }
    });
    watcher->setFuture(QtConcurrent::run(keyWorker(), [keys = keys_, address, key, erase] {
        return erase ? keys->erase(address) : keys->store(address, key);
    }));
}

void ChatServer::setKey(const QByteArray& key) {
    changeKey(key, false);
}

void ChatServer::eraseKey() {
    changeKey({}, true);
}

void ChatServer::start(const QString& context, const QString& prompt) {
    cancel();
    if (!loop_) {
        emit failed(tr("Use HTTPS or a server on this machine."));
        return;
    }
    auto update = loop_->start(context.toStdString(), prompt.toStdString());
    if (!update.error.empty()) {
        deliver(std::move(update));
        return;
    }
    auto* watcher = new QFutureWatcher<QByteArray>(this);
    connect(watcher, &QFutureWatcher<QByteArray>::finished, this,
            [this, watcher, current = generation_, update = std::move(update)]() mutable {
                watcher->deleteLater();
                if (current != generation_) {
                    return;
                }
                key_ = watcher->result();
                if (!validKey(key_)) {
                    cancel();
                    emit failed(tr("Check the chat address and key."));
                    return;
                }
                deliver(std::move(update));
            });
    watcher->setFuture(
        QtConcurrent::run(keyWorker(), [keys = keys_, address = address_.toEncoded()] {
            return keys->load(address);
        }));
}

void ChatServer::reply(const chat::Reply& result) {
    if (loop_) {
        deliver(loop_->reply(result.text, result.error, result.pngBase64));
    }
}

void ChatServer::discardReply() {
    if (auto* active = std::exchange(request_, nullptr)) {
        active->disconnect(this);
        if (active->isRunning()) {
            active->abort();
        }
        active->deleteLater();
    }
}

void ChatServer::cancel() {
    ++generation_;
    key_.clear();
    discardReply();
    if (loop_) {
        loop_->cancel();
    }
}

void ChatServer::deliver(chat::LoopUpdate update) {
    if (!update.error.empty()) {
        cancel();
        emit failed(QString::fromStdString(update.error));
        return;
    }
    if (!update.request.empty()) {
        post(update.request);
        return;
    }
    if (update.done || update.call) {
        discardReply();
        if (update.done) {
            key_.clear();
        }
    }
    if (update.done || update.call || !update.text.empty()) {
        emit updated(update);
    }
}

void ChatServer::post(const std::string& body) {
    auto request = makeRequest(address_);
    request.setRawHeader("Content-Type", "application/json");
    request.setRawHeader("Accept", "text/event-stream");
    request.setTransferTimeout(120000);
    if (!key_.isEmpty()) {
        request.setRawHeader("Authorization", "Bearer " + key_);
    }
    const bool local = address_.host() == "localhost" || QHostAddress(address_.host()).isLoopback();
    auto* active = manager(local)->post(request, QByteArray::fromStdString(body));
    request_ = active;
    active->setReadBufferSize(64 * 1024);
    const auto consume = [this, active] {
        if (request_ != active || active->bytesAvailable() == 0) {
            return;
        }
        const auto bytes = active->readAll();
        if (success(active)) {
            deliver(loop_->feed(
                std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size()))));
        }
    };
    connect(active, &QNetworkReply::readyRead, this, consume);
    connect(active, &QNetworkReply::finished, this, [this, active, consume] {
        if (request_ != active) {
            return;
        }
        if (!success(active)) {
            cancel();
            emit failed(tr("The chat server did not accept the request."));
            return;
        }
        // Drain any final bytes before closing the stream. Delivering a
        // tool call can synchronously start a different request.
        consume();
        if (request_ == active) {
            discardReply();
            deliver(loop_->finish());
        }
    });
    emit sent(static_cast<qint64>(body.size()));
}
} // namespace ghostnote::app
