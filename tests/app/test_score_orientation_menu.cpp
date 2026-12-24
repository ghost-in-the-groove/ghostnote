// SPDX-License-Identifier: AGPL-3.0-or-later
// ScoreOrientationMenu and StatusBar integration (UX-09): miniature page
// arrangement menu, vertical/horizontal reading direction, page vs continuous
// view, portrait/landscape paper summary, paper settings signal, keyboard
// activation, zero QML warnings, and AccessibleControls compliance.
#include "accessible_controls.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QKeyEvent>
#include <QMetaObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <memory>

namespace {

using ghostnote::app::AccessibleControls;
using ghostnote::app::tabStops;
using ghostnote::app::testing::SongToEdit;

QQuickItem* findItem(QQuickItem* root, const QString& objectName) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == objectName) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findItem(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

QObject* findObject(QObject* root, const QString& objectName) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == objectName) {
        return root;
    }
    return root->findChild<QObject*>(objectName);
}

void sendKey(QQuickWindow& window, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    QCoreApplication::sendEvent(&window, &press);
    QCoreApplication::sendEvent(&window, &release);
    QCoreApplication::processEvents();
}

void clickButton(QObject* button) {
    REQUIRE(button != nullptr);
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    QCoreApplication::processEvents();
}

void waitUntil(const std::function<bool()>& condition, int timeoutMs = 15000) {
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
}

class OrientationSpy : public QObject {
    Q_OBJECT

public:
    QStringList directions;
    QList<bool> continuousValues;
    int layoutSettingsCount = 0;

    void connectOrientationMenu(QObject* menu) {
        connect(menu, SIGNAL(readingDirectionChosen(QString)), this,
                SLOT(onReadingDirectionChosen(QString)));
        connect(menu, SIGNAL(continuousChosen(bool)), this, SLOT(onContinuousChosen(bool)));
        connect(menu, SIGNAL(layoutSettingsRequested()), this, SLOT(onLayoutSettingsRequested()));
    }

    void connectStatusBar(QObject* statusBar) {
        connect(statusBar, SIGNAL(readingDirectionChosen(QString)), this,
                SLOT(onReadingDirectionChosen(QString)));
        connect(statusBar, SIGNAL(layoutSettingsRequested()), this,
                SLOT(onLayoutSettingsRequested()));
    }

public slots:
    void onReadingDirectionChosen(const QString& direction) { directions.append(direction); }
    void onContinuousChosen(bool continuous) { continuousValues.append(continuous); }
    void onLayoutSettingsRequested() { ++layoutSettingsCount; }
};

} // namespace

TEST_CASE("ScoreOrientationMenu: opens by click and keyboard, updates direction, view mode, and "
          "paper settings",
          "[app][orientation][status]") {
    QQmlEngine engine;
    QStringList warnings;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
        for (const QQmlError& error : list) {
            warnings.append(error.toString());
        }
    });

    QQuickWindow window;
    window.resize(760, 480);
    window.show();
    QCoreApplication::processEvents();

    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "ScoreOrientationMenu");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());

    std::unique_ptr<QObject> created(component.create());
    auto* button = qobject_cast<QQuickItem*>(created.get());
    REQUIRE(button != nullptr);
    button->setParentItem(window.contentItem());
    button->setX(window.width() - button->width() - 180);
    button->setY(window.height() - button->height() - 3);
    QCoreApplication::processEvents();

    OrientationSpy spy;
    spy.connectOrientationMenu(button);

    CHECK(button->property("readingDirection").toString() == QStringLiteral("vertical"));
    CHECK_FALSE(button->property("continuous").toBool());
    CHECK_FALSE(button->property("paperLandscape").toBool());
    CHECK_FALSE(button->property("menuOpen").toBool());

    auto* buttonLabel = findItem(button, QStringLiteral("scoreOrientationButtonLabel"));
    REQUIRE(buttonLabel != nullptr);
    CHECK(buttonLabel->property("text").toString() == QStringLiteral("Vertical"));

    // Closed control passes AccessibleControls walk and is a Tab stop.
    {
        AccessibleControls controls;
        controls.walk(button);
        INFO(controls.problems().join(QStringLiteral("; ")).toStdString());
        CHECK(controls.problems().isEmpty());
        CHECK(tabStops(button).contains(button));
    }

    // Open via click.
    clickButton(button);
    auto* popup = findObject(button, QStringLiteral("scoreOrientationMenu"));
    REQUIRE(popup != nullptr);
    waitUntil([&] { return popup->property("opened").toBool(); });
    CHECK(button->property("menuOpen").toBool());
    CHECK(popup->property("visible").toBool());

    auto* popupContent = popup->property("contentItem").value<QQuickItem*>();
    REQUIRE(popupContent != nullptr);

    // Open menu passes AccessibleControls walk with all 5 choices reachable by Tab.
    {
        AccessibleControls controls;
        controls.walk(popupContent);
        INFO(controls.problems().join(QStringLiteral("; ")).toStdString());
        CHECK(controls.problems().isEmpty());
        CHECK(tabStops(popupContent).size() == 5);
    }

    auto* verticalOption = findItem(popupContent, QStringLiteral("verticalDirectionOption"));
    auto* horizontalOption = findItem(popupContent, QStringLiteral("horizontalDirectionOption"));
    auto* verticalCheck = findItem(popupContent, QStringLiteral("verticalDirectionCheck"));
    auto* horizontalCheck = findItem(popupContent, QStringLiteral("horizontalDirectionCheck"));
    auto* pageOption = findItem(popupContent, QStringLiteral("pageViewOption"));
    auto* continuousOption = findItem(popupContent, QStringLiteral("continuousViewOption"));
    auto* paperLabel = findItem(popupContent, QStringLiteral("paperOrientationLabel"));
    auto* settingsButton = findItem(popupContent, QStringLiteral("paperLayoutSettingsButton"));
    REQUIRE(verticalOption != nullptr);
    REQUIRE(horizontalOption != nullptr);
    REQUIRE(verticalCheck != nullptr);
    REQUIRE(horizontalCheck != nullptr);
    REQUIRE(pageOption != nullptr);
    REQUIRE(continuousOption != nullptr);
    REQUIRE(paperLabel != nullptr);
    REQUIRE(settingsButton != nullptr);

    CHECK(verticalOption->property("checked").toBool());
    CHECK(verticalCheck->isVisible());
    CHECK_FALSE(horizontalOption->property("checked").toBool());
    CHECK_FALSE(horizontalCheck->isVisible());
    CHECK(pageOption->property("checked").toBool());
    CHECK_FALSE(continuousOption->property("checked").toBool());
    CHECK(paperLabel->property("text").toString() == QStringLiteral("Paper: Portrait"));

    // Select Horizontal reading direction -> mark moves and signal emits.
    clickButton(horizontalOption);
    CHECK(button->property("readingDirection").toString() == QStringLiteral("horizontal"));
    CHECK(buttonLabel->property("text").toString() == QStringLiteral("Horizontal"));
    CHECK(horizontalOption->property("checked").toBool());
    CHECK(horizontalCheck->isVisible());
    CHECK_FALSE(verticalOption->property("checked").toBool());
    CHECK_FALSE(verticalCheck->isVisible());
    REQUIRE(spy.directions == QStringList{QStringLiteral("horizontal")});

    // Toggle Page vs Continuous view independently of reading direction.
    clickButton(continuousOption);
    CHECK(button->property("continuous").toBool());
    CHECK(continuousOption->property("checked").toBool());
    CHECK_FALSE(pageOption->property("checked").toBool());
    CHECK(button->property("readingDirection").toString() == QStringLiteral("horizontal"));
    REQUIRE(spy.continuousValues == QList<bool>{true});

    clickButton(pageOption);
    CHECK_FALSE(button->property("continuous").toBool());
    CHECK(pageOption->property("checked").toBool());
    CHECK_FALSE(continuousOption->property("checked").toBool());
    REQUIRE(spy.continuousValues == QList<bool>{true, false});

    // Paper orientation label distinguishes paper shape from reading direction.
    button->setProperty("paperLandscape", true);
    QCoreApplication::processEvents();
    CHECK(paperLabel->property("text").toString() == QStringLiteral("Paper: Landscape"));
    CHECK(button->property("readingDirection").toString() == QStringLiteral("horizontal"));

    // Switch back to Vertical.
    clickButton(verticalOption);
    CHECK(button->property("readingDirection").toString() == QStringLiteral("vertical"));
    CHECK(verticalOption->property("checked").toBool());
    CHECK_FALSE(horizontalOption->property("checked").toBool());
    REQUIRE(spy.directions ==
            QStringList{QStringLiteral("horizontal"), QStringLiteral("vertical")});

    // Paper & layout settings button closes menu and emits layoutSettingsRequested.
    clickButton(settingsButton);
    waitUntil([&] { return !popup->property("visible").toBool(); });
    CHECK(spy.layoutSettingsCount == 1);
    CHECK_FALSE(button->property("menuOpen").toBool());

    // Keyboard open (Return), navigate (Down + Return), and Escape close.
    button->forceActiveFocus(Qt::TabFocusReason);
    QCoreApplication::processEvents();
    REQUIRE(button->hasActiveFocus());
    sendKey(window, Qt::Key_Return);
    waitUntil([&] { return popup->property("opened").toBool(); });
    CHECK(popup->property("visible").toBool());
    CHECK(verticalOption->hasActiveFocus());

    sendKey(window, Qt::Key_Down);
    CHECK(horizontalOption->hasActiveFocus());
    sendKey(window, Qt::Key_Return);
    CHECK(button->property("readingDirection").toString() == QStringLiteral("horizontal"));

    sendKey(window, Qt::Key_Escape);
    waitUntil([&] { return !popup->property("visible").toBool(); });
    CHECK(button->hasActiveFocus());

    INFO(warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(warnings.isEmpty());
}

TEST_CASE("StatusBar: integrates ScoreOrientationMenu beside view and zoom with zero QML warnings",
          "[app][orientation][status]") {
    // Match the application's Material controls. The native Windows style
    // disallows the custom pickers that the paper dialog uses.
    const auto previousStyle = qgetenv("QT_QUICK_CONTROLS_STYLE");
    const auto restoreStyle = qScopeGuard([&] {
        if (previousStyle.isNull()) {
            qunsetenv("QT_QUICK_CONTROLS_STYLE");
        } else {
            qputenv("QT_QUICK_CONTROLS_STYLE", previousStyle);
        }
    });
    qputenv("QT_QUICK_CONTROLS_STYLE", QByteArrayLiteral("Material"));
    SongToEdit song{"new"};
    QQmlEngine engine;
    QStringList warnings;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
        for (const QQmlError& error : list) {
            warnings.append(error.toString());
        }
    });

    QQuickWindow window;
    window.resize(960, 540);
    window.show();
    QCoreApplication::processEvents();

    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App

        Item {
            id: host
            required property ScoreDocument document
            required property CaretEditor editor
            property alias statusBar: bar

            width: 960
            height: 540

            ScoreView {
                id: scoreView
                anchors.fill: parent
                document: host.document
                editor: host.editor
            }

            StatusBar {
                id: bar
                objectName: "statusBar"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                document: host.document
                editor: host.editor
                view: scoreView
                onLayoutSettingsRequested: paperDialog.open()
            }
            LayoutSettingsDialog {
                id: paperDialog
                document: host.document
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());

    std::unique_ptr<QObject> created(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
         {QStringLiteral("editor"), QVariant::fromValue(&song.editor)}}));
    auto* host = qobject_cast<QQuickItem*>(created.get());
    REQUIRE(host != nullptr);
    host->setParentItem(window.contentItem());
    QCoreApplication::processEvents();

    auto* statusBar = findItem(host, QStringLiteral("statusBar"));
    REQUIRE(statusBar != nullptr);

    OrientationSpy spy;
    spy.connectStatusBar(statusBar);

    auto* orientationButton = findItem(statusBar, QStringLiteral("scoreOrientationButton"));
    auto* chevron = findItem(statusBar, QStringLiteral("lowerPanelChevron"));
    auto* pageViewButton = findItem(statusBar, QStringLiteral("pageViewButton"));
    auto* continuousViewButton = findItem(statusBar, QStringLiteral("continuousViewButton"));
    REQUIRE(orientationButton != nullptr);
    REQUIRE(chevron != nullptr);
    CHECK(pageViewButton == nullptr);
    CHECK(continuousViewButton == nullptr);

    // Positioned to the right of the lower-panel chevron.
    statusBar->ensurePolished();
    const QRectF chevronRect =
        chevron->mapRectToScene(QRectF(0.0, 0.0, chevron->width(), chevron->height()));
    const QRectF orientationRect = orientationButton->mapRectToScene(
        QRectF(0.0, 0.0, orientationButton->width(), orientationButton->height()));
    CHECK(chevronRect.right() <= orientationRect.left() + 0.5);

    // AccessibleControls walk at default and narrow (760px) widths.
    {
        AccessibleControls controls;
        controls.walk(statusBar);
        INFO(controls.problems().join(QStringLiteral("; ")).toStdString());
        CHECK(controls.problems().isEmpty());
    }
    window.resize(760, 480);
    host->setWidth(760);
    host->setHeight(480);
    QCoreApplication::processEvents();
    {
        AccessibleControls controls;
        controls.walk(statusBar);
        INFO(controls.problems().join(QStringLiteral("; ")).toStdString());
        CHECK(controls.problems().isEmpty());
        const QRectF narrowChevron =
            chevron->mapRectToScene(QRectF(0.0, 0.0, chevron->width(), chevron->height()));
        const QRectF narrowOrientation = orientationButton->mapRectToScene(
            QRectF(0.0, 0.0, orientationButton->width(), orientationButton->height()));
        CHECK(narrowChevron.right() <= narrowOrientation.left() + 0.5);
    }

    // Open menu inside StatusBar and exercise direction, continuous view, paper summary, settings.
    clickButton(orientationButton);
    auto* popup = findObject(orientationButton, QStringLiteral("scoreOrientationMenu"));
    REQUIRE(popup != nullptr);
    waitUntil([&] { return popup->property("opened").toBool(); });
    auto* popupContent = popup->property("contentItem").value<QQuickItem*>();
    REQUIRE(popupContent != nullptr);

    {
        AccessibleControls controls;
        controls.walk(popupContent);
        INFO(controls.problems().join(QStringLiteral("; ")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    auto* horizontalOption = findItem(popupContent, QStringLiteral("horizontalDirectionOption"));
    auto* pageOption = findItem(popupContent, QStringLiteral("pageViewOption"));
    auto* continuousOption = findItem(popupContent, QStringLiteral("continuousViewOption"));
    auto* paperLabel = findItem(popupContent, QStringLiteral("paperOrientationLabel"));
    auto* settingsButton = findItem(popupContent, QStringLiteral("paperLayoutSettingsButton"));
    REQUIRE(horizontalOption != nullptr);
    REQUIRE(pageOption != nullptr);
    REQUIRE(continuousOption != nullptr);
    REQUIRE(paperLabel != nullptr);
    REQUIRE(settingsButton != nullptr);

    clickButton(horizontalOption);
    CHECK(statusBar->property("readingDirection").toString() == QStringLiteral("horizontal"));
    auto* view = qvariant_cast<QObject*>(statusBar->property("view"));
    REQUIRE(view);
    CHECK(view->property("horizontal").toBool());
    REQUIRE(spy.directions == QStringList{QStringLiteral("horizontal")});

    auto* modeGlyph = findItem(orientationButton, QStringLiteral("scoreViewModeGlyph"));
    REQUIRE(modeGlyph != nullptr);
    const auto pagePath = modeGlyph->property("path").toString();
    REQUIRE_FALSE(pagePath.isEmpty());

    // Both choices live in the same menu and follow external view changes.
    clickButton(continuousOption);
    CHECK(song.score.continuous());
    CHECK(modeGlyph->property("path").toString() != pagePath);
    CHECK(continuousOption->property("checked").toBool());
    CHECK_FALSE(pageOption->property("checked").toBool());
    song.score.setContinuous(false);
    CHECK(modeGlyph->property("path").toString() == pagePath);
    CHECK_FALSE(song.score.continuous());
    CHECK(pageOption->property("checked").toBool());
    CHECK_FALSE(continuousOption->property("checked").toBool());

    // Updating document paper dimensions updates paperLandscape and the summary label.
    CHECK_FALSE(statusBar->property("paperLandscape").toBool());
    CHECK(paperLabel->property("text").toString() == QStringLiteral("Paper: Portrait"));
    QVariantMap layout = song.score.layoutSettings();
    layout.insert(QStringLiteral("paperWidth"), 297.0);
    layout.insert(QStringLiteral("paperHeight"), 210.0);
    REQUIRE(song.score.setLayoutSettings(layout));
    QCoreApplication::processEvents();
    CHECK(statusBar->property("paperLandscape").toBool());
    CHECK(paperLabel->property("text").toString() == QStringLiteral("Paper: Landscape"));

    // Paper & layout settings button forwards layoutSettingsRequested from StatusBar.
    clickButton(settingsButton);
    waitUntil([&] { return !popup->property("visible").toBool(); });
    CHECK(spy.layoutSettingsCount == 1);

    // Paper edits stay in the draft until accepted, then undo in one step.
    auto* dialog = findObject(host, QStringLiteral("layoutSettingsDialog"));
    REQUIRE(dialog);
    waitUntil([&] { return dialog->property("opened").toBool(); });
    REQUIRE(dialog->property("opened").toBool());
    auto* picker = findObject(dialog, QStringLiteral("layoutOrientationPicker"));
    REQUIRE(picker);
    CHECK(picker->property("currentIndex").toInt() == 1);
    const auto landscape = song.score.layoutSettings();
    auto* preview = findObject(dialog, QStringLiteral("layoutPreview"));
    REQUIRE(preview);
    CHECK(preview->property("landscape").toBool());
    CHECK(preview->property("pageRatio").toDouble() > 1.0);
    const auto work = song.score.layoutWork();
    REQUIRE(QMetaObject::invokeMethod(picker, "activated", Q_ARG(int, 0)));
    CHECK_FALSE(dialog->property("landscape").toBool());
    CHECK_FALSE(preview->property("landscape").toBool());
    CHECK(preview->property("pageRatio").toDouble() < 1.0);
    CHECK(song.score.layoutSettings() == landscape);
    CHECK(song.score.layoutWork() == work);
    REQUIRE(QMetaObject::invokeMethod(dialog, "reject"));
    waitUntil([&] { return !dialog->property("visible").toBool(); });
    CHECK(song.score.layoutSettings() == landscape);
    REQUIRE(QMetaObject::invokeMethod(dialog, "open"));
    waitUntil([&] { return dialog->property("opened").toBool(); });
    REQUIRE(dialog->property("opened").toBool());
    CHECK(preview->property("landscape").toBool());
    REQUIRE(QMetaObject::invokeMethod(picker, "activated", Q_ARG(int, 0)));
    REQUIRE(QMetaObject::invokeMethod(dialog, "accept"));
    CHECK(song.score.layoutSettings().value(QStringLiteral("paperWidth")).toDouble() == 210.0);
    CHECK(song.score.layoutSettings().value(QStringLiteral("paperHeight")).toDouble() == 297.0);
    song.score.undo();
    CHECK(song.score.layoutSettings() == landscape);
    CHECK(view->property("horizontal").toBool());

    INFO(warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(warnings.isEmpty());
}

#include "test_score_orientation_menu.moc"
