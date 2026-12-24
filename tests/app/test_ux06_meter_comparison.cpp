// SPDX-License-Identifier: AGPL-3.0-or-later
// UX-06 comparison: separate TrackFader + TrackMeter against combined
// TrackMeterFader (live meter behind a stationary thumb, held peak and distinct
// clip indicator) at minimum UX-04 height, silence, quiet-at-high-gain and
// loud-at-low-gain, recording contrast, pointer precision, screen reader
// output and frame/update cost.
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "effect_chain_editor.hpp"
#include "meter_bars.hpp"
#include "meter_bars_item.hpp"
#include "meter_hub.hpp"
#include "score_document.hpp"
#include "themes.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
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
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::AccessibleControls;
using ghostnote::app::ChannelPeak;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::MeterHub;
using ghostnote::app::MeterShapes;
using ghostnote::app::ScoreDocument;
using ghostnote::app::Theme;
using ghostnote::app::Themes;
using ghostnote::app::TrackPeakItem;
using P = ghostnote::core::UtilityParameter;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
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

int countItems(QQuickItem* root) {
    if (root == nullptr) {
        return 0;
    }
    int total = 1;
    for (QQuickItem* child : root->childItems()) {
        total += countItems(child);
    }
    return total;
}

double luminance(const QColor& colour) {
    const auto channel = [](float value) {
        const auto v = static_cast<double>(value);
        return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(colour.redF()) + 0.7152 * channel(colour.greenF()) +
           0.0722 * channel(colour.blueF());
}

double contrast(const QColor& one, const QColor& other) {
    const double a = luminance(one);
    const double b = luminance(other);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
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

struct AudioRig {
    std::unique_ptr<StillDevice> made = std::make_unique<StillDevice>();
    StillDevice& device = *made;
    ScoreDocument score;
    AudioController audio;
    MeterHub hub;
    EffectChainEditor chain;

    AudioRig() : audio([this] { return std::move(made); }) {
        score.newSong(QStringLiteral("electric-guitar"));
        audio.setDocument(&score);
        hub.setTransport(&audio);
        chain.setDocument(&score);
    }

    bool setupWithUtility() {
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
        if (!chain.add(QStringLiteral("utility"))) {
            return false;
        }
        if (!settle([this] { return !score.busy(); })) {
            return false;
        }
        chain.setOpenId(chain.currentId());
        return chain.open() == 0;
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
};

struct LoadedComparison {
    std::unique_ptr<QObject> separateObj;
    std::unique_ptr<QObject> combinedObj;
    QQuickItem* separateRoot = nullptr;
    QQuickItem* combinedRoot = nullptr;
    QQuickItem* sepFader = nullptr;
    QQuickItem* sepMeter = nullptr;
    TrackPeakItem* sepPeak = nullptr;
    QQuickItem* combSlider = nullptr;
    TrackPeakItem* combPeak = nullptr;
    QQuickItem* combThumb = nullptr;
    QQuickItem* combReset = nullptr;
};

LoadedComparison createPair(QQmlEngine& engine, QQuickWindow& window, MeterHub& hub,
                            double volumeWidth, int rowHeight, double storedVolume) {
    LoadedComparison pair;
    QQmlComponent sepComp(&engine);
    sepComp.setData(R"(
import QtQuick
import Ghostnote.App

Item {
    id: cell
    required property MeterHub hub
    required property real stored
    required property int rowHeight
    readonly property int faderHeight: rowHeight < 36 ? 18 : rowHeight < 42 ? 20 : 23
    readonly property int meterHeight: rowHeight < 36 ? 10 : rowHeight < 42 ? 12 : 14
    property alias fader: fader
    property alias meter: meter
    height: faderHeight + meterHeight

    TrackFader {
        id: fader
        objectName: "trackVolume"
        width: cell.width
        height: cell.faderHeight
        tint: Theme.accent
        stored: cell.stored
        tip: qsTr("Volume %1 %").arg(Math.round(value * 100))
    }
    TrackMeter {
        id: meter
        objectName: "trackMeter"
        y: fader.height
        width: cell.width
        height: cell.meterHeight
        showReset: cell.rowHeight >= 36
        hub: cell.hub
        point: "track:0"
    }
}
)",
                    QUrl());
    INFO(sepComp.errorString().toStdString());
    REQUIRE(sepComp.isReady());

    QQmlComponent combComp(&engine);
    combComp.loadFromModule("Ghostnote.App", "TrackMeterFader");
    INFO(combComp.errorString().toStdString());
    REQUIRE(combComp.isReady());

    const int combHeight = rowHeight < 36 ? 26 : 34;

    pair.separateObj.reset(
        sepComp.createWithInitialProperties({{QStringLiteral("hub"), QVariant::fromValue(&hub)},
                                             {QStringLiteral("stored"), storedVolume},
                                             {QStringLiteral("rowHeight"), rowHeight},
                                             {QStringLiteral("width"), volumeWidth}}));
    REQUIRE(pair.separateObj != nullptr);
    pair.separateRoot = qobject_cast<QQuickItem*>(pair.separateObj.get());
    REQUIRE(pair.separateRoot != nullptr);
    pair.separateRoot->setParentItem(window.contentItem());
    pair.separateRoot->setPosition(QPointF(8.0, 8.0));

    pair.combinedObj.reset(
        combComp.createWithInitialProperties({{QStringLiteral("hub"), QVariant::fromValue(&hub)},
                                              {QStringLiteral("point"), QStringLiteral("track:0")},
                                              {QStringLiteral("stored"), storedVolume},
                                              {QStringLiteral("tint"), QColor(0x6c, 0x4c, 0xf5)},
                                              {QStringLiteral("width"), volumeWidth},
                                              {QStringLiteral("height"), combHeight}}));
    REQUIRE(pair.combinedObj != nullptr);
    pair.combinedRoot = qobject_cast<QQuickItem*>(pair.combinedObj.get());
    REQUIRE(pair.combinedRoot != nullptr);
    pair.combinedRoot->setParentItem(window.contentItem());
    pair.combinedRoot->setPosition(QPointF(8.0, 60.0));

    QCoreApplication::processEvents();

    pair.sepFader = findItem(pair.separateRoot, QStringLiteral("trackVolume"));
    pair.sepMeter = findItem(pair.separateRoot, QStringLiteral("trackMeter"));
    pair.sepPeak =
        qobject_cast<TrackPeakItem*>(findItem(pair.sepMeter, QStringLiteral("trackPeak")));
    pair.combSlider = findItem(pair.combinedRoot, QStringLiteral("trackMeterFaderSlider"));
    pair.combPeak = qobject_cast<TrackPeakItem*>(
        findItem(pair.combinedRoot, QStringLiteral("trackMeterFaderPeak")));
    pair.combThumb = findItem(pair.combinedRoot, QStringLiteral("trackMeterFaderThumb"));
    pair.combReset = findItem(pair.combinedRoot, QStringLiteral("trackMeterFaderReset"));

    REQUIRE(pair.sepFader != nullptr);
    REQUIRE(pair.sepMeter != nullptr);
    REQUIRE(pair.sepPeak != nullptr);
    REQUIRE(pair.combSlider != nullptr);
    REQUIRE(pair.combPeak != nullptr);
    REQUIRE(pair.combThumb != nullptr);
    REQUIRE(pair.combReset != nullptr);
    return pair;
}

void mouseClick(QQuickWindow& window, const QPointF& pos) {
    QMouseEvent press(QEvent::MouseButtonPress, pos, pos, QPointF(), Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, pos, pos, QPointF(), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &press);
    QCoreApplication::sendEvent(&window, &release);
    QCoreApplication::processEvents();
}

void mouseDrag(QQuickWindow& window, const QPointF& from, const QPointF& to) {
    QMouseEvent press(QEvent::MouseButtonPress, from, from, QPointF(), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &press);
    const QPointF mid = (from + to) * 0.5;
    QMouseEvent move1(QEvent::MouseMove, mid, mid, QPointF(), Qt::NoButton, Qt::LeftButton,
                      Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &move1);
    QMouseEvent move2(QEvent::MouseMove, to, to, QPointF(), Qt::NoButton, Qt::LeftButton,
                      Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &move2);
    QMouseEvent release(QEvent::MouseButtonRelease, to, to, QPointF(), Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &release);
    QCoreApplication::processEvents();
}

} // namespace

TEST_CASE("UX-06 comparison: silence, quiet at high gain, loud at low gain, and UX-04 min height",
          "[app][meters][ux06]") {
    AudioRig rig;
    REQUIRE(rig.setupWithUtility());

    QQmlEngine engine;
    QList<QQmlError> qmlWarnings;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                     [&](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });

    QQuickWindow window;
    window.resize(400, 200);
    window.show();
    window.requestActivate();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));

    // 1. Minimum UX-04 height (rowHeight = 30), silence with volume at 75%.
    LoadedComparison pair = createPair(engine, window, rig.hub, 110.0, 30, 0.75);
    CHECK(pair.sepFader->height() == Approx(18.0));
    CHECK(pair.sepMeter->height() == Approx(10.0));
    CHECK(pair.sepPeak->height() == Approx(8.0));
    CHECK(pair.sepFader->height() + pair.sepMeter->height() == Approx(28.0));
    CHECK(pair.combinedRoot->height() == Approx(26.0));
    CHECK(pair.combPeak->height() == Approx(14.0));
    // Thumb protrudes above and below the 22 px frame so shape stays legible without colour.
    CHECK(pair.combThumb->height() == Approx(26.0));
    CHECK(pair.sepFader->property("value").toDouble() == Approx(0.75));
    CHECK(pair.combinedRoot->property("value").toDouble() == Approx(0.75));
    CHECK_FALSE(std::isfinite(pair.sepPeak->level()));
    CHECK_FALSE(std::isfinite(pair.combPeak->level()));
    CHECK_FALSE(pair.sepMeter->property("clipped").toBool());
    CHECK_FALSE(pair.combinedRoot->property("clipped").toBool());

    // 2. Quiet signal at high gain: volume = 85%, utility gain = -24 dB.
    pair.separateRoot->setProperty("stored", 0.85);
    pair.combinedRoot->setProperty("stored", 0.85);
    rig.setUtilityGainDb(-24.0);
    REQUIRE(rig.plays());
    for (int i = 0; i < 10; ++i) {
        rig.tick();
    }
    const double quietSepLevel = pair.sepPeak->level();
    const double quietCombLevel = pair.combPeak->level();
    CHECK(std::isfinite(quietSepLevel));
    CHECK(std::isfinite(quietCombLevel));
    CHECK(quietSepLevel == Approx(quietCombLevel).margin(0.5));
    CHECK(quietCombLevel < -10.0);
    CHECK_FALSE(pair.sepMeter->property("clipped").toBool());
    CHECK_FALSE(pair.combinedRoot->property("clipped").toBool());
    // Stationary thumb stays at 0.85 regardless of quiet level.
    CHECK(pair.sepFader->property("value").toDouble() == Approx(0.85));
    CHECK(pair.combinedRoot->property("value").toDouble() == Approx(0.85));

    // 3. Loud signal at low gain: volume = 20%, utility gain = +24 dB (clips >= 0 dBFS).
    rig.stop();
    pair.sepPeak->clearPeak();
    pair.combPeak->clearPeak();
    pair.separateRoot->setProperty("stored", 0.20);
    pair.combinedRoot->setProperty("stored", 0.20);
    rig.setUtilityGainDb(24.0);
    REQUIRE(rig.plays());
    bool clipped = false;
    for (int i = 0; i < 18 && !clipped; ++i) {
        rig.tick();
        clipped = pair.combinedRoot->property("clipped").toBool();
    }
    CHECK(clipped);
    CHECK(pair.sepMeter->property("clipped").toBool());
    CHECK(pair.combPeak->peak() >= 0.0);
    // Stationary thumb remains at 0.20 even while the loud live signal and clip
    // extend past it across the full track.
    CHECK(pair.sepFader->property("value").toDouble() == Approx(0.20));
    CHECK(pair.combinedRoot->property("value").toDouble() == Approx(0.20));

    // At UX-04 minimum height (30 px), Variant A hides the reset/clip button,
    // whereas Variant B keeps a 16x24 px clickable clip badge with "!".
    CHECK_FALSE(pair.sepMeter->property("showReset").toBool());
    bool sepResetVisible = false;
    for (QQuickItem* child : pair.sepMeter->childItems()) {
        if (child->inherits("QQuickAbstractButton") && child->isVisible()) {
            sepResetVisible = true;
        }
    }
    CHECK_FALSE(sepResetVisible);
    CHECK(pair.combReset->isVisible());
    CHECK(pair.combReset->width() == Approx(16.0));
    CHECK(pair.combReset->height() == Approx(24.0));

    // Clicking the combined clip badge clears the clip without touching volume.
    QQmlComponent signalCatcherComp(&engine);
    signalCatcherComp.setData(R"(
import QtQuick
Connections {
    property var previews: []
    property var commits: []
    function onPreview(volume) {
        const next = previews.slice();
        next.push(volume);
        previews = next;
    }
    function onCommit(volume) {
        const next = commits.slice();
        next.push(volume);
        commits = next;
    }
}
)",
                              QUrl());
    REQUIRE(signalCatcherComp.isReady());
    std::unique_ptr<QObject> catcher(signalCatcherComp.createWithInitialProperties(
        {{QStringLiteral("target"), QVariant::fromValue(pair.combinedRoot)}}));
    REQUIRE(catcher != nullptr);
    const auto previewList = [&] {
        return catcher->property("previews").toList();
    };
    const auto commitList = [&] {
        return catcher->property("commits").toList();
    };

    mouseClick(window, pair.combReset->mapToScene(
                           QPointF(pair.combReset->width() * 0.5, pair.combReset->height() * 0.5)));
    CHECK_FALSE(pair.combinedRoot->property("clipped").toBool());
    CHECK_FALSE(std::isfinite(pair.combPeak->peak()));
    CHECK(pair.combinedRoot->property("stored").toDouble() == Approx(0.20));
    CHECK(pair.combinedRoot->property("value").toDouble() == Approx(0.20));
    CHECK(previewList().isEmpty());
    CHECK(commitList().isEmpty());

    // 4. Gesture parity on TrackMeterFader: drag preview/commit, single-click popup,
    //    Escape cancel, keyboard step.
    rig.stop();
    const QPointF sliderStart = pair.combSlider->mapToScene(QPointF(16.0, 13.0));
    const QPointF sliderEnd =
        pair.combSlider->mapToScene(QPointF(pair.combSlider->width() - 12.0, 13.0));
    mouseDrag(window, sliderStart, sliderEnd);
    CHECK(previewList().size() >= 1);
    CHECK(commitList().size() == 1);
    const double draggedTo = commitList().last().toDouble();
    CHECK(draggedTo > 0.7);
    pair.combinedRoot->setProperty("stored", draggedTo);
    QCoreApplication::processEvents();

    // Keyboard step by 0.01 commits one step.
    pair.combSlider->forceActiveFocus(Qt::TabFocusReason);
    QCoreApplication::processEvents();
    REQUIRE(pair.combSlider->hasActiveFocus());
    QKeyEvent leftPress(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
    QKeyEvent leftRelease(QEvent::KeyRelease, Qt::Key_Left, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &leftPress);
    QCoreApplication::sendEvent(&window, &leftRelease);
    QCoreApplication::processEvents();
    CHECK(commitList().size() == 2);
    CHECK(commitList().last().toDouble() == Approx(draggedTo - 0.01).margin(0.015));

    // Single-click opens exact percentage entry; Escape cancels, Return commits.
    mouseClick(window, pair.combSlider->mapToScene(QPointF(24.0, 13.0)));
    auto* popupField = findItem(window.contentItem(), QStringLiteral("trackVolumePercent"));
    if (settle([&] {
            popupField = findItem(window.contentItem(), QStringLiteral("trackVolumePercent"));
            return popupField != nullptr && popupField->isVisible();
        })) {
        QKeyEvent escPress(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &escPress);
        QCoreApplication::processEvents();
        CHECK(commitList().size() == 2);
    }
    mouseClick(window, pair.combSlider->mapToScene(QPointF(24.0, 13.0)));
    if (settle([&] {
            popupField = findItem(window.contentItem(), QStringLiteral("trackVolumePercent"));
            return popupField != nullptr && popupField->isVisible();
        })) {
        popupField->setProperty("text", QStringLiteral("45"));
        QKeyEvent enterKey(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(popupField, &enterKey);
        QCoreApplication::processEvents();
        CHECK(commitList().last().toDouble() == Approx(0.45));
    }

    QStringList warningStrings;
    for (const QQmlError& err : qmlWarnings) {
        if (!err.toString().contains(
                QStringLiteral("The current style does not support customization"))) {
            warningStrings << err.toString();
        }
    }
    INFO("QML warnings: " << warningStrings.join(QStringLiteral(" | ")).toStdString());
    CHECK(warningStrings.isEmpty());

    std::printf("\n[UX-06 Scenarios] quietLevel=%.1f dBFS (thumb=0.85), loudClipCleared=%s, "
                "sepPeakH=%.0fpx (bar=%.0fpx), combPeakH=%.0fpx (bar=%.0fpx)\n",
                quietCombLevel, clipped ? "yes" : "no", pair.sepPeak->height(),
                pair.sepPeak->height() - 4.0, pair.combPeak->height(),
                pair.combPeak->height() - 4.0);
}

TEST_CASE("UX-06 metrics: contrast, pointer precision, screen reader output, and frame cost",
          "[app][meters][ux06][metrics]") {
    // --- A. Contrast across all themes ---
    std::printf("\n[UX-06 Contrast across Themes]\n");
    for (const Theme& theme : Themes::all()) {
        const auto& c = theme.colours;
        const double thumbVsHalo = contrast(c.ink, c.surface);
        const double thumbVsPanel = contrast(c.ink, c.bar);
        const double haloVsSuccess = contrast(c.surface, c.success);
        const double haloVsSolo = contrast(c.surface, c.solo);
        const double haloVsDanger = contrast(c.surface, c.danger);
        const double sepPeakVsSuccess = contrast(c.ink, c.success);
        const double sepPeakVsSolo = contrast(c.ink, c.solo);
        const double clipBadge = contrast(c.tintText, c.danger);
        const double clipBorder = contrast(c.dangerInk, c.danger);
        const double meterSuccessOnTrack = contrast(c.success, c.faint);
        const double valueTintOnTrack = contrast(c.accent, c.faint);

        INFO(theme.id.toStdString());
        CHECK(thumbVsHalo >= 7.0);
        CHECK(thumbVsPanel >= 7.0);
        CHECK(clipBadge >= 4.5);

        std::printf("  %-15s | thumb/halo=%.2f | sepInk/success=%.2f sepInk/solo=%.2f | "
                    "halo/success=%.2f halo/solo=%.2f halo/danger=%.2f | clipText/fill=%.2f "
                    "clipBorder=%.2f | meter/faint=%.2f tint/faint=%.2f\n",
                    theme.id.toStdString().c_str(), thumbVsHalo, sepPeakVsSuccess, sepPeakVsSolo,
                    haloVsSuccess, haloVsSolo, haloVsDanger, clipBadge, clipBorder,
                    meterSuccessOnTrack, valueTintOnTrack);
    }

    // --- B. Pointer precision ---
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(400, 240);
    window.show();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));
    MeterHub hub;

    std::printf("\n[UX-06 Pointer Precision]\n");
    for (int rowH : {30, 44}) {
        for (double w : {70.0, 110.0, 166.0}) {
            LoadedComparison p = createPair(engine, window, hub, w, rowH, 0.5);
            const double sepTravel = std::max(1.0, p.sepFader->width() - 10.0);
            const double combTravel = std::max(1.0, p.combSlider->width() - 10.0);
            const double sepPctPerPx = 100.0 / sepTravel;
            const double combPctPerPx = 100.0 / combTravel;
            const double sepResetArea = rowH >= 36 ? 16.0 * p.sepMeter->height() : 0.0;
            const double combResetArea = p.combReset->width() * p.combReset->height();

            CHECK(p.combSlider->height() > p.sepFader->height());
            CHECK(p.combPeak->height() > p.sepPeak->height());
            if (rowH == 30) {
                CHECK(combResetArea > 0.0);
            }

            std::printf("  row=%d w=%.0f | sep: hitH=%.0f travel=%.0f (%.2f%%/px) meterH=%.0f "
                        "resetArea=%.0f | comb: hitH=%.0f travel=%.0f (%.2f%%/px) meterH=%.0f "
                        "resetArea=%.0f\n",
                        rowH, w, p.sepFader->height(), sepTravel, sepPctPerPx, p.sepPeak->height(),
                        sepResetArea, p.combSlider->height(), combTravel, combPctPerPx,
                        p.combPeak->height(), combResetArea);
        }
    }

    // --- C. Screen reader output & AccessibleControls ---
    AudioRig rig;
    REQUIRE(rig.setupWithUtility());
    rig.setUtilityGainDb(24.0);
    LoadedComparison accPair = createPair(engine, window, rig.hub, 140.0, 30, 0.35);
    REQUIRE(rig.plays());
    for (int i = 0; i < 16; ++i) {
        rig.tick();
    }
    AccessibleControls accessible;
    accessible.walk(accPair.separateRoot);
    accessible.walk(accPair.combinedRoot);
    INFO(accessible.problems().join(QStringLiteral(" | ")).toStdString());
    CHECK(accessible.problems().isEmpty());

    const QList<QQuickItem*> sepStops = ghostnote::app::tabStops(accPair.separateRoot);
    const QList<QQuickItem*> combStops = ghostnote::app::tabStops(accPair.combinedRoot);
    CHECK(sepStops.size() >= 2);
    CHECK(combStops.size() == 2);
    const auto accessibleNameOf = [](QQuickItem* item) {
        for (QObject* child : item->children()) {
            if (QString::fromLatin1(child->metaObject()->className())
                    .contains(QStringLiteral("Accessible"))) {
                return child->property("name").toString();
            }
        }
        return QString();
    };
    const QString sepFaderName = accessibleNameOf(accPair.sepFader);
    const QString sepMeterName = accessibleNameOf(accPair.sepMeter);
    const QString combSliderAcc = accessibleNameOf(accPair.combSlider);
    const QString combResetAcc = accessibleNameOf(accPair.combReset);
    CHECK_FALSE(sepFaderName.isEmpty());
    CHECK_FALSE(sepMeterName.isEmpty());
    CHECK_FALSE(combSliderAcc.isEmpty());
    CHECK_FALSE(combResetAcc.isEmpty());
    CHECK(combSliderAcc.contains(QStringLiteral("35")));
    CHECK(combSliderAcc.contains(QStringLiteral("dBFS")));

    std::printf("\n[UX-06 Screen Reader @ row=30]\n"
                "  sep (%lld stops):  slider=\"%s\" | meter=\"%s\"\n"
                "  comb (%lld stops): slider=\"%s\" | reset=\"%s\"\n",
                static_cast<long long>(sepStops.size()), sepFaderName.toStdString().c_str(),
                sepMeterName.toStdString().c_str(), static_cast<long long>(combStops.size()),
                combSliderAcc.toStdString().c_str(), combResetAcc.toStdString().c_str());

    // --- D. Frame / update cost (16 track rows x 300 ticks @ 30 Hz + geometry shapes) ---
    rig.stop();
    accPair.separateObj.reset();
    accPair.combinedObj.reset();
    QCoreApplication::processEvents();

    constexpr int kRows = 16;
    constexpr int kTicks = 300;
    std::vector<LoadedComparison> rows;
    rows.reserve(kRows);
    QElapsedTimer instClock;
    qint64 sepInstNs = 0;
    qint64 combInstNs = 0;
    int sepItemCount = 0;
    int combItemCount = 0;

    {
        std::vector<std::unique_ptr<QObject>> sepObjs;
        QQmlComponent sepComp(&engine);
        sepComp.setData(R"(
import QtQuick
import Ghostnote.App
Item {
    required property MeterHub hub
    width: 140; height: 28
    TrackFader { width: parent.width; height: 18; stored: 0.5; tint: Theme.accent }
    TrackMeter { y: 18; width: parent.width; height: 10; showReset: false; hub: parent.hub; point: "track:0" }
}
)",
                        QUrl());
        REQUIRE(sepComp.isReady());
        instClock.start();
        for (int i = 0; i < kRows; ++i) {
            sepObjs.emplace_back(sepComp.createWithInitialProperties(
                {{QStringLiteral("hub"), QVariant::fromValue(&rig.hub)}}));
            auto* item = qobject_cast<QQuickItem*>(sepObjs.back().get());
            REQUIRE(item != nullptr);
            item->setParentItem(window.contentItem());
        }
        QCoreApplication::processEvents();
        sepInstNs = instClock.nsecsElapsed();
        sepItemCount = countItems(qobject_cast<QQuickItem*>(sepObjs.front().get()));

        REQUIRE(rig.plays());
        QElapsedTimer runClock;
        runClock.start();
        for (int t = 0; t < kTicks; ++t) {
            rig.device.play(0.033);
            QCoreApplication::processEvents();
            rig.hub.tick();
        }
        const qint64 sepRunNs = runClock.nsecsElapsed();
        rig.stop();

        std::printf("\n[UX-06 Frame/Update Cost: %d rows x %d ticks]\n", kRows, kTicks);
        std::printf("  separate: %d QQuickItems/row, instantiate=%.2f ms, %d ticks=%.2f ms "
                    "(%.1f us/tick)\n",
                    sepItemCount, static_cast<double>(sepInstNs) / 1e6, kTicks,
                    static_cast<double>(sepRunNs) / 1e6,
                    static_cast<double>(sepRunNs) / (1e3 * kTicks));
    }
    QCoreApplication::processEvents();
    CHECK(rig.hub.asked() == 0);

    {
        std::vector<std::unique_ptr<QObject>> combObjs;
        QQmlComponent combComp(&engine);
        combComp.loadFromModule("Ghostnote.App", "TrackMeterFader");
        REQUIRE(combComp.isReady());
        instClock.start();
        for (int i = 0; i < kRows; ++i) {
            combObjs.emplace_back(combComp.createWithInitialProperties(
                {{QStringLiteral("hub"), QVariant::fromValue(&rig.hub)},
                 {QStringLiteral("point"), QStringLiteral("track:0")},
                 {QStringLiteral("stored"), 0.5},
                 {QStringLiteral("width"), 140.0},
                 {QStringLiteral("height"), 26.0}}));
            auto* item = qobject_cast<QQuickItem*>(combObjs.back().get());
            REQUIRE(item != nullptr);
            item->setParentItem(window.contentItem());
        }
        QCoreApplication::processEvents();
        combInstNs = instClock.nsecsElapsed();
        combItemCount = countItems(qobject_cast<QQuickItem*>(combObjs.front().get()));

        REQUIRE(rig.plays());
        QElapsedTimer runClock;
        runClock.start();
        for (int t = 0; t < kTicks; ++t) {
            rig.device.play(0.033);
            QCoreApplication::processEvents();
            rig.hub.tick();
        }
        const qint64 combRunNs = runClock.nsecsElapsed();
        rig.stop();

        std::printf("  combined: %d QQuickItems/row, instantiate=%.2f ms, %d ticks=%.2f ms "
                    "(%.1f us/tick)\n",
                    combItemCount, static_cast<double>(combInstNs) / 1e6, kTicks,
                    static_cast<double>(combRunNs) / 1e6,
                    static_cast<double>(combRunNs) / (1e3 * kTicks));

        // Verify hidden/inactive TrackMeterFader asks nothing of MeterHub.
        for (const auto& obj : combObjs) {
            obj->setProperty("active", false);
        }
        QCoreApplication::processEvents();
        CHECK(rig.hub.asked() == 0);
    }

    // Pure C++ ChannelPeak geometry comparison (10,000 appends at 1x).
    ChannelPeak peak;
    MeterShapes shapes;
    QElapsedTimer geoClock;
    geoClock.start();
    for (int i = 0; i < 10000; ++i) {
        peak.take(-12.0 + (i % 15), 0.033);
        shapes.count = 0;
        peak.append(shapes, 120.0, 0.0, 14.0, 1.0, 2.0);
    }
    const qint64 geoNs = geoClock.nsecsElapsed();
    CHECK(shapes.count <= MeterShapes::kMost);
    std::printf("  ChannelPeak geometry (10,000 updates): %.2f ms (%.1f ns/bar)\n",
                static_cast<double>(geoNs) / 1e6, static_cast<double>(geoNs) / 10000.0);
}
