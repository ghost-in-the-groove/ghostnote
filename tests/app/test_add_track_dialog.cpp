// SPDX-License-Identifier: AGPL-3.0-or-later
// Searchable Add track dialog (IT-02): opens via the shared edit.addTrack
// command from the main menu, command palette, folded track list, detached
// panel window, closed panel and empty track list; searches bilingual aliases;
// filters families, favourites and recents; clears and cancels without creating
// a track; guards double-clicks; removes creation from the right inspector.
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/output_device.hpp>

#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "instrument_choices.hpp"
#include "panel_layout.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QColor>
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

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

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

class FakeAuditionDevice final : public ghostnote::audio::OutputDevice {
public:
    [[nodiscard]] bool hasSource() const noexcept { return source_.load() != nullptr; }

    float renderBlocks(double seconds) {
        auto* source = source_.load();
        if (source == nullptr) {
            return 0.0f;
        }
        auto frames = static_cast<std::size_t>(std::lround(seconds * 48000.0));
        std::vector<float> left(256);
        std::vector<float> right(256);
        float peak = 0.0f;
        while (frames > 0) {
            const std::size_t n = std::min(frames, left.size());
            std::ranges::fill(left, 0.0f);
            std::ranges::fill(right, 0.0f);
            source->render(std::span(left.data(), n), std::span(right.data(), n));
            if (source->wasActive()) {
                ++activeBlocks_;
            }
            for (const float s : std::span(left).first(n)) {
                peak = std::max(peak, std::abs(s));
            }
            frames -= n;
        }
        return peak;
    }

    [[nodiscard]] int activeBlocks() const noexcept { return activeBlocks_; }

    std::expected<void, std::string>
    open(const ghostnote::audio::OutputDeviceChoice& /*device*/) override {
        open_.store(true);
        return {};
    }
    std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override {
        return open_.load() ? "Fake / Default" : std::string();
    }
    [[nodiscard]] double sampleRate() const override { return open_.load() ? 48000.0 : 0.0; }
    void setSource(ghostnote::audio::AudioSource* source) override { source_.store(source); }
    void playTone(double /*frequencyHz*/, double /*seconds*/) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}

private:
    std::atomic<bool> open_{false};
    int activeBlocks_ = 0;
    std::atomic<ghostnote::audio::AudioSource*> source_{nullptr};
};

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

    // The existing colour menu reaches the same filtered picker as Add track.
    auto* tile = visualChild(trackPanel, QStringLiteral("trackColourTile"));
    REQUIRE(tile != nullptr);
    REQUIRE(QMetaObject::invokeMethod(tile, "clicked"));
    QQuickItem* changeIcon = nullptr;
    REQUIRE(settle([&] {
        changeIcon = visualChild(window->contentItem(), QStringLiteral("chooseTrackIcon"));
        return changeIcon && changeIcon->isVisible();
    }));
    REQUIRE(QMetaObject::invokeMethod(changeIcon, "clicked"));
    QQuickItem* body = nullptr;
    REQUIRE(settle([&] {
        body = visualChild(window->contentItem(), QStringLiteral("trackIconChoice-guitar_body_sg"));
        return body && body->isVisible();
    }));
    CHECK(visualChild(window->contentItem(), QStringLiteral("trackIconChoice-piano_keys")) ==
          nullptr);
    REQUIRE(QMetaObject::invokeMethod(body, "clicked"));
    REQUIRE(score->tracks().front().toMap().value(QStringLiteral("icon")).toString() ==
            QStringLiteral("guitar_body_sg"));
    score->undo();
    CHECK(score->tracks().front().toMap().value(QStringLiteral("icon")).toString() ==
          QStringLiteral("electric-guitar"));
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
    auto* icon = visualChild(epRow, QStringLiteral("addTrackIcon-electric-piano"));
    REQUIRE(icon != nullptr);
    REQUIRE(QMetaObject::invokeMethod(icon, "clicked"));
    QQuickItem* keys = nullptr;
    REQUIRE(settle([&] {
        keys = visualChild(window.contentItem(), QStringLiteral("trackIconChoice-piano_keys"));
        return keys != nullptr && keys->isVisible();
    }));
    CHECK(visualChild(window.contentItem(), QStringLiteral("trackIconChoice-guitar_body_sg")) ==
          nullptr);
    REQUIRE(QMetaObject::invokeMethod(keys, "clicked"));
    REQUIRE(
        settle([&] { return icon->property("key").toString() == QStringLiteral("piano_keys"); }));
    sendDoubleClick(epRow);
    // Simulate any extra activation while closing.
    REQUIRE(QMetaObject::invokeMethod(dialog, "addPreset",
                                      Q_ARG(QString, QStringLiteral("electric-piano"))));
    REQUIRE(waitForDialogClose(dialog));
    REQUIRE(song.score.tracks().size() == 3);
    CHECK(song.score.tracks().at(2).toMap().value(QStringLiteral("icon")).toString() ==
          QStringLiteral("piano_keys"));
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

TEST_CASE("Add track dialog: audition, setup, missing-sound notice, compatible tuning, and "
          "atomic undo/redo (IT-03)",
          "[app][instrument]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString settingsPath = dir.filePath(QStringLiteral("instruments.ini"));

    SongToEdit song("new");
    REQUIRE(song.score.tracks().size() == 1);
    REQUIRE(song.score.pageCount() > 0);
    song.score.typeDigit(5);
    REQUIRE(settle([&] { return !song.score.busy() && song.score.sequence() != nullptr; }));

    FakeAuditionDevice* rawDevice = nullptr;
    AudioController audio([&rawDevice] {
        auto dev = std::make_unique<FakeAuditionDevice>();
        rawDevice = dev.get();
        return dev;
    });
    audio.setDocument(&song.score);
    audio.seek(0.75);
    const double initialPosition = audio.position();
    CHECK(initialPosition == 0.75);
    const QVariantList tracksBefore = song.score.tracks();
    const bool modifiedBefore = song.score.modified();

    QQmlEngine engine;
    QQuickWindow window;
    window.resize(980, 740);
    window.show();

    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        Item {
            id: host
            required property ScoreDocument document
            required property AudioController playback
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
                playback: host.playback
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
        {QStringLiteral("playback"), QVariant::fromValue(&audio)},
        {QStringLiteral("settingsFile"), settingsPath},
    }));
    auto* hostItem = qobject_cast<QQuickItem*>(host.get());
    REQUIRE(hostItem != nullptr);
    hostItem->setParentItem(window.contentItem());
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);

    auto* dialog = host->findChild<QObject*>(QStringLiteral("addTrackDialog"));
    REQUIRE(dialog != nullptr);

    // 1. Opening leaves the song and playback position alone, and populates IT-01 defaults.
    REQUIRE(QMetaObject::invokeMethod(host.get(), "openDialog"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    CHECK(song.score.tracks() == tracksBefore);
    CHECK(song.score.modified() == modifiedBefore);
    CHECK(audio.position() == initialPosition);
    CHECK_FALSE(audio.playingSong());

    auto* searchField = visualChild(window.contentItem(), QStringLiteral("addTrackSearchField"));
    auto* auditionBtn = visualChild(window.contentItem(), QStringLiteral("addTrackAuditionButton"));
    auto* soundNotice = visualChild(window.contentItem(), QStringLiteral("addTrackSoundNotice"));
    auto* nameField = visualChild(window.contentItem(), QStringLiteral("addTrackNameField"));
    auto* soundPicker = visualChild(window.contentItem(), QStringLiteral("addTrackSoundPicker"));
    auto* percussionLabel =
        visualChild(window.contentItem(), QStringLiteral("addTrackPercussionSound"));
    auto* viewSelector = visualChild(window.contentItem(), QStringLiteral("addTrackViewSelector"));
    auto* iconPicker = visualChild(window.contentItem(), QStringLiteral("addTrackIconPicker"));
    auto* colourBtn = visualChild(window.contentItem(), QStringLiteral("addTrackColourButton"));
    auto* tuningPicker = visualChild(window.contentItem(), QStringLiteral("addTrackTuningPicker"));
    auto* tuningError = visualChild(window.contentItem(), QStringLiteral("addTrackTuningError"));
    auto* acceptBtn = visualChild(window.contentItem(), QStringLiteral("addTrackAcceptButton"));
    REQUIRE(searchField != nullptr);
    REQUIRE(auditionBtn != nullptr);
    REQUIRE(soundNotice != nullptr);
    REQUIRE(nameField != nullptr);
    REQUIRE(soundPicker != nullptr);
    REQUIRE(percussionLabel != nullptr);
    REQUIRE(viewSelector != nullptr);
    REQUIRE(iconPicker != nullptr);
    REQUIRE(colourBtn != nullptr);
    REQUIRE(tuningPicker != nullptr);
    REQUIRE(tuningError != nullptr);
    REQUIRE(acceptBtn != nullptr);

    // Accessible controls in configuration mode.
    {
        AccessibleControls controls;
        controls.walk(window.contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    // Without a loaded SoundFont, the missing/fallback sound notice is explained without blocking
    // Add.
    CHECK(soundNotice->isVisible());
    CHECK(acceptBtn->isEnabled());

    // 2. Audition plays audio without changing song or playback position, and stops on new
    // selection or dialog close.
    REQUIRE(QMetaObject::invokeMethod(auditionBtn, "clicked"));
    REQUIRE(settle([&] {
        return rawDevice != nullptr && rawDevice->hasSource() && audio.instrumentAuditioning();
    }));
    const float peak = rawDevice->renderBlocks(0.15);
    CHECK(peak > 0.0f);
    CHECK(rawDevice->activeBlocks() > 0);
    CHECK(song.score.tracks() == tracksBefore);
    CHECK(song.score.modified() == modifiedBefore);
    CHECK(audio.position() == initialPosition);
    CHECK_FALSE(audio.playingSong());

    // Selecting a new preset stops the previous preview and switches defaults.
    searchField->setProperty("text", QStringLiteral("6-string bass"));
    REQUIRE(settle([&] {
        return dialog->property("selectedPresetId").toString() == QStringLiteral("six-string-bass");
    }));
    CHECK_FALSE(audio.instrumentAuditioning());
    CHECK(dialog->property("draftTuningFamily").toString() == QStringLiteral("bass"));
    CHECK(dialog->property("draftStringCount").toInt() == 6);
    // 6-string bass compatible tunings put bass-6 first, not 6-string guitar tunings.
    const QVariantList bass6Choices = tuningPicker->property("choices").toList();
    REQUIRE_FALSE(bass6Choices.isEmpty());
    CHECK(bass6Choices.front().toMap().value(QStringLiteral("id")).toString() ==
          QStringLiteral("bass-6"));

    // Start audition again and close the dialog: preview stops immediately.
    REQUIRE(QMetaObject::invokeMethod(auditionBtn, "clicked"));
    REQUIRE(settle([&] { return audio.instrumentAuditioning(); }));
    REQUIRE(QMetaObject::invokeMethod(dialog, "reject"));
    REQUIRE(waitForDialogClose(dialog));
    CHECK_FALSE(audio.instrumentAuditioning());
    CHECK(song.score.tracks().size() == 1);
    CHECK(audio.position() == initialPosition);

    // 3. Configure and add a guitar in tab & notation (custom name, sound, view, icon, colour,
    // tuning).
    REQUIRE(QMetaObject::invokeMethod(host.get(), "openDialog"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    searchField->setProperty("text", QStringLiteral("electric guitar"));
    REQUIRE(settle([&] {
        return dialog->property("selectedPresetId").toString() == QStringLiteral("electric-guitar");
    }));
    CHECK(dialog->property("draftView").toInt() == static_cast<int>(ScoreDocument::View::Both));
    CHECK(dialog->property("draftTuningPreset").toString() == QStringLiteral("guitar"));

    // Invalid custom tuning shows an error without corrupting the valid tuning.
    REQUIRE(
        QMetaObject::invokeMethod(dialog, "chooseTuning", Q_ARG(QString, QStringLiteral("E2 A2"))));
    CHECK(tuningError->isVisible());
    CHECK(dialog->property("draftTuningPreset").toString() == QStringLiteral("guitar"));
    // It scrolls into view, whatever the column of details showed.
    const QQuickItem* column = tuningError->parentItem();
    while (column != nullptr && !column->inherits("QQuickFlickable")) {
        column = column->parentItem();
    }
    REQUIRE(column != nullptr);
    CHECK(column->property("contentHeight").toDouble() > column->height());
    CHECK(settle([&] {
        const double top = tuningError->mapToItem(column, QPointF(0, 0)).y();
        return top >= 0.0 && top + tuningError->height() <= column->height() + 0.5;
    }));

    // Valid compatible tuning clears the error.
    REQUIRE(QMetaObject::invokeMethod(dialog, "chooseTuning",
                                      Q_ARG(QString, QStringLiteral("guitar-drop-d"))));
    CHECK_FALSE(tuningError->isVisible());
    CHECK(dialog->property("draftTuningPreset").toString() == QStringLiteral("guitar-drop-d"));
    CHECK(dialog->property("draftTuningNotes").toString() == QStringLiteral("D2 A2 D3 G3 B3 E4"));

    dialog->setProperty("draftName", QStringLiteral("Lead Guitar"));
    dialog->setProperty("draftProgram", 29); // Overdriven Guitar
    dialog->setProperty("draftView", static_cast<int>(ScoreDocument::View::Both));
    dialog->setProperty("draftIcon", QStringLiteral("distortion-guitar"));
    dialog->setProperty("draftColour", QColor(QStringLiteral("#ff5500")));

    REQUIRE(QMetaObject::invokeMethod(acceptBtn, "clicked"));
    REQUIRE(waitForDialogClose(dialog));
    REQUIRE(song.score.tracks().size() == 2);
    CHECK(song.score.trackView(1) == ScoreDocument::View::Both);
    {
        const QVariantMap t1 = song.score.tracks()[1].toMap();
        CHECK(t1.value(QStringLiteral("name")).toString() == QStringLiteral("Lead Guitar"));
        CHECK(t1.value(QStringLiteral("program")).toInt() == 29);
        CHECK(t1.value(QStringLiteral("icon")).toString() == QStringLiteral("distortion-guitar"));
        CHECK(t1.value(QStringLiteral("tuningPreset")).toString() ==
              QStringLiteral("guitar-drop-d"));
        CHECK(song.score.trackColours()[1] == QColor(QStringLiteral("#ff5500")));
    }

    // 4. Add a bass (tablature-only view, drop-D bass tuning, custom colour & name).
    REQUIRE(QMetaObject::invokeMethod(host.get(), "openDialog"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    searchField->setProperty("text", QStringLiteral("electric bass"));
    REQUIRE(settle([&] {
        return dialog->property("selectedPresetId").toString() == QStringLiteral("electric-bass");
    }));
    REQUIRE(QMetaObject::invokeMethod(dialog, "chooseTuning",
                                      Q_ARG(QString, QStringLiteral("bass-drop-d"))));
    dialog->setProperty("draftName", QStringLiteral("Drop Bass"));
    dialog->setProperty("draftView", static_cast<int>(ScoreDocument::View::Tablature));
    dialog->setProperty("draftColour", QColor(QStringLiteral("#2277aa")));
    REQUIRE(QMetaObject::invokeMethod(acceptBtn, "clicked"));
    REQUIRE(waitForDialogClose(dialog));
    REQUIRE(song.score.tracks().size() == 3);
    CHECK(song.score.trackView(2) == ScoreDocument::View::Tablature);
    CHECK(song.score.tracks()[2].toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Drop Bass"));
    CHECK(song.score.tracks()[2].toMap().value(QStringLiteral("tuningPreset")).toString() ==
          QStringLiteral("bass-drop-d"));
    CHECK(song.score.trackColours()[2] == QColor(QStringLiteral("#2277aa")));

    // 5. Add a piano (non-fretted -> standard notation only, custom icon & name).
    REQUIRE(QMetaObject::invokeMethod(host.get(), "openDialog"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    searchField->setProperty("text", QStringLiteral("piano"));
    REQUIRE(settle([&] {
        return dialog->property("selectedPresetId").toString() == QStringLiteral("piano");
    }));
    CHECK_FALSE(tuningPicker->isVisible());
    CHECK(dialog->property("draftView").toInt() == static_cast<int>(ScoreDocument::View::Standard));
    dialog->setProperty("draftName", QStringLiteral("Keys"));
    dialog->setProperty("draftIcon", QStringLiteral("electric-piano"));
    dialog->setProperty("draftColour", QColor(QStringLiteral("#aa33cc")));
    REQUIRE(QMetaObject::invokeMethod(acceptBtn, "clicked"));
    REQUIRE(waitForDialogClose(dialog));
    REQUIRE(song.score.tracks().size() == 4);
    CHECK(song.score.trackView(3) == ScoreDocument::View::Standard);
    CHECK(song.score.tracks()[3].toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Keys"));
    CHECK(song.score.tracks()[3].toMap().value(QStringLiteral("icon")).toString() ==
          QStringLiteral("electric-piano"));
    CHECK(song.score.tracks()[3].toMap().value(QStringLiteral("program")).toInt() == 0);

    // 6. Add a drum kit (percussion sound label shown, sound picker hidden).
    REQUIRE(QMetaObject::invokeMethod(host.get(), "openDialog"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    searchField->setProperty("text", QStringLiteral("drum kit"));
    REQUIRE(settle([&] {
        return dialog->property("selectedPresetId").toString() == QStringLiteral("drum-kit");
    }));
    CHECK_FALSE(soundPicker->isVisible());
    CHECK(percussionLabel->isVisible());
    dialog->setProperty("draftName", QStringLiteral("Rock Kit"));
    REQUIRE(QMetaObject::invokeMethod(acceptBtn, "clicked"));
    REQUIRE(waitForDialogClose(dialog));
    REQUIRE(song.score.tracks().size() == 5);
    CHECK(song.score.tracks()[4].toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Rock Kit"));
    CHECK(song.score.tracks()[4].toMap().value(QStringLiteral("program")).toInt() == -1);

    // 7. One undo removes each entire new track & setup; redo restores order and all settings.
    for (int expectedCount = 4; expectedCount >= 1; --expectedCount) {
        REQUIRE(song.score.canUndo());
        song.score.undo();
        CHECK(song.score.tracks().size() == expectedCount);
    }
    // Redo all 4 tracks and verify order, names, programs, icons, colours, tunings, and views.
    for (int expectedCount = 2; expectedCount <= 5; ++expectedCount) {
        REQUIRE(song.score.canRedo());
        song.score.redo();
        CHECK(song.score.tracks().size() == expectedCount);
    }
    REQUIRE(song.score.tracks().size() == 5);
    CHECK(song.score.tracks()[1].toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Lead Guitar"));
    CHECK(song.score.tracks()[1].toMap().value(QStringLiteral("program")).toInt() == 29);
    CHECK(song.score.tracks()[1].toMap().value(QStringLiteral("icon")).toString() ==
          QStringLiteral("distortion-guitar"));
    CHECK(song.score.tracks()[1].toMap().value(QStringLiteral("tuningPreset")).toString() ==
          QStringLiteral("guitar-drop-d"));
    CHECK(song.score.trackColours()[1] == QColor(QStringLiteral("#ff5500")));
    CHECK(song.score.trackView(1) == ScoreDocument::View::Both);

    CHECK(song.score.tracks()[2].toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Drop Bass"));
    CHECK(song.score.tracks()[2].toMap().value(QStringLiteral("tuningPreset")).toString() ==
          QStringLiteral("bass-drop-d"));
    CHECK(song.score.trackColours()[2] == QColor(QStringLiteral("#2277aa")));
    CHECK(song.score.trackView(2) == ScoreDocument::View::Tablature);

    CHECK(song.score.tracks()[3].toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Keys"));
    CHECK(song.score.tracks()[3].toMap().value(QStringLiteral("icon")).toString() ==
          QStringLiteral("electric-piano"));
    CHECK(song.score.trackColours()[3] == QColor(QStringLiteral("#aa33cc")));
    CHECK(song.score.trackView(3) == ScoreDocument::View::Standard);

    CHECK(song.score.tracks()[4].toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Rock Kit"));
    CHECK(song.score.tracks()[4].toMap().value(QStringLiteral("program")).toInt() == -1);

    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}
