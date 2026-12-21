// SPDX-License-Identifier: AGPL-3.0-or-later
// Searchable Add track dialog (IT-02): opens via the shared edit.addTrack
// command from the main menu, command palette, folded track list, detached
// panel window, closed panel and empty track list; searches bilingual aliases;
// filters families, favourites and recents; clears and cancels without creating
// a track; guards double-clicks; removes creation from the right inspector.
#include "accessible_controls.hpp"
#include "instrument_choices.hpp"
#include "panel_layout.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMetaObject>
#include <QMouseEvent>
#include <QObject>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariant>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

using ghostnote::app::AccessibleControls;
using ghostnote::app::InstrumentChoices;
using ghostnote::app::PanelLayout;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

QStringList& heardWarnings() {
    static QStringList warnings;
    return warnings;
}

QtMessageHandler& previousHandler() {
    static QtMessageHandler handler = nullptr;
    return handler;
}

void collectWarnings(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    const bool runnerEnvWarning =
        message.startsWith(QStringLiteral("QFontDatabase: Cannot find font directory")) ||
        message.startsWith(QStringLiteral("Populating font family aliases took")) ||
        message.startsWith(QStringLiteral("OpenThemeData() failed")) ||
        message.startsWith(QStringLiteral("QUnifiedTimer::stopAnimationDriver")) ||
        ((message.contains(QStringLiteral("Scroll.qml")) ||
          message.contains(QStringLiteral("Picker.qml"))) &&
         message.contains(QStringLiteral("does not support customization")));
    if (!runnerEnvWarning &&
        (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)) {
        heardWarnings().append(message);
    }
    if (previousHandler() != nullptr) {
        previousHandler()(type, context, message);
    }
}

struct WarningScope {
    WarningScope() {
        heardWarnings().clear();
        previousHandler() = qInstallMessageHandler(collectWarnings);
    }
    ~WarningScope() { qInstallMessageHandler(previousHandler()); }
};

template <typename Done>
bool settle(Done done, int timeoutMs = 5000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

QQuickItem* visualChild(QQuickItem* parent, const QString& objectName) {
    if (parent == nullptr) {
        return nullptr;
    }
    for (QQuickItem* child : parent->childItems()) {
        if (child->objectName() == objectName) {
            return child;
        }
        if (QQuickItem* nested = visualChild(child, objectName)) {
            return nested;
        }
    }
    return nullptr;
}

QObject* findCommandItem(QQuickWindow* window, const QString& command) {
    const QQmlListReference items(window, "commandItems");
    for (qsizetype at = 0; at < items.count(); ++at) {
        QObject* item = items.at(at);
        if (item != nullptr && item->property("command").toString() == command) {
            return item;
        }
    }
    return nullptr;
}

void sendKey(QQuickWindow* window, Qt::Key key, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QKeyEvent press(QEvent::KeyPress, key, mods);
    QKeyEvent release(QEvent::KeyRelease, key, mods);
    QCoreApplication::sendEvent(window, &press);
    QCoreApplication::sendEvent(window, &release);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

void sendDoubleClick(QQuickItem* item) {
    REQUIRE(item != nullptr);
    QQuickWindow* win = item->window();
    REQUIRE(win != nullptr);
    const QPointF local(item->width() * 0.35, item->height() * 0.5);
    const QPointF scene = item->mapToScene(local);
    for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease,
                                    QEvent::MouseButtonDblClick, QEvent::MouseButtonRelease}) {
        QMouseEvent ev(type, scene, win->mapToGlobal(scene), Qt::LeftButton,
                       type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                       Qt::NoModifier);
        QCoreApplication::sendEvent(win, &ev);
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

std::unique_ptr<QQmlApplicationEngine> loadMainWindow(const QTemporaryDir& dir,
                                                      QQuickWindow*& outWindow) {
    auto engine = std::make_unique<QQmlApplicationEngine>();
    engine->setInitialProperties({
        {QStringLiteral("rememberSettings"), false},
        {QStringLiteral("windowStateFile"), dir.filePath(QStringLiteral("window.ini"))},
        {QStringLiteral("recoveryFolder"), dir.filePath(QStringLiteral("recovery"))},
    });
    engine->loadFromModule("Ghostnote.App", "Main");
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    REQUIRE_FALSE(engine->rootObjects().isEmpty());
    outWindow = qobject_cast<QQuickWindow*>(engine->rootObjects().front());
    REQUIRE(outWindow != nullptr);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return engine;
}

bool waitForDialogOpen(QQuickWindow* window, QObject*& outDialog) {
    return settle([&] {
        outDialog = window->findChild<QObject*>(QStringLiteral("addTrackDialog"));
        return outDialog != nullptr && outDialog->property("opened").toBool();
    });
}

bool waitForDialogClose(QObject* dialog) {
    return settle([&] { return dialog != nullptr && !dialog->property("opened").toBool(); });
}

} // namespace

TEST_CASE("Add track dialog: opens from closed panel, palette, folded list and detached window; "
          "inspector removes creation",
          "[app][instrument]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());

    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);

    // Lazy loader: not instantiated with the window.
    CHECK(window->findChild<QObject*>(QStringLiteral("addTrackDialog")) == nullptr);

    QObject* addTrackItem = findCommandItem(window, QStringLiteral("edit.addTrack"));
    REQUIRE(addTrackItem != nullptr);
    CHECK(addTrackItem->objectName() == QStringLiteral("addTrackItem"));
    // Disabled without an open song.
    CHECK_FALSE(addTrackItem->property("enabled").toBool());

    auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
    REQUIRE(documents != nullptr);
    REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                      Q_ARG(QString, QStringLiteral("electric-guitar"))));
    auto* score = window->property("score").value<ScoreDocument*>();
    REQUIRE(score != nullptr);
    REQUIRE(settle([&] { return score->pageCount() > 0 && !score->busy(); }));
    CHECK(addTrackItem->property("enabled").toBool());
    CHECK(score->tracks().size() == 1);

    auto* panels = window->findChild<PanelLayout*>(QStringLiteral("panelLayout"));
    REQUIRE(panels != nullptr);

    // 1. Closed lower panel: main menu command edit.addTrack opens the dialog and focuses search.
    panels->hide(QStringLiteral("piano-roll"));
    panels->hide(QStringLiteral("tracks"));
    REQUIRE_FALSE(panels->tracks()->open());

    REQUIRE(QMetaObject::invokeMethod(addTrackItem, "triggered"));
    QObject* dialog = nullptr;
    REQUIRE(waitForDialogOpen(window, dialog));

    auto* searchField = visualChild(window->contentItem(), QStringLiteral("addTrackSearchField"));
    REQUIRE(searchField != nullptr);
    CHECK(settle([&] { return searchField->hasActiveFocus(); }));

    auto* cancelBtn = visualChild(window->contentItem(), QStringLiteral("addTrackCancelButton"));
    REQUIRE(cancelBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(cancelBtn, "clicked"));
    REQUIRE(waitForDialogClose(dialog));
    CHECK(score->tracks().size() == 1);

    // 2. Command palette search finds Add track and opens the dialog.
    auto* palette = window->findChild<QObject*>(QStringLiteral("commandPalette"));
    REQUIRE(palette != nullptr);
    REQUIRE(
        QMetaObject::invokeMethod(palette, "show", Q_ARG(QString, QStringLiteral("add track"))));
    REQUIRE(settle([&] {
        return palette->property("opened").toBool() &&
               palette->property("chosenId").toString() == QStringLiteral("menu:Edit/addTrackItem");
    }));
    REQUIRE(QMetaObject::invokeMethod(palette, "runChosen", Q_ARG(bool, false)));
    REQUIRE(waitForDialogOpen(window, dialog));
    sendKey(window, Qt::Key_Escape);
    REQUIRE(waitForDialogClose(dialog));
    CHECK(score->tracks().size() == 1);

    // 3. Folded track list: Tracks panel open, folded to icons only, + button opens Add track.
    panels->show(QStringLiteral("tracks"));
    QQuickItem* tracksPane = nullptr;
    QQuickItem* foldBtn = nullptr;
    QQuickItem* lowerAddBtn = nullptr;
    REQUIRE(settle([&] {
        tracksPane = visualChild(window->contentItem(), QStringLiteral("tracksPane"));
        foldBtn = visualChild(window->contentItem(), QStringLiteral("tracksFold"));
        lowerAddBtn = visualChild(window->contentItem(), QStringLiteral("lowerAddTrackButton"));
        return tracksPane != nullptr && tracksPane->isVisible() && foldBtn != nullptr &&
               lowerAddBtn != nullptr && lowerAddBtn->isVisible();
    }));
    if (foldBtn->isVisible()) {
        REQUIRE(QMetaObject::invokeMethod(foldBtn, "clicked"));
        REQUIRE(settle([&] { return tracksPane->property("folded").toBool(); }));
    }
    REQUIRE(QMetaObject::invokeMethod(lowerAddBtn, "clicked"));
    REQUIRE(waitForDialogOpen(window, dialog));
    REQUIRE(QMetaObject::invokeMethod(dialog, "reject"));
    REQUIRE(waitForDialogClose(dialog));
    CHECK(score->tracks().size() == 1);

    // 4. Detached window: Tracks in a window of its own, + button opens Add track.
    panels->detach(QStringLiteral("tracks"));
    QQuickWindow* detachedWin = nullptr;
    QQuickItem* detachedAddBtn = nullptr;
    REQUIRE(settle([&] {
        for (QWindow* top : QGuiApplication::topLevelWindows()) {
            if (top == window) {
                continue;
            }
            if (auto* qw = qobject_cast<QQuickWindow*>(top)) {
                if (auto* lp =
                        visualChild(qw->contentItem(), QStringLiteral("lowerPanelElsewhere"));
                    lp != nullptr && lp->isVisible() &&
                    lp->property("activeTab").toString() == QStringLiteral("tracks")) {
                    detachedWin = qw;
                    detachedAddBtn = visualChild(lp, QStringLiteral("lowerAddTrackButton"));
                    return detachedAddBtn != nullptr && detachedAddBtn->isVisible();
                }
            }
        }
        return false;
    }));
    REQUIRE(detachedWin != nullptr);
    REQUIRE(detachedAddBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(detachedAddBtn, "clicked"));
    REQUIRE(waitForDialogOpen(window, dialog));
    REQUIRE(QMetaObject::invokeMethod(dialog, "reject"));
    REQUIRE(waitForDialogClose(dialog));
    CHECK(score->tracks().size() == 1);

    panels->dock(QStringLiteral("tracks"));
    REQUIRE(settle([&] { return !panels->tracks()->detached(); }));

    // Track has its own rail button and opens without first opening Song.
    auto* button = visualChild(window->contentItem(), QStringLiteral("trackPaneRailButton"));
    REQUIRE(button != nullptr);
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    CHECK(panels->track()->open());
    CHECK_FALSE(panels->song()->open());
    QQuickItem* trackPanel = nullptr;
    QQuickItem* removeBtn = nullptr;
    REQUIRE(settle([&] {
        trackPanel = visualChild(window->contentItem(), QStringLiteral("trackPanel"));
        removeBtn = visualChild(window->contentItem(), QStringLiteral("trackRemoveButton"));
        return trackPanel != nullptr && removeBtn != nullptr;
    }));
    // No Add track button or AddTrackMenu remains in SongPane.
    QList<QQuickItem*> stack{trackPanel};
    while (!stack.isEmpty()) {
        QQuickItem* cur = stack.takeLast();
        CHECK_FALSE(cur->property("text").toString().contains(QStringLiteral("Add track")));
        for (QQuickItem* child : cur->childItems()) {
            stack.append(child);
        }
    }
    CHECK_FALSE(removeBtn->isVisible());
    score->addTrack(QStringLiteral("electric-bass"));
    REQUIRE(settle([&] { return removeBtn->isVisible() && !score->busy(); }));

    // A rename in progress belongs to this tab, even if the next track has
    // the same name and editingFinished arrives after the document switch.
    auto* name = visualChild(trackPanel, QStringLiteral("trackNameField"));
    REQUIRE(name);
    const int original = trackPanel->property("index").toInt();
    name->setProperty("text", QStringLiteral("Rhythm"));
    REQUIRE(QMetaObject::invokeMethod(name, "textEdited"));
    REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                      Q_ARG(QString, QStringLiteral("electric-guitar"))));
    auto* other = window->property("score").value<ScoreDocument*>();
    REQUIRE(other);
    REQUIRE(other != score);
    REQUIRE(settle([&] { return other->pageCount() > 0 && !other->busy(); }));
    REQUIRE(QMetaObject::invokeMethod(name, "editingFinished"));
    CHECK(score->trackNames().at(original) == QStringLiteral("Rhythm"));
    CHECK(other->trackNames().front() != QStringLiteral("Rhythm"));
    CHECK_FALSE(other->modified());

    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("TracksPane empty track list offers an accessible Add track CTA", "[app][instrument]") {
    const WarningScope warnings;
    ScoreDocument emptyDoc;
    REQUIRE(emptyDoc.tracks().isEmpty());

    QQmlEngine engine;
    QQuickWindow window;
    window.resize(760, 320);

    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        Item {
            id: host
            required property ScoreDocument document
            property int requested: 0
            width: 760
            height: 320

            QtObject {
                id: settings
                property bool timeline: true
                property bool folded: false
                property int side: 442
                property int rowHeight: 44
            }
            MeterHub { id: meters }

            TracksPane {
                id: pane
                anchors.fill: parent
                document: host.document
                position: 0
                speed: 1
                playing: false
                meters: meters
                settings: settings
                onAddTrackRequested: host.requested += 1
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());

    std::unique_ptr<QObject> host(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&emptyDoc)}}));
    auto* hostItem = qobject_cast<QQuickItem*>(host.get());
    REQUIRE(hostItem != nullptr);
    hostItem->setParentItem(window.contentItem());
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);

    auto* emptyState = visualChild(hostItem, QStringLiteral("emptyTracksState"));
    auto* emptyAddBtn = visualChild(hostItem, QStringLiteral("emptyTracksAddButton"));
    REQUIRE(emptyState != nullptr);
    REQUIRE(emptyAddBtn != nullptr);
    CHECK(emptyState->isVisible());
    CHECK(emptyAddBtn->isVisible());
    CHECK(emptyAddBtn->isEnabled());

    REQUIRE(QMetaObject::invokeMethod(emptyAddBtn, "clicked"));
    CHECK(host->property("requested").toInt() == 1);

    AccessibleControls controls;
    controls.walk(window.contentItem());
    INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
    CHECK(controls.problems().isEmpty());

    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Add track dialog: bilingual search, empty state, keyboard, favourites, recents and "
          "double-click guard",
          "[app][instrument]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString settingsPath = dir.filePath(QStringLiteral("instruments.ini"));

    SongToEdit song("new");
    REQUIRE(song.score.tracks().size() == 1);

    QQmlEngine engine;
    QQuickWindow window;
    window.resize(900, 700);
    window.show();

    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        Item {
            id: host
            required property ScoreDocument document
            required property string settingsFile
            property int addedCount: 0
            property int lastAddedTrack: -1
            anchors.fill: parent
            AddTrackDialog {
                id: dlg
                objectName: "addTrackDialog"
                parent: host
                anchors.centerIn: parent
                document: host.document
                settingsFile: host.settingsFile
                remember: true
                onAdded: track => {
                    host.addedCount += 1;
                    host.lastAddedTrack = track;
                }
            }
            function openDialog() { dlg.open(); }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());

    std::unique_ptr<QObject> host(component.createWithInitialProperties({
        {QStringLiteral("document"), QVariant::fromValue(&song.score)},
        {QStringLiteral("settingsFile"), settingsPath},
    }));
    auto* hostItem = qobject_cast<QQuickItem*>(host.get());
    REQUIRE(hostItem != nullptr);
    hostItem->setParentItem(window.contentItem());
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);

    auto* dialog = host->findChild<QObject*>(QStringLiteral("addTrackDialog"));
    REQUIRE(dialog != nullptr);

    REQUIRE(QMetaObject::invokeMethod(host.get(), "openDialog"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));

    auto* searchField = visualChild(window.contentItem(), QStringLiteral("addTrackSearchField"));
    auto* searchClear = visualChild(window.contentItem(), QStringLiteral("addTrackSearchClear"));
    auto* acceptBtn = visualChild(window.contentItem(), QStringLiteral("addTrackAcceptButton"));
    auto* emptyPanel = visualChild(window.contentItem(), QStringLiteral("addTrackSearchEmpty"));
    auto* emptyClearBtn =
        visualChild(window.contentItem(), QStringLiteral("addTrackEmptyClearButton"));
    REQUIRE(searchField != nullptr);
    REQUIRE(searchClear != nullptr);
    REQUIRE(acceptBtn != nullptr);
    REQUIRE(emptyPanel != nullptr);
    REQUIRE(emptyClearBtn != nullptr);
    REQUIRE(settle([&] { return searchField->hasActiveFocus(); }));

    // Accessible controls in browse mode.
    {
        AccessibleControls controls;
        controls.walk(window.contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    // 1. Search by English alias ("nylon" -> classical-guitar).
    searchField->setProperty("text", QStringLiteral("nylon"));
    REQUIRE(settle([&] {
        return visualChild(window.contentItem(), QStringLiteral("addTrackRow-classical-guitar")) !=
               nullptr;
    }));
    const QString nylonSelected = dialog->property("selectedPresetId").toString();
    INFO("selectedPresetId=" << nylonSelected.toStdString() << " currentResultIndex="
                             << dialog->property("currentResultIndex").toInt());
    CHECK(nylonSelected == QStringLiteral("classical-guitar"));

    // Accessible controls in search mode.
    {
        AccessibleControls controls;
        controls.walk(window.contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    // 2. Search by Spanish alias with & without accents ("batería" / "bateria" -> drum-kit,
    // "española" -> classical-guitar).
    searchField->setProperty("text", QStringLiteral("bateria"));
    REQUIRE(settle([&] {
        return visualChild(window.contentItem(), QStringLiteral("addTrackRow-drum-kit")) != nullptr;
    }));
    searchField->setProperty("text", QStringLiteral("batería"));
    REQUIRE(settle([&] {
        return visualChild(window.contentItem(), QStringLiteral("addTrackRow-drum-kit")) != nullptr;
    }));
    searchField->setProperty("text", QStringLiteral("espanola"));
    REQUIRE(settle([&] {
        return visualChild(window.contentItem(), QStringLiteral("addTrackRow-classical-guitar")) !=
               nullptr;
    }));

    // 3. Useful empty search result + Clear search restores list without adding a track.
    searchField->setProperty("text", QStringLiteral("kazoo-orchestra"));
    REQUIRE(settle([&] { return emptyPanel->isVisible(); }));
    CHECK_FALSE(acceptBtn->isEnabled());

    // Accessible controls in empty search state.
    {
        AccessibleControls controls;
        controls.walk(window.contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    REQUIRE(QMetaObject::invokeMethod(emptyClearBtn, "clicked"));
    REQUIRE(settle([&] {
        return searchField->property("text").toString().isEmpty() && !emptyPanel->isVisible();
    }));
    CHECK(dialog->property("opened").toBool());
    CHECK(song.score.tracks().size() == 1);

    // 4. Clear button works without adding a track.
    searchField->setProperty("text", QStringLiteral("piano"));
    REQUIRE(settle([&] { return searchClear->isVisible(); }));
    REQUIRE(QMetaObject::invokeMethod(searchClear, "clicked"));
    REQUIRE(settle([&] { return searchField->property("text").toString().isEmpty(); }));
    CHECK(song.score.tracks().size() == 1);

    // 5. Star favourite ("piano") and add via keyboard navigation ("bajo" -> Down -> Enter).
    auto* pianoStar = visualChild(window.contentItem(), QStringLiteral("addTrackStar-piano"));
    if (pianoStar == nullptr) {
        auto* kbCat =
            visualChild(window.contentItem(), QStringLiteral("addTrackCategory-keyboards"));
        REQUIRE(kbCat != nullptr);
        REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategory",
                                          Q_ARG(QString, QStringLiteral("keyboards"))));
        REQUIRE(settle([&] {
            pianoStar = visualChild(window.contentItem(), QStringLiteral("addTrackStar-piano"));
            return pianoStar != nullptr;
        }));
    }
    REQUIRE(QMetaObject::invokeMethod(pianoStar, "clicked"));
    auto* choices = dialog->property("instrumentChoices").value<InstrumentChoices*>();
    REQUIRE(choices != nullptr);
    CHECK(choices->isFavourite(QStringLiteral("piano")));

    searchField->forceActiveFocus();
    searchField->setProperty("text", QStringLiteral("bajo"));
    REQUIRE(settle([&] {
        return visualChild(window.contentItem(), QStringLiteral("addTrackRow-electric-bass")) !=
               nullptr;
    }));
    const QString firstMatch = dialog->property("selectedPresetId").toString();
    sendKey(&window, Qt::Key_Down);
    const QString secondMatch = dialog->property("selectedPresetId").toString();
    CHECK(secondMatch != firstMatch);
    sendKey(&window, Qt::Key_Return);
    REQUIRE(waitForDialogClose(dialog));
    REQUIRE(song.score.tracks().size() == 2);
    CHECK(host->property("addedCount").toInt() == 1);
    CHECK(host->property("lastAddedTrack").toInt() == 1);
    CHECK(choices->recentIds().front() == secondMatch);

    // 6. Double-click adds ONLY ONCE (and duplicate addPreset calls during close are ignored).
    REQUIRE(QMetaObject::invokeMethod(host.get(), "openDialog"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    searchField->setProperty("text", QStringLiteral("rhodes"));
    QQuickItem* epRow = nullptr;
    REQUIRE(settle([&] {
        epRow = visualChild(window.contentItem(), QStringLiteral("addTrackRow-electric-piano"));
        return epRow != nullptr && epRow->isVisible();
    }));
    sendDoubleClick(epRow);
    // Simulate any extra activation while closing.
    REQUIRE(QMetaObject::invokeMethod(dialog, "addPreset",
                                      Q_ARG(QString, QStringLiteral("electric-piano"))));
    REQUIRE(waitForDialogClose(dialog));
    CHECK(song.score.tracks().size() == 3);
    CHECK(host->property("addedCount").toInt() == 2);
    CHECK(choices->recentIds().front() == QStringLiteral("electric-piano"));

    // 7. Persistence across dialog instances: fresh dialog reads favourites & recents from INI.
    std::unique_ptr<QObject> reloadedHost(component.createWithInitialProperties({
        {QStringLiteral("document"), QVariant::fromValue(&song.score)},
        {QStringLiteral("settingsFile"), settingsPath},
    }));
    auto* reloadedItem = qobject_cast<QQuickItem*>(reloadedHost.get());
    REQUIRE(reloadedItem != nullptr);
    reloadedItem->setParentItem(window.contentItem());
    auto* reloadedDialog = reloadedHost->findChild<QObject*>(QStringLiteral("addTrackDialog"));
    REQUIRE(reloadedDialog != nullptr);
    auto* reloadedChoices =
        reloadedDialog->property("instrumentChoices").value<InstrumentChoices*>();
    REQUIRE(reloadedChoices != nullptr);
    CHECK(reloadedChoices->isFavourite(QStringLiteral("piano")));
    CHECK(reloadedChoices->recentIds().front() == QStringLiteral("electric-piano"));

    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Side docks: restored widths leave room for the score", "[app][panels]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);
    window->resize(1280, 800);
    auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
    REQUIRE(documents != nullptr);
    REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                      Q_ARG(QString, QStringLiteral("electric-guitar"))));
    auto* panels = window->findChild<PanelLayout*>(QStringLiteral("panelLayout"));
    REQUIRE(panels != nullptr);
    panels->show(QStringLiteral("note-effects"));
    panels->show(QStringLiteral("song"));
    auto* left = visualChild(window->contentItem(), QStringLiteral("leftDock"));
    auto* right = visualChild(window->contentItem(), QStringLiteral("rightDock"));
    REQUIRE(left != nullptr);
    REQUIRE(right != nullptr);
    panels->noteEffects()->setWidth(300);
    panels->song()->setWidth(390);
    REQUIRE(settle([&] { return left->width() == 300 && right->width() == 390; }));
    panels->song()->setWidth(1000);
    CHECK(left->width() + right->width() <= window->width() - 400);
    CHECK(panels->song()->width() == 1000);
    panels->song()->setWidth(0);
    CHECK(left->width() == 300);
    CHECK(settle([&] { return right->width() == 320; }));
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}
