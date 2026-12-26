// SPDX-License-Identifier: AGPL-3.0-or-later
// UX-07 tests: TrackMeterFader applied on both panels of tracks (TracksPane and
// SightPane) with cross-surface sync, non-writing live meter fill, drag preview
// and single-undo commit (including with mix automation), keyboard steps,
// single-click exact % entry (Return commits / Escape restores), double-click
// reset to documented default (0.8 / 80 %), peak-clear click, MixerStyle stereo
// L/R and luminous-dot modes, zero extra work on muted/hidden tracks, and
// 16-track active cost.
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "effect_chain_editor.hpp"
#include "meter_bars_item.hpp"
#include "meter_hub.hpp"
#include "score_document.hpp"
#include <QAccessible>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// What Qt's own tests type with (QTest::keyClick), exported by Qt GUI.
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text,
                                    bool autorepeat, ushort count);
Q_GUI_EXPORT bool qt_sendShortcutOverrideEvent(QObject* o, ulong timestamp, int k,
                                               Qt::KeyboardModifiers mods, const QString& text,
                                               bool autorep, ushort count);

namespace {

using Catch::Approx;
using ghostnote::app::AccessibleControls;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::MeterHub;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TrackPeakItem;
using ghostnote::core::TrackMix;
using P = ghostnote::core::UtilityParameter;

template <typename Done>
bool settle(Done done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents();
    }
    return done();
}

QQuickItem* findItem(QQuickItem* root, const QString& name) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == name) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findItem(child, name)) {
            return found;
        }
    }
    return nullptr;
}

QList<QQuickItem*> findItems(QQuickItem* root, const QString& name) {
    QList<QQuickItem*> matches;
    if (root == nullptr) {
        return matches;
    }
    if (root->objectName() == name) {
        matches.append(root);
    }
    for (QQuickItem* child : root->childItems()) {
        matches.append(findItems(child, name));
    }
    return matches;
}

class StillDevice final : public ghostnote::audio::OutputDevice {
public:
    void play(double seconds) {
        if (source_ == nullptr) {
            return;
        }
        auto frames = static_cast<std::size_t>(std::lround(seconds * 48000.0));
        std::array<float, 256> left{};
        std::array<float, 256> right{};
        while (frames > 0) {
            const std::size_t n = std::min(frames, left.size());
            source_->render(std::span(left).first(n), std::span(right).first(n));
            frames -= n;
        }
    }
    std::atomic<double> rate{48000.0};

    std::expected<void, std::string>
    open(const ghostnote::audio::OutputDeviceChoice& /*device*/) override {
        open_ = true;
        return {};
    }
    std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override { return "Still"; }
    [[nodiscard]] double sampleRate() const override { return open_ ? rate.load() : 0.0; }
    void setSource(ghostnote::audio::AudioSource* source) override { source_ = source; }
    void playTone(double /*frequencyHz*/, double /*seconds*/) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}

private:
    bool open_ = false;
    ghostnote::audio::AudioSource* source_ = nullptr;
};

struct SurfaceRig {
    std::unique_ptr<StillDevice> made = std::make_unique<StillDevice>();
    StillDevice& device = *made;
    ScoreDocument score;
    AudioController audio;
    MeterHub hub;
    EffectChainEditor chain;

    QQmlEngine engine;
    QList<QQmlError> qmlWarnings;
    QQuickWindow window;
    std::unique_ptr<QObject> settings;
    std::unique_ptr<QObject> tracksObj;
    std::unique_ptr<QObject> songObj;
    std::unique_ptr<QObject> sightObj;
    QQuickItem* tracksPane = nullptr;
    QQuickItem* songPane = nullptr;
    QQuickItem* sightPane = nullptr;

    SurfaceRig() : audio([this] { return std::move(made); }) {
        QObject::connect(
            &engine, &QQmlEngine::warnings, &engine,
            [this](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });
        score.newSong(QStringLiteral("electric-guitar"));
        audio.setDocument(&score);
        hub.setTransport(&audio);
        chain.setDocument(&score);
    }

    bool setupSurfaces(int extraTracks = 1) {
        if (!settle([this] { return !score.busy() && score.sequence() != nullptr; })) {
            return false;
        }
        const auto before = score.sequence();
        score.typeDigit(5);
        if (!settle([this, &before] {
                return !score.busy() && score.sequence() != nullptr && score.sequence() != before &&
                       !score.sequence()->trackEvents(0).empty();
            })) {
            return false;
        }
        for (int i = 0; i < extraTracks; ++i) {
            score.addTrack(QStringLiteral("acoustic-guitar"));
            if (!settle([this] { return !score.busy(); })) {
                return false;
            }
        }
        score.focusTrack(0);
        if (!settle([this] { return !score.busy(); })) {
            return false;
        }
        if (!chain.add(QStringLiteral("utility"))) {
            return false;
        }
        if (!settle([this] { return !score.busy(); })) {
            return false;
        }
        chain.setOpenId(chain.currentId());
        if (chain.open() != 0) {
            return false;
        }

        QQmlComponent settingsComp(&engine);
        settingsComp.setData("import QtQuick\n"
                             "QtObject {\n"
                             "  property bool timeline: true\n"
                             "  property int side: 440\n"
                             "  property int rowHeight: 44\n"
                             "}\n",
                             QUrl());
        if (!settingsComp.isReady()) {
            return false;
        }
        settings.reset(settingsComp.create());
        if (!settings) {
            return false;
        }

        window.resize(1320, 560);
        window.show();
        window.requestActivate();
        if (!settle([this] { return window.isExposed() || window.isVisible(); })) {
            return false;
        }

        QQmlComponent tracksComp(&engine);
        tracksComp.loadFromModule("Ghostnote.App", "TracksPane");
        if (!tracksComp.isReady()) {
            return false;
        }
        tracksObj.reset(tracksComp.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&score)},
             {QStringLiteral("meters"), QVariant::fromValue(&hub)},
             {QStringLiteral("settings"), QVariant::fromValue(settings.get())},
             {QStringLiteral("position"), 0.0},
             {QStringLiteral("speed"), 1.0},
             {QStringLiteral("playing"), false},
             {QStringLiteral("width"), 640.0},
             {QStringLiteral("height"), 360.0}}));
        tracksPane = qobject_cast<QQuickItem*>(tracksObj.get());
        if (tracksPane == nullptr) {
            return false;
        }
        tracksPane->setParentItem(window.contentItem());
        tracksPane->setPosition(QPointF(0.0, 0.0));

        QQmlComponent songComp(&engine);
        songComp.loadFromModule("Ghostnote.App", "SongPane");
        if (!songComp.isReady()) {
            return false;
        }
        songObj.reset(songComp.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&score)},
             {QStringLiteral("meters"), QVariant::fromValue(&hub)},
             {QStringLiteral("tab"), 1},
             {QStringLiteral("width"), 320.0},
             {QStringLiteral("height"), 520.0}}));
        songPane = qobject_cast<QQuickItem*>(songObj.get());
        if (songPane == nullptr) {
            return false;
        }
        songPane->setParentItem(window.contentItem());
        songPane->setPosition(QPointF(660.0, 0.0));

        QQmlComponent sightComp(&engine);
        sightComp.loadFromModule("Ghostnote.App", "SightPane");
        if (!sightComp.isReady()) {
            return false;
        }
        sightObj.reset(sightComp.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&score)},
             {QStringLiteral("meters"), QVariant::fromValue(&hub)},
             {QStringLiteral("width"), 296.0},
             {QStringLiteral("height"), 520.0}}));
        sightPane = qobject_cast<QQuickItem*>(sightObj.get());
        if (sightPane == nullptr) {
            return false;
        }
        sightPane->setParentItem(window.contentItem());
        sightPane->setPosition(QPointF(1000.0, 0.0));

        // The rows of the tracks come a few in each frame.
        const auto* list = findItem(tracksPane, QStringLiteral("lowerTracksList"));
        return list != nullptr &&
               settle([&] { return std::isinf(list->property("reach").toDouble()); }) &&
               findItem(tracksPane, QStringLiteral("trackVolume")) != nullptr &&
               findItem(sightPane, QStringLiteral("sightVolume")) != nullptr;
    }

    void setUtilityGainDb(double gainDb) {
        chain.commit(static_cast<int>(P::kGain), gainDb);
        settle([this] { return !score.busy(); });
    }

    bool plays() {
        audio.togglePlayback();
        if (!settle([this] { return audio.playingSong(); })) {
            return false;
        }
        tick(0.1);
        return true;
    }

    void stop() {
        audio.stopPlayback();
        settle([this] { return !audio.playingSong(); });
    }

    void tick(double seconds = 0.034) {
        device.play(seconds);
        QCoreApplication::processEvents();
        hub.tick();
    }

    [[nodiscard]] QStringList filteredWarnings() const {
        QStringList out;
        for (const QQmlError& err : qmlWarnings) {
            if (!err.toString().contains(
                    QStringLiteral("The current style does not support customization"))) {
                out << err.toString();
            }
        }
        return out;
    }
};

void mouseClick(QQuickWindow& window, const QPointF& pos) {
    QMouseEvent press(QEvent::MouseButtonPress, pos, pos, QPointF(), Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, pos, pos, QPointF(), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &press);
    QCoreApplication::sendEvent(&window, &release);
    QCoreApplication::processEvents();
}

void mouseDoubleClick(QQuickWindow& window, const QPointF& pos) {
    QMouseEvent press1(QEvent::MouseButtonPress, pos, pos, QPointF(), Qt::LeftButton,
                       Qt::LeftButton, Qt::NoModifier);
    QMouseEvent rel1(QEvent::MouseButtonRelease, pos, pos, QPointF(), Qt::LeftButton, Qt::NoButton,
                     Qt::NoModifier);
    QMouseEvent press2(QEvent::MouseButtonPress, pos, pos, QPointF(), Qt::LeftButton,
                       Qt::LeftButton, Qt::NoModifier);
    QMouseEvent dbl(QEvent::MouseButtonDblClick, pos, pos, QPointF(), Qt::LeftButton,
                    Qt::LeftButton, Qt::NoModifier);
    QMouseEvent rel2(QEvent::MouseButtonRelease, pos, pos, QPointF(), Qt::LeftButton, Qt::NoButton,
                     Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &press1);
    QCoreApplication::sendEvent(&window, &rel1);
    QCoreApplication::sendEvent(&window, &press2);
    QCoreApplication::sendEvent(&window, &dbl);
    QCoreApplication::sendEvent(&window, &rel2);
    QCoreApplication::processEvents();
}

void sendKey(QQuickWindow& window, Qt::Key key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &press);
    QCoreApplication::sendEvent(&window, &release);
    QCoreApplication::processEvents();
}

struct SignalCounter {
    int count = 0;
    QMetaObject::Connection conn;

    template <typename Obj, typename Sig>
    SignalCounter(Obj* obj, Sig sig) : conn(QObject::connect(obj, sig, obj, [this] { ++count; })) {}
    ~SignalCounter() { QObject::disconnect(conn); }
    SignalCounter(const SignalCounter&) = delete;
    SignalCounter& operator=(const SignalCounter&) = delete;
};

} // namespace

TEST_CASE("UX-07: both panels of tracks use TrackMeterFader, live fill never edits, peak clears",
          "[app][meters][ux07]") {
    SurfaceRig rig;
    REQUIRE(rig.setupSurfaces(1));

    auto* tracksVol = findItem(rig.tracksPane, QStringLiteral("trackVolume"));
    auto* sightVol = findItem(rig.sightPane, QStringLiteral("sightVolume"));
    REQUIRE(tracksVol != nullptr);
    REQUIRE(sightVol != nullptr);

    auto* tracksSlider = findItem(tracksVol, QStringLiteral("trackMeterFaderSlider"));
    auto* tracksPeak =
        qobject_cast<TrackPeakItem*>(findItem(tracksVol, QStringLiteral("trackMeterFaderPeak")));
    auto* tracksReset = findItem(tracksVol, QStringLiteral("trackMeterFaderReset"));
    auto* sightSlider = findItem(sightVol, QStringLiteral("trackMeterFaderSlider"));
    auto* sightPeak =
        qobject_cast<TrackPeakItem*>(findItem(sightVol, QStringLiteral("trackMeterFaderPeak")));
    auto* sightReset = findItem(sightVol, QStringLiteral("trackMeterFaderReset"));
    REQUIRE(tracksSlider != nullptr);
    REQUIRE(tracksPeak != nullptr);
    REQUIRE(tracksReset != nullptr);
    REQUIRE(sightSlider != nullptr);
    REQUIRE(sightPeak != nullptr);
    REQUIRE(sightReset != nullptr);

    // Clear initial note/track undo history? No, track the exact undo depth via song snapshot.
    rig.score.setTrackMix(0, 0.35, 0.0, false, false);
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    const auto savedMix = rig.score.song()->track(0).mix();
    CHECK(savedMix.volume == Approx(0.35));
    CHECK(tracksVol->property("value").toDouble() == Approx(0.35));
    CHECK(sightVol->property("value").toDouble() == Approx(0.35));

    SignalCounter previewSpy(&rig.score, &ScoreDocument::mixPreviewed);
    SignalCounter songSpy(&rig.score, &ScoreDocument::songChanged);

    // Loud clipping signal (+24 dB utility gain): live fill moves behind stationary thumb,
    // never modifies volume, never emits mixPreviewed or songChanged.
    rig.setUtilityGainDb(24.0);
    songSpy.count = 0;
    previewSpy.count = 0;
    REQUIRE(rig.plays());
    bool bothClipped = false;
    for (int i = 0; i < 20 && !bothClipped; ++i) {
        rig.tick();
        bothClipped =
            tracksVol->property("clipped").toBool() && sightVol->property("clipped").toBool();
    }
    CHECK(bothClipped);
    CHECK(tracksPeak->peak() >= 0.0);
    CHECK(sightPeak->peak() >= 0.0);
    CHECK(std::isfinite(tracksPeak->level()));
    CHECK(std::isfinite(sightPeak->level()));
    CHECK(rig.score.song()->track(0).mix() == savedMix);
    CHECK(tracksVol->property("value").toDouble() == Approx(0.35));
    CHECK(sightVol->property("value").toDouble() == Approx(0.35));
    CHECK(previewSpy.count == 0);
    CHECK(songSpy.count == 0);

    // With a clip held, the slider and the badge are both keyboard stops with a name, and the
    // slider's says the volume and the level.
    const QList<QQuickItem*> stops = ghostnote::app::tabStops(tracksVol);
    CHECK(stops.contains(tracksSlider));
    CHECK(stops.contains(tracksReset));
    const auto spokenName = [](QQuickItem* item) {
        QAccessibleInterface* spoken = QAccessible::queryAccessibleInterface(item);
        return spoken == nullptr ? QString() : spoken->text(QAccessible::Name);
    };
    CHECK(spokenName(tracksSlider).contains(QStringLiteral("35")));
    CHECK(spokenName(tracksSlider).contains(QStringLiteral("dBFS")));
    CHECK_FALSE(spokenName(tracksReset).isEmpty());

    // Clicking the peak/clip badge clears the peak hold without changing volume or firing an edit.
    mouseClick(rig.window, tracksReset->mapToScene(
                               QPointF(tracksReset->width() * 0.5, tracksReset->height() * 0.5)));
    CHECK_FALSE(tracksVol->property("clipped").toBool());
    CHECK_FALSE(std::isfinite(tracksPeak->peak()));
    CHECK(rig.score.song()->track(0).mix() == savedMix);
    CHECK(previewSpy.count == 0);
    CHECK(songSpy.count == 0);

    mouseClick(rig.window, sightReset->mapToScene(
                               QPointF(sightReset->width() * 0.5, sightReset->height() * 0.5)));
    CHECK_FALSE(sightVol->property("clipped").toBool());
    CHECK_FALSE(std::isfinite(sightPeak->peak()));
    CHECK(rig.score.song()->track(0).mix() == savedMix);
    CHECK(previewSpy.count == 0);
    CHECK(songSpy.count == 0);

    rig.stop();
    CHECK(rig.filteredWarnings().isEmpty());
}

TEST_CASE("UX-07: click entry, Return/Escape, double-click reset, keyboard steps, drag preview & "
          "single-undo with automation",
          "[app][meters][ux07]") {
    SurfaceRig rig;
    REQUIRE(rig.setupSurfaces(1));

    auto* tracksVol = findItem(rig.tracksPane, QStringLiteral("trackVolume"));
    auto* sightVol = findItem(rig.sightPane, QStringLiteral("sightVolume"));
    REQUIRE(tracksVol != nullptr);
    REQUIRE(sightVol != nullptr);
    auto* tracksSlider = findItem(tracksVol, QStringLiteral("trackMeterFaderSlider"));
    auto* sightSlider = findItem(sightVol, QStringLiteral("trackMeterFaderSlider"));
    REQUIRE(tracksSlider != nullptr);
    REQUIRE(sightSlider != nullptr);

    rig.score.setTrackMix(0, 0.35, 0.0, false, false);
    REQUIRE(settle([&] { return !rig.score.busy(); }));

    // 1. Single-click on a fader opens exact % entry; Escape restores without firing an edit.
    const QPointF tracksCenter = tracksSlider->mapToScene(
        QPointF(tracksSlider->width() * 0.5, tracksSlider->height() * 0.5));
    mouseClick(rig.window, tracksCenter);
    QQuickItem* percent = nullptr;
    REQUIRE(settle([&] {
        percent = findItem(rig.window.contentItem(), QStringLiteral("trackVolumePercent"));
        return percent != nullptr && percent->isVisible();
    }));
    auto* sample = findItem(percent, QStringLiteral("volumeLevelPreview"));
    REQUIRE(sample);
    CHECK(sample->isVisible());
    SignalCounter songEditSpy(&rig.score, &ScoreDocument::songChanged);
    percent->setProperty("text", QStringLiteral("92"));
    CHECK(sample->property("previous").toDouble() == Approx(0.35));
    CHECK(sample->property("value").toDouble() == Approx(0.92));
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.35));
    percent->setProperty("text", QString{});
    CHECK(sample->property("value").toDouble() == Approx(0.35));
    percent->setProperty("text", QStringLiteral("92"));
    sendKey(rig.window, Qt::Key_Escape);
    CHECK_FALSE(percent->isVisible());
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.35));
    CHECK(sightVol->property("value").toDouble() == Approx(0.35));
    CHECK(tracksVol->property("value").toDouble() == Approx(0.35));
    CHECK(songEditSpy.count == 0);

    // 2. Single-click entry again -> Return commits and syncs immediately to SightPane; 1 undo
    // step.
    mouseClick(rig.window, tracksCenter);
    REQUIRE(settle([&] {
        percent = findItem(rig.window.contentItem(), QStringLiteral("trackVolumePercent"));
        return percent != nullptr && percent->isVisible();
    }));
    percent->setProperty("text", QStringLiteral("45"));
    sendKey(rig.window, Qt::Key_Return);
    CHECK_FALSE(percent->isVisible());
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.45));
    CHECK(sightVol->property("value").toDouble() == Approx(0.45));
    CHECK(tracksVol->property("value").toDouble() == Approx(0.45));
    rig.score.undo();
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.35));
    rig.score.redo();
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.45));

    // 3. Double-click resets to documented default (0.8 / 80%, ADR-0020) without opening popup.
    mouseDoubleClick(rig.window, tracksCenter);
    QCoreApplication::processEvents();
    // Wait past clickTimer interval to be certain the popup never opens after double-click.
    QElapsedTimer waitPopup;
    waitPopup.start();
    while (waitPopup.elapsed() < 260) {
        QCoreApplication::processEvents();
    }
    auto* tracksPercent = findItem(rig.window.contentItem(), QStringLiteral("trackVolumePercent"));
    CHECK((tracksPercent == nullptr || !tracksPercent->isVisible()));
    CHECK(rig.score.song()->track(0).mix().volume == Approx(TrackMix::kDefaultVolume));
    CHECK(tracksVol->property("value").toDouble() == Approx(TrackMix::kDefaultVolume));
    CHECK(sightVol->property("value").toDouble() == Approx(TrackMix::kDefaultVolume));
    rig.score.undo();
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.45));

    // 4. Keyboard steps (Right, Left, Up, Down, PageUp, PageDown) commit one step at a time.
    tracksSlider->forceActiveFocus(Qt::TabFocusReason);
    QCoreApplication::processEvents();
    REQUIRE(tracksSlider->hasActiveFocus());
    sendKey(rig.window, Qt::Key_Right);
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.46));
    sendKey(rig.window, Qt::Key_Left);
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.45));
    sendKey(rig.window, Qt::Key_Up);
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.46));
    sendKey(rig.window, Qt::Key_Down);
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.45));
    sendKey(rig.window, Qt::Key_PageUp);
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.55));
    sendKey(rig.window, Qt::Key_PageDown);
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.45));

    // 5. Drag preview -> Escape restores without firing an edit.
    const QPointF dragStart = tracksSlider->mapToScene(QPointF(16.0, tracksSlider->height() * 0.5));
    const QPointF dragEnd = tracksSlider->mapToScene(
        QPointF(tracksSlider->width() - 10.0, tracksSlider->height() * 0.5));
    {
        SignalCounter previewSpy(&rig.score, &ScoreDocument::mixPreviewed);
        SignalCounter editSpy(&rig.score, &ScoreDocument::songChanged);
        QMouseEvent press(QEvent::MouseButtonPress, dragStart, dragStart, QPointF(), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&rig.window, &press);
        QMouseEvent move(QEvent::MouseMove, dragEnd, dragEnd, QPointF(), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&rig.window, &move);
        QCoreApplication::processEvents();
        CHECK(previewSpy.count >= 1);
        CHECK(editSpy.count == 0);
        CHECK(rig.score.song()->track(0).mix().volume == Approx(0.45));

        // As a key typed, the window's shortcuts first: what gives a drag up
        // is one of them.
        rig.window.requestActivate();
        REQUIRE(settle([&] { return QGuiApplication::focusWindow() == &rig.window; }));
        if (!qt_sendShortcutOverrideEvent(&rig.window, 0, Qt::Key_Escape, Qt::NoModifier, {}, false,
                                          1)) {
            qt_handleKeyEvent(&rig.window, QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier, {},
                              false, 1);
        }
        qt_handleKeyEvent(&rig.window, QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier, {},
                          false, 1);
        QCoreApplication::processEvents();
        QMouseEvent release(QEvent::MouseButtonRelease, dragEnd, dragEnd, QPointF(), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&rig.window, &release);
        QCoreApplication::processEvents();
        CHECK(editSpy.count == 0);
        CHECK(rig.score.song()->track(0).mix().volume == Approx(0.45));
        CHECK(tracksVol->property("value").toDouble() == Approx(0.45));
    }

    // 6. Drag preview across several moves commits ONE undo command on release, including with
    //    mix automation present on the track.
    rig.score.setMixPoint(0, QStringLiteral("volume"), 0, 0, 1, 0.5, false);
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    const QPointF autoStart = tracksSlider->mapToScene(QPointF(16.0, tracksSlider->height() * 0.5));
    const QPointF autoMid = tracksSlider->mapToScene(
        QPointF(tracksSlider->width() * 0.5, tracksSlider->height() * 0.5));
    const QPointF autoEnd = tracksSlider->mapToScene(
        QPointF(tracksSlider->width() - 10.0, tracksSlider->height() * 0.5));
    {
        SignalCounter previewSpy(&rig.score, &ScoreDocument::mixPreviewed);
        SignalCounter editSpy(&rig.score, &ScoreDocument::songChanged);
        QMouseEvent press(QEvent::MouseButtonPress, autoStart, autoStart, QPointF(), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&rig.window, &press);
        QMouseEvent move1(QEvent::MouseMove, autoMid, autoMid, QPointF(), Qt::NoButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&rig.window, &move1);
        QMouseEvent move2(QEvent::MouseMove, autoEnd, autoEnd, QPointF(), Qt::NoButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&rig.window, &move2);
        QCoreApplication::processEvents();
        CHECK(previewSpy.count >= 2);
        CHECK(editSpy.count == 0);

        QMouseEvent release(QEvent::MouseButtonRelease, autoEnd, autoEnd, QPointF(), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&rig.window, &release);
        QCoreApplication::processEvents();
        REQUIRE(settle([&] { return !rig.score.busy(); }));
        const double committed = rig.score.song()->track(0).mix().volume;
        CHECK(committed > 0.7);
        CHECK(editSpy.count == 1);
        CHECK(sightVol->property("value").toDouble() == Approx(committed));

        rig.score.undo();
        REQUIRE(settle([&] { return !rig.score.busy(); }));
        CHECK(rig.score.song()->track(0).mix().volume == Approx(0.45));
        CHECK(tracksVol->property("value").toDouble() == Approx(0.45));
        CHECK(sightVol->property("value").toDouble() == Approx(0.45));
    }

    CHECK(rig.filteredWarnings().isEmpty());
}

TEST_CASE(
    "UX-07: stereo L/R, luminous dots, muted/hidden silence, accessibility, and 16-track cost",
    "[app][meters][ux07]") {
    SurfaceRig rig;
    REQUIRE(rig.setupSurfaces(1));

    auto* tracksVol = findItem(rig.tracksPane, QStringLiteral("trackVolume"));
    auto* sightVol = findItem(rig.sightPane, QStringLiteral("sightVolume"));
    auto* tracksPeak =
        qobject_cast<TrackPeakItem*>(findItem(tracksVol, QStringLiteral("trackMeterFaderPeak")));
    auto* sightPeak =
        qobject_cast<TrackPeakItem*>(findItem(sightVol, QStringLiteral("trackMeterFaderPeak")));
    REQUIRE(tracksPeak != nullptr);
    REQUIRE(sightPeak != nullptr);

    // 1. AccessibleControls walk passes on both surfaces with zero problems.
    AccessibleControls accessible;
    accessible.walk(rig.tracksPane);
    accessible.walk(rig.songPane);
    accessible.walk(rig.sightPane);
    INFO(accessible.problems().join(QStringLiteral(" | ")).toStdString());
    CHECK(accessible.problems().isEmpty());

    // 2. MixerStyle stereo L/R and luminous-dot modes propagate to both surfaces.
    QQmlComponent mixerComp(&rig.engine);
    mixerComp.loadFromModule("Ghostnote.App", "MixerDialog");
    REQUIRE(mixerComp.isReady());
    std::unique_ptr<QObject> mixer(mixerComp.create());
    REQUIRE(mixer != nullptr);

    QMetaObject::invokeMethod(mixer.get(), "selectStyles", Q_ARG(int, 0), Q_ARG(int, 1),
                              Q_ARG(bool, true));
    QCoreApplication::processEvents();
    CHECK(tracksVol->property("stereo").toBool());
    CHECK(sightVol->property("stereo").toBool());
    CHECK(tracksPeak->property("stereo").toBool());
    CHECK(sightPeak->property("stereo").toBool());
    CHECK(tracksPeak->property("dots").toBool());
    CHECK(sightPeak->property("dots").toBool());
    CHECK(tracksPeak->opacity() == Approx(0.0));
    CHECK(sightPeak->opacity() == Approx(0.0));

    rig.setUtilityGainDb(0.0);
    REQUIRE(rig.plays());
    for (int i = 0; i < 8; ++i) {
        rig.tick();
    }
    CHECK(std::isfinite(tracksPeak->leftLevel()));
    CHECK(std::isfinite(tracksPeak->rightLevel()));
    CHECK(std::isfinite(sightPeak->leftLevel()));
    CHECK(std::isfinite(sightPeak->rightLevel()));

    // 3. Muted track does no extra drawing / zero hub asks for that track.
    const int askedBeforeMute = rig.hub.asked();
    CHECK(askedBeforeMute >= 2); // track:0 + master
    rig.score.setTrackMix(0, 0.8, 0.0, true, false);
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    QCoreApplication::processEvents();
    CHECK_FALSE(tracksPeak->asking());
    CHECK_FALSE(sightPeak->asking());
    CHECK_FALSE(tracksPeak->live());
    CHECK_FALSE(sightPeak->live());
    CHECK(rig.hub.asked() < askedBeforeMute);

    // Tick while muted: track 0 meter stays idle and un-asked.
    for (int i = 0; i < 5; ++i) {
        rig.tick();
    }
    CHECK_FALSE(tracksPeak->asking());
    CHECK_FALSE(sightPeak->asking());

    // Unmute track 0 -> asks resume.
    rig.score.setTrackMix(0, 0.8, 0.0, false, false);
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    QCoreApplication::processEvents();
    CHECK(tracksPeak->asking());
    CHECK(sightPeak->asking());

    // 4. Hidden tracks (hidden panel / TracksPane as a strip / off-screen rows) ask nothing.
    rig.sightPane->setVisible(false);
    QCoreApplication::processEvents();
    CHECK_FALSE(sightPeak->asking());

    rig.settings->setProperty("side", 56);
    QCoreApplication::processEvents();
    REQUIRE(rig.tracksPane->property("folded").toBool());
    CHECK_FALSE(tracksPeak->asking());
    rig.settings->setProperty("side", 440);
    QCoreApplication::processEvents();
    CHECK(tracksPeak->asking());

    QMetaObject::invokeMethod(mixer.get(), "resetStyles");
    rig.stop();

    // 5. 16-track active comparison (TracksPane with 16 tracks, 4 visible rows vs 16 visible rows).
    for (int i = 0; i < 14; ++i) {
        rig.score.addTrack(QStringLiteral("electric-guitar"));
        REQUIRE(settle([&] { return !rig.score.busy(); }));
    }
    REQUIRE(rig.score.song()->trackCount() == 16);

    // Viewport showing ~3 rows (height = 180): off-screen rows do zero hub asks.
    rig.tracksPane->setHeight(180.0);
    QCoreApplication::processEvents();
    const int askedShort = rig.hub.asked();
    CHECK(askedShort < 16);

    // Expand viewport so all 16 tracks are visible (16 * 30 + header + master = ~570 px) and time
    // 300 ticks.
    rig.settings->setProperty("rowHeight", 30);
    rig.tracksPane->setHeight(680.0);
    rig.window.resize(1320, 720);
    QCoreApplication::processEvents();
    const QList<QQuickItem*> rows = findItems(rig.tracksPane, QStringLiteral("lowerTrackRow"));
    CHECK(rows.size() == 16);
    CHECK(rig.hub.asked() >= 16); // 16 tracks + master

    // Check 2 stereo strips in luminous-dot mode before timing continuous bar mode.
    QMetaObject::invokeMethod(mixer.get(), "selectStyles", Q_ARG(int, 0), Q_ARG(int, 1),
                              Q_ARG(bool, true));
    QCoreApplication::processEvents();
    CHECK(tracksPeak->property("stereo").toBool());
    CHECK(tracksPeak->property("dots").toBool());
    CHECK(sightPeak->property("stereo").toBool());
    CHECK(sightPeak->property("dots").toBool());
    QMetaObject::invokeMethod(mixer.get(), "resetStyles");
    QCoreApplication::processEvents();

    REQUIRE(rig.plays());
    QElapsedTimer runClock;
    runClock.start();
    constexpr int kTicks = 300;
    for (int t = 0; t < kTicks; ++t) {
        rig.device.play(0.033);
        QCoreApplication::processEvents();
        rig.hub.tick();
    }
    const qint64 runNs = runClock.nsecsElapsed();
    rig.stop();

    // Hiding TracksPane drops all MeterHub asks to zero.
    rig.tracksPane->setVisible(false);
    QCoreApplication::processEvents();
    CHECK(rig.hub.asked() == 0);
    CHECK(rig.filteredWarnings().isEmpty());

    std::printf("\n[UX-07 16-track TracksPane] rows=%lld, askedShort=%d, 300 ticks=%.2f ms "
                "(%.1f us/tick)\n",
                static_cast<long long>(rows.size()), askedShort, static_cast<double>(runNs) / 1e6,
                static_cast<double>(runNs) / (1e3 * kTicks));
}

TEST_CASE("UX-03: both panels of tracks share a track's mix and edit only the starting pan",
          "[app][meters][ux03]") {
    SurfaceRig rig;
    REQUIRE(rig.setupSurfaces(1));
    rig.score.setMixPoint(0, QStringLiteral("pan"), 0, 1, 4, 0.55, false);
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    auto* pan = findItem(rig.sightPane, QStringLiteral("sightPan"));
    auto* other = findItem(rig.tracksPane, QStringLiteral("trackPan"));
    auto* mute = findItem(rig.tracksPane, QStringLiteral("trackMuteButton"));
    auto* muted = findItem(rig.sightPane, QStringLiteral("sightMuteButton"));
    REQUIRE(pan);
    REQUIRE(other);
    REQUIRE(mute);
    REQUIRE(muted);
    const auto original = rig.score.song()->track(0).mix();
    REQUIRE(QMetaObject::invokeMethod(pan, "preview", Q_ARG(double, -0.5)));
    CHECK(rig.score.song()->track(0).mix() == original);
    REQUIRE(QMetaObject::invokeMethod(pan, "commit", Q_ARG(double, -0.5)));
    CHECK(other->property("value").toDouble() == Approx(-0.5));
    rig.score.undo();
    CHECK(rig.score.song()->track(0).mix() == original);
    CHECK(pan->property("value").toDouble() == Approx(original.pan));
    CHECK(pan->property("tip").toString().contains(QStringLiteral("start")));
    REQUIRE(QMetaObject::invokeMethod(mute, "clicked"));
    CHECK(muted->property("checked").toBool());
    // One button takes back every mute and solo, as one step.
    rig.score.setTrackMix(1, 0.8, 0.0, true, true);
    auto* notice = findItem(rig.tracksPane, QStringLiteral("mutesNotice"));
    REQUIRE(notice);
    CHECK(notice->isVisible());
    REQUIRE(QMetaObject::invokeMethod(notice, "clicked"));
    CHECK_FALSE(notice->isVisible());
    CHECK_FALSE(muted->property("checked").toBool());
    CHECK_FALSE(rig.score.song()->track(1).mix().solo);
    rig.score.undo();
    CHECK(muted->property("checked").toBool());
    CHECK(rig.score.song()->track(1).mix().solo);
    rig.score.focusTrack(1);
    auto* field = findItem(rig.songPane, QStringLiteral("trackNameField"));
    REQUIRE(field);
    field->setProperty("text", QStringLiteral("Lead"));
    REQUIRE(QMetaObject::invokeMethod(field, "textEdited"));
    rig.score.focusTrack(0);
    REQUIRE(QMetaObject::invokeMethod(field, "editingFinished"));
    CHECK(rig.score.trackNames().at(1) == QStringLiteral("Lead"));
    CHECK(rig.score.trackNames().at(0) != QStringLiteral("Lead"));
}

TEST_CASE("Track controls shrink, then hide: numbers, names, then the pan", "[app][tracks]") {
    SurfaceRig rig;
    REQUIRE(rig.setupSurfaces(1));
    rig.tracksPane->setWidth(900);
    // Whole where there is room for it, with any font.
    rig.score.setTrackName(0, QStringLiteral("Rhythm L."));
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    const auto part = [&](const char* name) {
        auto* item = findItem(rig.tracksPane, QString::fromLatin1(name));
        REQUIRE(item);
        return item;
    };
    const auto shows = [&](const char* name) {
        return part(name)->isVisible();
    };
    const auto width = [&](int side) {
        rig.settings->setProperty("side", side);
        QCoreApplication::processEvents();
    };
    const QString fullName = QString::fromStdString(std::string(rig.score.song()->track(0).name()));

    width(560); // room for all of it
    CHECK(shows("trackPanValue"));
    CHECK(part("trackNameLabel")->property("text").toString() == fullName);
    const double wide = part("trackVolume")->width();

    width(376); // the numbers go, the names stay whole
    CHECK_FALSE(shows("trackPanValue"));
    CHECK(shows("trackPan"));
    CHECK(part("trackNameLabel")->property("text").toString() == fullName);
    CHECK(part("trackVolume")->width() < wide);

    width(250); // short names, everything else there
    CHECK(shows("trackPan"));
    CHECK(shows("trackMuteButton"));

    width(212); // the least: what is left is the volume and its switches
    CHECK_FALSE(shows("trackPan"));
    CHECK(shows("trackVolume"));
    CHECK(shows("trackMuteButton"));
    CHECK(part("trackNameLabel")->property("text").toString() != fullName);

    // Tall enough, its volume has a line of its own and it loses nothing. The
    // dial grows over both lines, with its number under it, and nothing lies
    // over anything else.
    const double small = part("trackPan")->width();
    rig.settings->setProperty("rowHeight", 64);
    QCoreApplication::processEvents();
    CHECK(shows("trackPan"));
    CHECK(shows("trackPanValue"));
    CHECK(part("trackPan")->width() > small);
    CHECK(part("trackPan")->height() == part("trackPan")->width());
    CHECK(part("trackVolume")->y() > part("trackNameLabel")->y());
    for (const int side : {212, 285, 376}) {
        width(side);
        INFO(side);
        const auto* dial = part("trackPan");
        const auto* value = part("trackPanValue");
        const auto* switches = part("trackMuteButton")->parentItem();
        CHECK(part("trackVolume")->x() + part("trackVolume")->width() <= dial->x());
        CHECK(switches->x() + switches->width() <= dial->x());
        CHECK(part("trackNameLabel")->x() + part("trackNameLabel")->width() <= switches->x());
        CHECK(dial->x() + dial->width() <= side);
        CHECK(dial->y() >= 0.0);
        CHECK(value->y() + value->height() <= 64.0);
    }
    width(212);

    width(56); // a strip of icons
    CHECK(rig.tracksPane->property("folded").toBool());
    CHECK_FALSE(shows("trackVolume"));
    CHECK_FALSE(shows("trackMuteButton"));
    CHECK(shows("lowerTrackColourTile"));

    rig.settings->setProperty("rowHeight", 44);
    width(212);
    auto* row = findItem(rig.tracksPane, QStringLiteral("lowerTrackRow"));
    REQUIRE(row);
    row->forceActiveFocus();
    sendKey(rig.window, Qt::Key_F2);
    auto* name = findItem(row, QStringLiteral("trackRowNameField"));
    REQUIRE(name);
    REQUIRE(name->hasActiveFocus());
    name->setProperty("text", QStringLiteral("Gtr."));
    sendKey(rig.window, Qt::Key_Return);
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    CHECK(rig.score.song()->track(0).shortName() == "Gtr.");
    CHECK(QString::fromStdString(std::string(rig.score.song()->track(0).name())) == fullName);
    auto* sideName = findItem(rig.songPane, QStringLiteral("trackShortNameField"));
    REQUIRE(sideName);
    CHECK(sideName->property("text").toString() == QStringLiteral("Gtr."));
    rig.score.undo();
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    CHECK(rig.score.song()->track(0).shortName().empty());
    INFO(rig.filteredWarnings().join(QLatin1Char('\n')).toStdString());
    CHECK(rig.filteredWarnings().isEmpty());
}

TEST_CASE("Track controls share editable readouts and preview their own settings",
          "[app][tracks]") {
    SurfaceRig rig;
    REQUIRE(rig.setupSurfaces(0));
    rig.tracksPane->setWidth(900);
    rig.settings->setProperty("side", 560);
    QCoreApplication::processEvents();
    auto* volume = findItem(rig.tracksPane, QStringLiteral("trackVolume"));
    auto* pan = findItem(rig.tracksPane, QStringLiteral("trackPan"));
    REQUIRE(volume);
    REQUIRE(pan);
    CHECK(volume->property("design").toInt() == 0);
    CHECK(volume->property("stereo").toBool());
    CHECK(volume->property("handleStyle").toInt() == 0);
    CHECK(pan->property("design").toInt() == 0);

    auto* row = findItem(rig.tracksPane, QStringLiteral("lowerTrackRow"));
    REQUIRE(row);
    const auto typeValue = [&](const QString& name, const QString& field, const QString& text) {
        auto* readout = findItem(row, name);
        REQUIRE(readout);
        REQUIRE(readout->isVisible());
        mouseClick(rig.window, readout->mapToScene(readout->boundingRect().center()));
        auto* input = findItem(readout, field);
        REQUIRE(input);
        REQUIRE(input->hasActiveFocus());
        input->setProperty("text", text);
        sendKey(rig.window, Qt::Key_Return);
        REQUIRE(settle([&] { return !rig.score.busy(); }));
    };
    // With nothing clipped, the pointer over the volume's number is the
    // number's, not the peak reset's that lies over it.
    auto* number = findItem(volume, QStringLiteral("trackVolumeReadout"));
    REQUIRE(number);
    const QPointF over = number->mapToScene(number->boundingRect().center());
    QMouseEvent hover(QEvent::MouseMove, over, over, QPointF(), Qt::NoButton, Qt::NoButton,
                      Qt::NoModifier);
    QCoreApplication::sendEvent(&rig.window, &hover);
    CHECK(settle([number] { return number->property("hovered").toBool(); }));
    typeValue(QStringLiteral("trackVolumeReadout"), QStringLiteral("editVolumeValue"),
              QStringLiteral("72"));
    // The Enter that confirmed it opens no second entry on the fader.
    auto* entry = volume->findChild<QObject*>(volume->property("popupObjectName").toString());
    REQUIRE(entry);
    CHECK_FALSE(entry->property("visible").toBool());
    typeValue(QStringLiteral("trackPanValue"), QStringLiteral("editPanValue"),
              QStringLiteral("-25"));
    CHECK(rig.score.song()->track(0).mix().volume == Approx(0.72));
    CHECK(rig.score.song()->track(0).mix().pan == Approx(-0.25));
    auto* sidePan = findItem(rig.sightPane, QStringLiteral("sightPan"));
    REQUIRE(sidePan);
    CHECK(sidePan->property("value").toDouble() == Approx(-0.25));
    const auto originalMix = rig.score.song()->track(0).mix();
    SignalCounter edits(&rig.score, &ScoreDocument::songChanged);
    SignalCounter audio(&rig.score, &ScoreDocument::mixPreviewed);
    for (auto* control : {volume, pan}) {
        REQUIRE(QMetaObject::invokeMethod(control, "openMenu", Q_ARG(QVariant, false)));
        auto* sheet = control->findChild<QObject*>(
            control == volume ? QStringLiteral("volumeSettings") : QStringLiteral("panSettings"));
        REQUIRE(sheet);
        REQUIRE(settle([&] { return sheet->property("opened").toBool(); }));
        CHECK((findItem(rig.window.contentItem(), QStringLiteral("handleOpacity")) != nullptr) ==
              (control == volume));
        auto* draft = findItem(rig.window.contentItem(), QStringLiteral("mixerStyleOptions"));
        REQUIRE(draft);
        auto* example = findItem(draft, QStringLiteral("mixerStylePreview"));
        REQUIRE(example);
        REQUIRE(example->isVisible());
        const auto name =
            control == volume ? QStringLiteral("styleMeter") : QStringLiteral("stylePan");
        auto* sample = findItem(example, name);
        REQUIRE(sample);
        const double stored = control->property("value").toDouble();
        CHECK(sample->property("value").toDouble() == Approx(stored));

        // Ignore the thumbnail that may have opened under the pointer. Neither the
        // pending style nor a gesture on the example writes to the track.
        REQUIRE(draft->setProperty("hovering", QString{}));
        REQUIRE(draft->setProperty(control == volume ? "meter" : "design", 2));
        CHECK(sample->property("design").toInt() == 2);
        CHECK(control->property("design").toInt() == 0);
        REQUIRE(QMetaObject::invokeMethod(sample, "commit", Q_ARG(double, 0.41)));
        CHECK(sample->property("value").toDouble() == Approx(0.41));
        CHECK(rig.score.song()->track(0).mix() == originalMix);
        CHECK(edits.count == 0);
        CHECK(audio.count == 0);
        REQUIRE(QMetaObject::invokeMethod(sheet, "close"));
        REQUIRE(settle([&] {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return !control->findChild<QObject*>(control == volume
                                                     ? QStringLiteral("volumeSettings")
                                                     : QStringLiteral("panSettings"));
        }));
        CHECK(control->property("design").toInt() == 0);
        CHECK(rig.score.song()->track(0).mix() == originalMix);
    }
    INFO(rig.filteredWarnings().join(QLatin1Char('\n')).toStdString());
    CHECK(rig.filteredWarnings().isEmpty());
}

TEST_CASE("UX-07: the percent entry left as it was writes nothing, also after undo",
          "[app][tracks][ux07]") {
    SurfaceRig rig;
    REQUIRE(rig.setupSurfaces(0));
    const auto initial = rig.score.song()->track(0).mix();
    rig.score.setTrackMix(0, 0.787, 0.0, false, false);
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    const auto set = rig.score.song()->track(0).mix();
    auto* volume = findItem(rig.tracksPane, QStringLiteral("trackVolume"));
    REQUIRE(volume);
    QQuickItem* percent = nullptr;
    const auto open = [&] {
        REQUIRE(QMetaObject::invokeMethod(volume, "openEntry"));
        REQUIRE(settle([&] {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            percent = findItem(rig.window.contentItem(), QStringLiteral("trackVolumePercent"));
            return percent != nullptr && percent->isVisible() && percent->hasActiveFocus();
        }));
    };

    open();
    sendKey(rig.window, Qt::Key_Return);
    CHECK(rig.score.song()->track(0).mix() == set);
    REQUIRE(settle([&] { return !percent->isVisible(); }));

    open();
    CHECK(percent->property("text").toString() == QStringLiteral("79"));
    rig.score.undo();
    REQUIRE(settle([&] { return !rig.score.busy(); }));
    CHECK_FALSE(percent->isVisible()); // what it was over is gone
    CHECK(rig.score.song()->track(0).mix() == initial);
    CHECK(rig.score.canRedo());
}
