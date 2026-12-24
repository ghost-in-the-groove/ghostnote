// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <qml_network.hpp>

#include <functional>
#include <memory>

using ghostnote::app::QmlNetworkAccessManagerFactory;

namespace {

struct ProbeServer {
    QTcpServer server;
    int connections = 0;

    void start() {
        REQUIRE(server.listen(QHostAddress::LocalHost));
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            ++connections;
            while (QTcpSocket* socket = server.nextPendingConnection()) {
                socket->disconnectFromHost();
                socket->deleteLater();
            }
        });
    }

    quint16 port() const { return server.serverPort(); }
};

bool waitFor(const std::function<bool()>& done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

} // namespace

TEST_CASE("QML security: plain text renders markup literally without fetching images",
          "[app][security]") {
    ProbeServer baselineServer;
    baselineServer.start();
    const QString baselineMarkup =
        QStringLiteral("Title <img src=\"http://127.0.0.1:%1/probe.png\">")
            .arg(baselineServer.port());

    // Baseline: AutoText in QML attempts to fetch the image over HTTP.
    {
        QQmlEngine engine;
        QQuickWindow window;
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
Text {
    width: 300
    height: 40
}
)",
                          QUrl());
        REQUIRE(component.isReady());
        std::unique_ptr<QQuickItem> item(qobject_cast<QQuickItem*>(component.create()));
        REQUIRE(item != nullptr);
        item->setParentItem(window.contentItem());
        item->setProperty("text", baselineMarkup);
        window.show();
        CHECK(waitFor([&baselineServer] { return baselineServer.connections > 0; }));
    }

    // Open plainServer before closing baselineServer so the OS cannot reuse the same port.
    ProbeServer plainServer;
    plainServer.start();
    baselineServer.server.close();

    const QString plainMarkup =
        QStringLiteral("Title <img src=\"http://127.0.0.1:%1/probe.png\">").arg(plainServer.port());

    // PlainText renders the markup literally and makes zero network requests.
    {
        QQmlEngine engine;
        QmlNetworkAccessManagerFactory factory;
        engine.setNetworkAccessManagerFactory(&factory);

        QQuickWindow window;
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
Text {
    width: 300
    height: 40
    textFormat: Text.PlainText
}
)",
                          QUrl());
        REQUIRE(component.isReady());
        std::unique_ptr<QQuickItem> item(qobject_cast<QQuickItem*>(component.create()));
        REQUIRE(item != nullptr);
        item->setParentItem(window.contentItem());
        item->setProperty("text", plainMarkup);
        window.show();
        waitFor([] { return false; }, 150);
        CHECK(item->property("text").toString() == plainMarkup);
        CHECK(item->property("textFormat").toInt() == 0);
        CHECK(plainServer.connections == 0);
        CHECK(factory.blockedCount() == 0);
    }
}

TEST_CASE("QML security: QmlNetworkAccessManagerFactory allows qrc and blocks all other hosts",
          "[app][security]") {
    ProbeServer probe;
    probe.start();

    QQmlEngine engine;
    QmlNetworkAccessManagerFactory factory;
    engine.setNetworkAccessManagerFactory(&factory);

    QNetworkAccessManager* manager = engine.networkAccessManager();
    REQUIRE(manager != nullptr);

    // Non-qrc URLs (HTTP, HTTPS, UNC/file share, local file) are blocked.
    for (const QUrl& blocked : {
             QUrl(QStringLiteral("http://127.0.0.1:%1/probe.png").arg(probe.port())),
             QUrl(QStringLiteral("https://example.com/probe.png")),
             QUrl(QStringLiteral("file://fileserver/share/probe.png")),
             QUrl(QStringLiteral("file:///C:/probe.png")),
         }) {
        std::unique_ptr<QNetworkReply> reply(manager->get(QNetworkRequest(blocked)));
        REQUIRE(reply != nullptr);
        REQUIRE(waitFor([&reply] { return reply->isFinished(); }));
        CHECK(reply->error() == QNetworkReply::ContentAccessDenied);
    }
    CHECK(factory.blockedCount() == 4);
    CHECK(probe.connections == 0);

    // Local Qt resources (qrc:) remain allowed.
    {
        std::unique_ptr<QNetworkReply> reply(
            manager->get(QNetworkRequest(QUrl(QStringLiteral("qrc:/fonts/Bravura.otf")))));
        REQUIRE(reply != nullptr);
        REQUIRE(waitFor([&reply] { return reply->isFinished(); }));
        CHECK(reply->error() == QNetworkReply::NoError);
        CHECK(reply->readAll().size() > 0);
    }
    CHECK(factory.blockedCount() == 4);

    // Even an explicit QML Image or StyledText with an HTTP URL cannot reach the server.
    {
        QQuickWindow window;
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
Text {
    width: 300
    height: 40
    textFormat: Text.StyledText
}
)",
                          QUrl());
        REQUIRE(component.isReady());
        std::unique_ptr<QQuickItem> item(qobject_cast<QQuickItem*>(component.create()));
        REQUIRE(item != nullptr);
        item->setParentItem(window.contentItem());
        item->setProperty(
            "text",
            QStringLiteral("<img src=\"http://127.0.0.1:%1/probe.png\">").arg(probe.port()));
        window.show();
        CHECK(waitFor([&factory] { return factory.blockedCount() >= 5; }));
        CHECK(probe.connections == 0);
        CHECK(factory.blockedCount() >= 5);
    }
}

TEST_CASE("QML security: dressed shared tooltips render markup as plain text without fetching "
          "images",
          "[app][security]") {
    ProbeServer probe;
    probe.start();
    const QString markup =
        QStringLiteral("Probe <img src=\"http://127.0.0.1:%1/probe.png\">").arg(probe.port());

    QQmlEngine engine;
    QmlNetworkAccessManagerFactory factory;
    engine.setNetworkAccessManagerFactory(&factory);

    QQuickWindow window;
    QQmlComponent component(&engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls
import Ghostnote.App
Item {
    property string markup: ""
    width: 320
    height: 120
    ToolTipStyle {}
    Item {
        width: 80
        height: 28
        ToolTip.visible: parent.markup.length > 0
        ToolTip.delay: 0
        ToolTip.text: parent.markup
    }
}
)",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QQuickItem> item(qobject_cast<QQuickItem*>(component.create()));
    REQUIRE(item != nullptr);
    item->setParentItem(window.contentItem());
    window.show();
    item->setProperty("markup", markup);
    waitFor([] { return false; }, 200);
    INFO(factory.firstBlockedUrl().toStdString());
    CHECK(probe.connections == 0);
    CHECK(factory.blockedCount() == 0);
}
