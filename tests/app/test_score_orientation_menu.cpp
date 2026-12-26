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

TEST_CASE("ScoreOrientationMenu: four views, a click or a key each, and the paper's settings",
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

    auto* buttonLabel = findItem(button, QStringLiteral("scoreOrientationButtonLabel"));
    REQUIRE(buttonLabel != nullptr);
    CHECK(buttonLabel->property("text").toString() == QStringLiteral("Pages"));
    CHECK_FALSE(button->property("menuOpen").toBool());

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

    auto* popupContent = popup->property("contentItem").value<QQuickItem*>();
    REQUIRE(popupContent != nullptr);

    // The four views and the paper's settings are reachable by Tab.
    {
        AccessibleControls controls;
        controls.walk(popupContent);
        INFO(controls.problems().join(QStringLiteral("; ")).toStdString());
        CHECK(controls.problems().isEmpty());
        CHECK(tabStops(popupContent).size() == 5);
    }

    const auto view = [&](const char* name) {
        auto* tile = findItem(popupContent, QString::fromLatin1(name));
        REQUIRE(tile != nullptr);
        return tile;
    };
    auto* pagesDown = view("pagesDownOption");
    auto* pagesAcross = view("pagesAcrossOption");
    auto* stripDown = view("continuousDownOption");
    auto* stripAcross = view("continuousAcrossOption");
    auto* paperLabel = view("paperOrientationLabel");
    auto* settingsButton = view("paperLayoutSettingsButton");
    const auto onlyChosen = [&](const QQuickItem* chosen) {
        return std::ranges::all_of(std::array{pagesDown, pagesAcross, stripDown, stripAcross},
                                   [&](const QQuickItem* tile) {
                                       return tile->property("chosen").toBool() == (tile == chosen);
                                   });
    };
    CHECK(onlyChosen(pagesDown));
    CHECK(paperLabel->property("text").toString() == QStringLiteral("Paper: Portrait"));

    // One click changes both what is shown and the way it goes, and each only
    // once; the one chosen changes nothing.
    clickButton(stripAcross);
    CHECK(onlyChosen(stripAcross));
    CHECK(button->property("readingDirection").toString() == QStringLiteral("horizontal"));
    CHECK(button->property("continuous").toBool());
    CHECK(buttonLabel->property("text").toString() == QStringLiteral("Continuous"));
    clickButton(stripAcross);
    REQUIRE(spy.directions == QStringList{QStringLiteral("horizontal")});
    REQUIRE(spy.continuousValues == QList<bool>{true});

    clickButton(pagesAcross);
    CHECK(onlyChosen(pagesAcross));
    REQUIRE(spy.directions == QStringList{QStringLiteral("horizontal")});
    REQUIRE(spy.continuousValues == QList<bool>{true, false});

    // The paper's shape is not the way the score is read.
    button->setProperty("paperLandscape", true);
    QCoreApplication::processEvents();
    CHECK(paperLabel->property("text").toString() == QStringLiteral("Paper: Landscape"));
    CHECK(onlyChosen(pagesAcross));
    clickButton(pagesDown);
    CHECK(onlyChosen(pagesDown));

    // The paper's button closes the menu and asks for its settings.
    clickButton(settingsButton);
    waitUntil([&] { return !popup->property("visible").toBool(); });
    CHECK(spy.layoutSettingsCount == 1);
    CHECK_FALSE(button->property("menuOpen").toBool());

    // With the keyboard it opens on the view chosen, the arrows go round the
    // drawings, and Escape comes back to the button.
    button->forceActiveFocus(Qt::TabFocusReason);
    QCoreApplication::processEvents();
    REQUIRE(button->hasActiveFocus());
    sendKey(window, Qt::Key_Return);
    waitUntil([&] { return popup->property("opened").toBool(); });
    CHECK(pagesDown->hasActiveFocus());
    sendKey(window, Qt::Key_Down);
    CHECK(stripDown->hasActiveFocus());
    sendKey(window, Qt::Key_Right);
    CHECK(stripAcross->hasActiveFocus());
    sendKey(window, Qt::Key_Up);
    CHECK(pagesAcross->hasActiveFocus());
    sendKey(window, Qt::Key_Return);
    CHECK(onlyChosen(pagesAcross));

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
    auto* pageViewButton = findItem(statusBar, QStringLiteral("pageViewButton"));
    auto* continuousViewButton = findItem(statusBar, QStringLiteral("continuousViewButton"));
    REQUIRE(orientationButton != nullptr);
    CHECK(pageViewButton == nullptr);
    CHECK(continuousViewButton == nullptr);

    statusBar->ensurePolished();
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

    auto* pageOption = findItem(popupContent, QStringLiteral("pagesAcrossOption"));
    auto* continuousOption = findItem(popupContent, QStringLiteral("continuousAcrossOption"));
    auto* paperLabel = findItem(popupContent, QStringLiteral("paperOrientationLabel"));
    auto* settingsButton = findItem(popupContent, QStringLiteral("paperLayoutSettingsButton"));
    REQUIRE(pageOption != nullptr);
    REQUIRE(continuousOption != nullptr);
    REQUIRE(paperLabel != nullptr);
    REQUIRE(settingsButton != nullptr);

    clickButton(pageOption);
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
    CHECK(continuousOption->property("chosen").toBool());
    CHECK_FALSE(pageOption->property("chosen").toBool());
    song.score.setContinuous(false);
    CHECK(modeGlyph->property("path").toString() == pagePath);
    CHECK_FALSE(song.score.continuous());
    CHECK(pageOption->property("chosen").toBool());
    CHECK_FALSE(continuousOption->property("chosen").toBool());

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
