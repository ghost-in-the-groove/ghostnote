// SPDX-License-Identifier: AGPL-3.0-or-later
#include "qml_network.hpp"

#include <QIODevice>
#include <QLatin1StringView>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
#include <QUrl>

namespace ghostnote::app {

namespace {

class BlockedNetworkReply final : public QNetworkReply {
public:
    BlockedNetworkReply(QNetworkAccessManager::Operation op, const QNetworkRequest& request,
                        QObject* parent = nullptr)
        : QNetworkReply(parent) {
        setOperation(op);
        setRequest(request);
        setUrl(request.url());
        setError(ContentAccessDenied, QStringLiteral("QML network access is blocked: %1")
                                          .arg(request.url().toDisplayString()));
        open(QIODevice::ReadOnly);
        setFinished(true);
        QMetaObject::invokeMethod(
            this,
            [this] {
                emit errorOccurred(ContentAccessDenied);
                emit finished();
            },
            Qt::QueuedConnection);
    }

    void abort() override {}

protected:
    qint64 readData(char* /*data*/, qint64 /*maxlen*/) override { return -1; }
};

class RestrictedNetworkAccessManager final : public QNetworkAccessManager {
public:
    RestrictedNetworkAccessManager(std::atomic<std::uint64_t>& blockedCount,
                                   QObject* parent = nullptr)
        : QNetworkAccessManager(parent), blockedCount_(blockedCount) {}

protected:
    QNetworkReply* createRequest(Operation op, const QNetworkRequest& request,
                                 QIODevice* outgoingData = nullptr) override {
        const QUrl url = request.url();
        if (url.scheme().compare(QLatin1StringView("qrc"), Qt::CaseInsensitive) == 0) {
            return QNetworkAccessManager::createRequest(op, request, outgoingData);
        }
        blockedCount_.fetch_add(1, std::memory_order_relaxed);
        return new BlockedNetworkReply(op, request, this);
    }

private:
    std::atomic<std::uint64_t>& blockedCount_;
};

} // namespace

QNetworkAccessManager* QmlNetworkAccessManagerFactory::create(QObject* parent) {
    return new RestrictedNetworkAccessManager(blockedCount_, parent);
}

} // namespace ghostnote::app
