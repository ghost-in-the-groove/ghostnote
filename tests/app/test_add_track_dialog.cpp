// SPDX-License-Identifier: AGPL-3.0-or-later
// The Add track window (IT-02, ADR-0485): opens from the main menu, the command
// bar, the command palette, the folded track list, a detached panel and the
// empty track list; searches in English and Spanish; keeps the usual ones;
// cancels without a track; adds once however often it is asked; sets up what
// the instrument has, shows it and plays it; adds one track after another.
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/output_device.hpp>

#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "instrument_choices.hpp"
#include "panel_layout.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "track_draft.hpp"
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
#include <QSize>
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
#include <utility>
#include <vector>

// What Qt's own tests type with (QTest::keyClick), exported by Qt GUI.
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text,
                                    bool autorepeat, ushort count);

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

using ghostnote::app::AccessibleControls;
using ghostnote::app::InstrumentChoices;
using ghostnote::app::PanelLayout;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TrackDraft;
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
bool settle(Done done, int timeoutMs = 15000) {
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

/// As the platform tells it: shortcuts see it before the item with the focus.
void pressShortcut(QQuickWindow* window, Qt::Key key, Qt::KeyboardModifiers mods) {
    qt_handleKeyEvent(window, QEvent::KeyPress, key, mods, {}, false, 1);
    qt_handleKeyEvent(window, QEvent::KeyRelease, key, mods, {}, false, 1);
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

/// The window on a song of its own, as Main.qml makes it.
struct AddTrackWindow {
    explicit AddTrackWindow(AudioController* audio = nullptr, QSize size = {980, 740}) {
        REQUIRE(dir.isValid());
        window.resize(size);
        window.show();
        component.setData(R"(
            import QtQuick
            import Ghostnote.App
            Item {
                id: host
                required property ScoreDocument document
                property AudioController playback: null
                required property string settingsFile
                property int addedCount: 0
                property int lastAddedTrack: -1
                property alias dialog: dlg
                anchors.fill: parent
                AddTrackDialog {
                    id: dlg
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
            }
        )",
                          QUrl());
        host = make(audio);
        dialog = host->property("dialog").value<QObject*>();
        REQUIRE(dialog != nullptr);
        draft = dialog->property("track").value<TrackDraft*>();
        choices = dialog->property("instrumentChoices").value<InstrumentChoices*>();
        REQUIRE(draft != nullptr);
        REQUIRE(choices != nullptr);
    }

    std::unique_ptr<QObject> make(AudioController* audio = nullptr) {
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        std::unique_ptr<QObject> made(component.createWithInitialProperties({
            {QStringLiteral("document"), QVariant::fromValue(&song.score)},
            {QStringLiteral("playback"), QVariant::fromValue(audio)},
            {QStringLiteral("settingsFile"), dir.filePath(QStringLiteral("instruments.ini"))},
        }));
        auto* item = qobject_cast<QQuickItem*>(made.get());
        REQUIRE(item != nullptr);
        item->setParentItem(window.contentItem());
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return made;
    }

    void open() {
        REQUIRE(QMetaObject::invokeMethod(dialog, "open"));
        REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    }

    QQuickItem* find(const char* name) {
        return visualChild(window.contentItem(), QString::fromLatin1(name));
    }
    /// The item called `name`, once there is one shown.
    QQuickItem* shown(const char* name) {
        QQuickItem* item = nullptr;
        INFO(name);
        REQUIRE(settle([&] {
            item = find(name);
            return item != nullptr && item->isVisible();
        }));
        return item;
    }
    void click(const char* name) {
        REQUIRE(QMetaObject::invokeMethod(shown(name), "clicked"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    void type(const QString& text) {
        shown("addTrackSearch")->setProperty("text", text);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QString chosen() const { return dialog->property("selectedPresetId").toString(); }
    QVariant told(int track, const char* key) const {
        return song.score.tracks().at(track).toMap().value(QString::fromLatin1(key));
    }

    /// Every control has a name and the Tab key reaches it.
    void checkControls() {
        AccessibleControls controls;
        controls.walk(window.contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    QTemporaryDir dir;
    SongToEdit song{"new"};
    QQmlEngine engine;
    QQuickWindow window;
    QQmlComponent component{&engine};
    std::unique_ptr<QObject> host;
    QObject* dialog = nullptr;
    TrackDraft* draft = nullptr;
    InstrumentChoices* choices = nullptr;
};

void checkNoWarnings() {
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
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

    auto* searchField = visualChild(window->contentItem(), QStringLiteral("addTrackSearch"));
    REQUIRE(searchField != nullptr);
    CHECK(settle([&] { return searchField->hasActiveFocus(); }));

    auto* cancelBtn = visualChild(window->contentItem(), QStringLiteral("addTrackCancel"));
    REQUIRE(cancelBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(cancelBtn, "clicked"));
    REQUIRE(waitForDialogClose(dialog));
    CHECK(score->tracks().size() == 1);

    // So does its button on the command bar.
    auto* tool = visualChild(window->contentItem(), QStringLiteral("addTrackTool"));
    REQUIRE(tool != nullptr);
    CHECK(tool->isVisible());
    REQUIRE(QMetaObject::invokeMethod(tool, "clicked"));
    REQUIRE(waitForDialogOpen(window, dialog));
    REQUIRE(QMetaObject::invokeMethod(dialog, "reject"));
    REQUIRE(waitForDialogClose(dialog));

    // 2. Command palette search finds Add track and opens the dialog.
    auto* palette = window->findChild<QObject*>(QStringLiteral("commandPalette"));
    REQUIRE(palette != nullptr);
    REQUIRE(
        QMetaObject::invokeMethod(palette, "show", Q_ARG(QString, QStringLiteral("add track"))));
    REQUIRE(settle([&] {
        return palette->property("opened").toBool() &&
               palette->property("chosenId").toString() ==
                   QStringLiteral("menu:Track/addTrackItem");
    }));
    REQUIRE(QMetaObject::invokeMethod(palette, "runChosen", Q_ARG(bool, false)));
    REQUIRE(waitForDialogOpen(window, dialog));
    sendKey(window, Qt::Key_Escape);
    REQUIRE(waitForDialogClose(dialog));
    CHECK(score->tracks().size() == 1);

    // 3. Folded track list: Tracks panel open, folded to icons only, + button opens Add track.
    panels->show(QStringLiteral("tracks"));
    QQuickItem* tracksPane = nullptr;
    QQuickItem* splitter = nullptr;
    QQuickItem* lowerAddBtn = nullptr;
    REQUIRE(settle([&] {
        tracksPane = visualChild(window->contentItem(), QStringLiteral("tracksPane"));
        splitter = visualChild(window->contentItem(), QStringLiteral("trackSplitter"));
        lowerAddBtn = visualChild(window->contentItem(), QStringLiteral("lowerAddTrackButton"));
        return tracksPane != nullptr && tracksPane->isVisible() && splitter != nullptr &&
               lowerAddBtn != nullptr && lowerAddBtn->isVisible();
    }));
    if (splitter->isVisible()) {
        REQUIRE(QMetaObject::invokeMethod(tracksPane, "resizeSide", Q_ARG(double, 0.0)));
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
    QObject* removeItem = nullptr;
    REQUIRE(settle([&] {
        trackPanel = visualChild(window->contentItem(), QStringLiteral("trackPanel"));
        return trackPanel != nullptr;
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
    // The last track cannot be removed; its menu says why (ADR-0495).
    auto* menuButton = visualChild(window->contentItem(), QStringLiteral("trackMenuButton"));
    REQUIRE(menuButton != nullptr);
    REQUIRE(QMetaObject::invokeMethod(menuButton, "clicked"));
    QObject* menu = window->findChild<QObject*>(QStringLiteral("trackPaneMenu"));
    REQUIRE(menu != nullptr);
    REQUIRE(QMetaObject::invokeMethod(menu, "close"));
    removeItem = menu->findChild<QObject*>(QStringLiteral("trackRowRemove"));
    REQUIRE(removeItem != nullptr);
    CHECK_FALSE(removeItem->property("enabled").toBool());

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
    REQUIRE(settle([&] { return removeItem->property("enabled").toBool() && !score->busy(); }));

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

TEST_CASE("Add track dialog: finds by any name, keeps the usual ones and adds once",
          "[app][instrument]") {
    const WarningScope warnings;
    AddTrackWindow add;
    add.open();
    REQUIRE(settle([&] { return add.shown("addTrackSearch")->hasActiveFocus(); }));
    // Something is chosen from the start.
    CHECK(add.chosen() == QStringLiteral("electric-guitar"));
    add.checkControls();

    // By an alias, in Spanish with accents or without, or by a tuning.
    for (const auto& [text, preset] : {
             std::pair{"nylon", "classical-guitar"},
             std::pair{"bateria", "drum-kit"},
             std::pair{"batería", "drum-kit"},
             std::pair{"española", "classical-guitar"},
             std::pair{"rhodes", "electric-piano"},
             std::pair{"drop d", "electric-guitar"},
         }) {
        INFO(text);
        add.type(QString::fromUtf8(text));
        CHECK(add.chosen() == QString::fromLatin1(preset));
    }
    CHECK(add.draft->tuning() == QStringLiteral("D2 A2 D3 G3 B3 E4"));
    add.checkControls();

    // Nothing found: nothing to add.
    add.type(QStringLiteral("kazoo-orchestra"));
    add.shown("addTrackNothing");
    CHECK_FALSE(add.shown("addTrackAccept")->isEnabled());
    CHECK_FALSE(add.shown("addTrackAddMore")->isEnabled());
    sendKey(&add.window, Qt::Key_Return);
    CHECK(add.dialog->property("opened").toBool());
    CHECK(add.song.score.tracks().size() == 1);
    add.checkControls();

    // Escape empties the search first; then it would close.
    sendKey(&add.window, Qt::Key_Escape);
    CHECK(add.shown("addTrackSearch")->property("text").toString().isEmpty());
    CHECK(add.dialog->property("opened").toBool());
    CHECK(add.shown("addTrackAccept")->isEnabled());

    // The star keeps one among the usual ones, across windows.
    add.type(QStringLiteral("marimba"));
    REQUIRE(add.chosen() == QStringLiteral("marimba"));
    add.click("addTrackStar-marimba");
    CHECK(add.choices->isFavourite(QStringLiteral("marimba")));
    add.click("addTrackSearchClear");
    CHECK(add.chosen() == QStringLiteral("marimba"));

    // The arrows go over the cards without leaving the search; Enter adds.
    add.type(QStringLiteral("bajo"));
    const QString first = add.chosen();
    sendKey(&add.window, Qt::Key_Down);
    const QString below = add.chosen();
    CHECK(below != first);
    CHECK(add.shown("addTrackSearch")->hasActiveFocus());
    sendKey(&add.window, Qt::Key_Return);
    REQUIRE(waitForDialogClose(add.dialog));
    REQUIRE(add.song.score.tracks().size() == 2);
    CHECK(add.host->property("lastAddedTrack").toInt() == 1);
    CHECK(add.choices->recentIds().front() == below);

    // A double click adds one, whatever comes while the window fades out.
    add.open();
    add.type(QStringLiteral("rhodes"));
    sendDoubleClick(add.shown("addTrackCard-electric-piano"));
    sendKey(&add.window, Qt::Key_Return);
    REQUIRE(waitForDialogClose(add.dialog));
    REQUIRE(add.song.score.tracks().size() == 3);
    CHECK(add.host->property("addedCount").toInt() == 2);
    CHECK(add.choices->recentIds().front() == QStringLiteral("electric-piano"));

    const auto again = add.make();
    const auto* kept = again->property("dialog")
                           .value<QObject*>()
                           ->property("instrumentChoices")
                           .value<InstrumentChoices*>();
    REQUIRE(kept != nullptr);
    CHECK(kept->isFavourite(QStringLiteral("marimba")));
    CHECK(kept->recentIds().front() == QStringLiteral("electric-piano"));
    checkNoWarnings();
}

TEST_CASE("Add track dialog: every family, in windows large and small", "[app][instrument]") {
    const WarningScope warnings;
    for (const QSize size : {QSize(1400, 900), QSize(1100, 620), QSize(760, 480)}) {
        INFO(size.width() << " x " << size.height());
        AddTrackWindow add(nullptr, size);
        add.open();
        for (const QVariant& family : InstrumentChoices::families()) {
            const QString id = family.toMap().value(QStringLiteral("id")).toString();
            INFO(id.toStdString());
            add.click(("addTrackFamily-" + id).toLatin1().constData());
            const QVariantList entries = add.choices->entries(id);
            REQUIRE_FALSE(entries.isEmpty());
            CHECK(add.chosen() == entries.front().toMap().value(QStringLiteral("id")).toString());
            CHECK(add.draft->isReady());
            // All of it is inside the window.
            const auto* accept = add.shown("addTrackAccept");
            const QPointF corner = accept->mapToScene(QPointF(accept->width(), accept->height()));
            CHECK(corner.x() <= size.width());
            CHECK(corner.y() <= size.height());
            CHECK(corner.y() <
                  add.dialog->property("y").toReal() + add.dialog->property("height").toReal());
            const auto* sample = add.shown("addTrackSample");
            CHECK(sample->mapToScene(QPointF(0, sample->height())).y() <=
                  accept->mapToScene(QPointF()).y());
            add.checkControls();
        }
    }
    checkNoWarnings();
}

TEST_CASE("Add track dialog: one track after another, and back", "[app][instrument]") {
    const WarningScope warnings;
    AddTrackWindow add;
    add.open();
    CHECK(add.shown("addTrackCancel")->property("text").toString() == QStringLiteral("Cancel"));
    add.type(QStringLiteral("violin"));
    add.click("addTrackAddMore");
    CHECK(add.dialog->property("opened").toBool());
    CHECK(add.shown("addTrackCancel")->property("text").toString() == QStringLiteral("Done"));
    REQUIRE(add.song.score.tracks().size() == 2);
    // The next of the same instrument has a name and a colour of its own.
    CHECK(add.draft->name() == add.told(1, "name").toString() + QStringLiteral(" 2"));
    CHECK(add.draft->colour() != add.song.score.trackColours().at(1));
    add.type(QStringLiteral("cello"));
    pressShortcut(&add.window, Qt::Key_Return, Qt::ControlModifier);
    REQUIRE(settle([&] { return add.song.score.tracks().size() == 3; }));
    add.checkControls();

    // Those just added go with a click; the others stay.
    CHECK_FALSE(add.shown("addTrackAdded-0")->isEnabled());
    add.click("addTrackAdded-1");
    REQUIRE(add.song.score.tracks().size() == 2);
    CHECK(add.told(1, "name").toString() == QStringLiteral("Cello"));
    CHECK(add.dialog->property("addedHere").toInt() == 1);
    add.click("addTrackCancel");
    REQUIRE(waitForDialogClose(add.dialog));
    CHECK(add.song.score.tracks().size() == 2);
    checkNoWarnings();
}

TEST_CASE("Add track: Ctrl+Enter takes the capo being typed", "[app][instrument]") {
    const WarningScope warnings;
    AddTrackWindow add;
    add.open();
    auto* capo = add.shown("addTrackCapo")->property("contentItem").value<QQuickItem*>();
    REQUIRE(capo != nullptr);
    capo->forceActiveFocus(Qt::MouseFocusReason);
    REQUIRE(settle([&] { return capo->hasActiveFocus(); }));
    capo->setProperty("text", QStringLiteral("3"));
    REQUIRE(add.draft->capo() == 0);
    pressShortcut(&add.window, Qt::Key_Return, Qt::ControlModifier);
    REQUIRE(settle([&] { return add.song.score.tracks().size() == 2; }));
    CHECK(add.song.score.editedSong()->track(1).staff(0).capo() == 3);
    // The next one begins without.
    CHECK(add.draft->capo() == 0);
    CHECK(add.shown("addTrackSearch")->hasActiveFocus());
    checkNoWarnings();
}

TEST_CASE("Add track dialog: is heard and set up, and adds in one undo step", "[app][instrument]") {
    const WarningScope warnings;
    FakeAuditionDevice* device = nullptr;
    AudioController audio([&device] {
        auto made = std::make_unique<FakeAuditionDevice>();
        device = made.get();
        return made;
    });
    AddTrackWindow add(&audio);
    auto& score = add.song.score;
    score.typeDigit(5);
    REQUIRE(settle([&] { return !score.busy() && score.sequence() != nullptr; }));
    audio.setDocument(&score);
    audio.seek(0.75);
    const QVariantList before = score.tracks();
    const QString undo = score.undoName();

    // Without a SoundFont it says what plays, and offers to load one.
    add.open();
    CHECK(add.shown("addTrackSoundNotice")
              ->property("text")
              .toString()
              .contains(QStringLiteral("synthesizer")));
    CHECK(add.shown("addTrackLoadSoundFont")->isVisible());
    add.checkControls();

    // Hearing it leaves the song and its position alone.
    add.click("addTrackPlay");
    CHECK(audio.instrumentAuditioning());
    REQUIRE(settle([&] {
        return device != nullptr && device->hasSource() && device->renderBlocks(0.1) > 0.0f;
    }));
    CHECK(score.tracks() == before);
    CHECK(score.undoName() == undo);
    CHECK(audio.position() == 0.75);
    CHECK_FALSE(audio.playingSong());
    // Another instrument stops it, and so does closing.
    add.type(QStringLiteral("6-string bass"));
    REQUIRE(add.chosen() == QStringLiteral("six-string-bass"));
    CHECK_FALSE(audio.instrumentAuditioning());
    CHECK(add.draft->strings() == 6);
    add.click("addTrackPlay");
    CHECK(audio.instrumentAuditioning());
    add.click("addTrackCancel");
    REQUIRE(waitForDialogClose(add.dialog));
    CHECK_FALSE(audio.instrumentAuditioning());
    CHECK(score.tracks().size() == 1);

    // A guitar with everything changed.
    add.open();
    add.type(QStringLiteral("electric guitar"));
    REQUIRE(add.chosen() == QStringLiteral("electric-guitar"));
    add.click("addTrackTuningPick");
    auto* own = add.shown("addTrackOwnTuning");
    own->setProperty("text", QStringLiteral("E2 A2"));
    add.click("addTrackUseTuning");
    CHECK_FALSE(add.shown("addTrackTuningProblem")->property("text").toString().isEmpty());
    CHECK(add.draft->tuning() == QStringLiteral("E2 A2 D3 G3 B3 E4"));
    add.checkControls();
    add.click("addTrackTuning-guitar-drop-d");
    CHECK(add.draft->tuning() == QStringLiteral("D2 A2 D3 G3 B3 E4"));
    // A string is turned beside the staff.
    CHECK(add.shown("addTrackString-6")->property("note").toString() == QStringLiteral("D2"));
    add.shown("addTrackString-6")->forceActiveFocus();
    sendKey(&add.window, Qt::Key_Down);
    CHECK(add.draft->tuning().startsWith(QStringLiteral("C#2 A2")));
    sendKey(&add.window, Qt::Key_Up);
    CHECK(add.draft->tuning() == QStringLiteral("D2 A2 D3 G3 B3 E4"));

    add.click("addTrackLookButton");
    add.checkControls();
    add.click("addTrackColour-4");
    add.click("addTrackDrawing-guitar_body_sg");
    const QColor colour = add.draft->colour();
    add.shown("addTrackName")->setProperty("text", QStringLiteral("Lead Guitar"));
    REQUIRE(QMetaObject::invokeMethod(add.shown("addTrackName"), "textEdited"));
    add.shown("addTrackShortName")->setProperty("text", QStringLiteral("Lead"));
    REQUIRE(QMetaObject::invokeMethod(add.shown("addTrackShortName"), "textEdited"));
    add.click("addTrackSoundPick");
    add.checkControls();
    add.draft->setProgram(29);
    add.draft->setCapo(2);
    add.click("addTrackAccept");
    REQUIRE(waitForDialogClose(add.dialog));
    REQUIRE(score.tracks().size() == 2);
    const auto check = [&] {
        CHECK(score.trackView(1) == ScoreDocument::View::Both);
        CHECK(add.told(1, "name").toString() == QStringLiteral("Lead Guitar"));
        CHECK(add.told(1, "program").toInt() == 29);
        CHECK(add.told(1, "icon").toString() == QStringLiteral("guitar_body_sg"));
        CHECK(add.told(1, "tuningPreset").toString() == QStringLiteral("guitar-drop-d"));
        CHECK(score.trackColours().at(1) == colour);
        CHECK(score.editedSong()->track(1).shortName() == "Lead");
        CHECK(score.editedSong()->track(1).staff(0).capo() == 2);
    };
    check();

    // A drum kit has no sound, tuning or notation to choose.
    add.open();
    add.type(QStringLiteral("drum kit"));
    REQUIRE(add.chosen() == QStringLiteral("drum-kit"));
    add.shown("addTrackDrumSound");
    CHECK_FALSE(add.find("addTrackSoundPick")->isVisible());
    CHECK_FALSE(add.find("addTrackTuningPick")->isVisible());
    CHECK_FALSE(add.find("addTrackView")->isVisible());
    add.click("addTrackAccept");
    REQUIRE(waitForDialogClose(add.dialog));
    REQUIRE(score.tracks().size() == 3);
    CHECK(add.told(2, "program").toInt() == -1);

    score.undo();
    CHECK(score.tracks().size() == 2);
    score.undo();
    CHECK(score.tracks().size() == 1);
    score.redo();
    REQUIRE(score.tracks().size() == 2);
    check();
    checkNoWarnings();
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
