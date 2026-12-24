// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_controller.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <catch2/catch_test_macros.hpp>

#include <memory>

TEST_CASE("Chat panel keeps a suggested draft editable until a service is chosen") {
    using namespace ghostnote::app;
    // Load the same controls as the application's qtquickcontrols2.conf.
    const auto previousStyle = qgetenv("QT_QUICK_CONTROLS_STYLE");
    const auto restoreStyle = qScopeGuard([&] {
        if (previousStyle.isNull()) {
            qunsetenv("QT_QUICK_CONTROLS_STYLE");
        } else {
            qputenv("QT_QUICK_CONTROLS_STYLE", previousStyle);
        }
    });
    qputenv("QT_QUICK_CONTROLS_STYLE", QByteArrayLiteral("Material"));
    DocumentSet documents;
    AudioController audio;
    documents.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(documents.current());
    QStringList warnings;
    QQmlEngine engine;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
        for (const auto& error : list) {
            warnings.push_back(error.toString());
        }
    });
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "ChatPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    QQuickWindow window;
    window.resize(320, 660);
    std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{"songs", QVariant::fromValue(&documents)}, {"transport", QVariant::fromValue(&audio)}}));
    REQUIRE(pane);
    auto* panel = qobject_cast<QQuickItem*>(pane.get());
    REQUIRE(panel);
    panel->setParentItem(window.contentItem());
    panel->setSize(window.size());
    window.show();
    QCoreApplication::processEvents();

    auto* controller = panel->findChild<ChatController*>("chatController");
    auto* input = panel->findChild<QQuickItem*>("chatInput");
    auto* service = panel->findChild<QQuickItem*>("chatPicker");
    auto* send = panel->findChild<QQuickItem*>("chatSend");
    auto* starter = panel->findChild<QQuickItem*>("chatStarter");
    REQUIRE(controller);
    REQUIRE(input);
    REQUIRE(service);
    REQUIRE(send);
    REQUIRE(starter);
    REQUIRE(starter->isVisible());
    REQUIRE(QMetaObject::invokeMethod(starter, "click"));
    const auto draft = input->property("text").toString();
    REQUIRE_FALSE(draft.isEmpty());
    CHECK(input->property("cursorPosition").toInt() == draft.size());
    CHECK_FALSE(starter->isVisible());
    CHECK(service->isVisible());
    CHECK_FALSE(send->isVisible());
    CHECK_FALSE(panel->property("canSend").toBool());
    controller->chooseServer("http://127.0.0.1:8080/v1/chat/completions", "local", 4096, {});
    CHECK(input->property("text").toString() == draft);
    CHECK(send->isVisible());
    CHECK(panel->property("canSend").toBool());
    CHECK(controller->messages()->rowCount() == 0);
    CHECK_FALSE(controller->busy());
    QCoreApplication::processEvents();
    QKeyEvent newline(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier, QStringLiteral("\r"));
    QCoreApplication::sendEvent(input, &newline);
    CHECK(input->property("text").toString() == draft + QChar('\n'));
    CHECK_FALSE(controller->busy());
    REQUIRE(input->setProperty("text", QString()));
    CHECK(starter->isVisible());
    REQUIRE(controller->setProperty("contextScope", 0));
    auto* context = panel->findChild<QQuickItem*>("chatContext");
    REQUIRE(context);
    CHECK(context->isVisible());
    INFO(warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(warnings.empty());
}

TEST_CASE("Chat panel lets the reader stay on an earlier message during a reply") {
    using namespace ghostnote::app;
    ChatController controller;
    auto* log = static_cast<ChatLog*>(controller.messages());
    log->isolate({});
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "ChatThread");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    QQuickWindow window;
    window.resize(280, 240);
    std::unique_ptr<QObject> thread(component.createWithInitialProperties(
        {{"controller", QVariant::fromValue(&controller)},
         {"model", QVariant::fromValue(controller.messages())}}));
    auto* view = qobject_cast<QQuickItem*>(thread.get());
    REQUIRE(view);
    view->setParentItem(window.contentItem());
    view->setSize(window.size());
    window.show();
    auto* scroll = view->findChild<QQuickItem*>("chatScroll");
    REQUIRE(scroll);
    const auto settle = [view] {
        REQUIRE(QMetaObject::invokeMethod(view, "forceLayout"));
        QCoreApplication::processEvents();
    };
    // The rows take their height in the next frame, and the view follows after it.
    const auto reachesEnd = [view] {
        const QDeadlineTimer limit(5000);
        while (!view->property("atYEnd").toBool() && !limit.hasExpired()) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        }
        return view->property("atYEnd").toBool();
    };
    for (int i = 0; i < 30; ++i) {
        log->append("player", QString::number(i));
    }
    settle();
    REQUIRE(reachesEnd());
    REQUIRE(scroll->setProperty("pressed", true));
    REQUIRE(QMetaObject::invokeMethod(view, "positionViewAtBeginning"));
    REQUIRE(scroll->setProperty("pressed", false));
    settle();
    REQUIRE(view->property("atYBeginning").toBool());
    log->stream("A reply");
    log->flush();
    settle();
    CHECK(view->property("atYBeginning").toBool());
    REQUIRE(QMetaObject::invokeMethod(view, "latest"));
    settle();
    CHECK(reachesEnd());
}
