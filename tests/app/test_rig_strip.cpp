// SPDX-License-Identifier: AGPL-3.0-or-later
// How the Rig tab's quick view lays a rig out (ADR-0441, section 3): every
// block of every built-in rig in exactly one card, by where it stands; the
// amp and the cabinet in their sections; a stretch of paths as one entry.
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "rig_board_model.hpp"
#include "rig_costs.hpp"
#include "rig_editor.hpp"
#include "rig_strip.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using ghostnote::app::RigStrip;
using ghostnote::app::rigStrip;
using ghostnote::app::StripEntry;
using ghostnote::app::StripSection;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Rig;
using ghostnote::core::RigBlock;
using ghostnote::core::RigCable;

RigBlock blockOf(ghostnote::core::RigBlockId id, EffectKind kind, std::vector<RigCable> from = {}) {
    return RigBlock{.id = id, .effect = Effect::of(kind), .from = std::move(from)};
}

RigCable port(ghostnote::core::RigBlockId from, std::uint8_t out, std::uint8_t into) {
    RigCable cable = RigCable::ofBlock(from);
    cable.fromPort = out;
    cable.toPort = into;
    return cable;
}

// The places of every block the strip holds, sorted.
std::vector<std::size_t> placesOf(const RigStrip& strip) {
    std::vector<std::size_t> places;
    for (const auto& entries : strip.sections) {
        for (const StripEntry& entry : entries) {
            if (entry.parallel()) {
                places.insert(places.end(), entry.routers.begin(), entry.routers.end());
                for (const auto& path : entry.paths) {
                    places.insert(places.end(), path.begin(), path.end());
                }
            } else {
                places.push_back(entry.block);
            }
        }
    }
    std::ranges::sort(places);
    return places;
}

std::vector<std::size_t> upTo(std::size_t n) {
    std::vector<std::size_t> places;
    for (std::size_t i = 0; i < n; ++i) {
        places.push_back(i);
    }
    return places;
}

} // namespace

TEST_CASE("rig strip: every built-in rig puts each block in exactly one place", "[app][rig]") {
    for (const auto& builtin : ghostnote::core::builtinRigs()) {
        INFO(builtin.name);
        const Rig& rig = builtin.rig;
        const RigStrip strip = rigStrip(rig);
        CHECK(placesOf(strip) == upTo(rig.blocks.size()));
        CHECK(strip.blocks() == rig.blocks.size());
        // An amp is the rig's own, and a cabinet follows it.
        CHECK(strip.hasAmp);
        CHECK_FALSE(strip.of(StripSection::Amp).empty());
        for (const StripEntry& entry : strip.of(StripSection::Amp)) {
            CHECK_FALSE(entry.parallel());
        }
        for (const StripEntry& entry : strip.of(StripSection::Cabinet)) {
            CHECK(rig.blocks[entry.block].effect.kind == EffectKind::Cabinet);
        }
        for (const StripEntry& entry : strip.of(StripSection::Input)) {
            const EffectKind kind = rig.blocks[entry.block].effect.kind;
            CHECK((kind == EffectKind::Octaver || kind == EffectKind::Whammy ||
                   kind == EffectKind::Gate));
        }
        // A rig in a row shows no stretch of paths, and the places a section
        // holds come one after the other in the rig's order.
        std::vector<std::size_t> order;
        for (const auto& entries : strip.sections) {
            for (const StripEntry& entry : entries) {
                CHECK_FALSE(entry.parallel());
                order.push_back(entry.first());
            }
        }
        CHECK(order == upTo(rig.blocks.size()));
    }
}

TEST_CASE("rig strip: sections by where a block stands", "[app][rig]") {
    // A gate and an octaver at the input, a pedal, the amp, a cabinet, a delay.
    const Rig rig{.id = 1,
                  .name = "Row",
                  .blocks = {blockOf(1, EffectKind::Gate), blockOf(2, EffectKind::Octaver),
                             blockOf(3, EffectKind::Overdrive), blockOf(4, EffectKind::Amp),
                             blockOf(5, EffectKind::Cabinet), blockOf(6, EffectKind::Delay)},
                  .nextBlock = 7};
    const RigStrip strip = rigStrip(rig);
    CHECK(strip.of(StripSection::Input).size() == 2);
    CHECK(strip.of(StripSection::Pedals).size() == 1);
    CHECK(strip.of(StripSection::Amp).size() == 1);
    CHECK(strip.of(StripSection::Cabinet).size() == 1);
    CHECK(strip.of(StripSection::AfterAmp).size() == 1);
    CHECK(strip.of(StripSection::Pedals)[0].block == 2);
    CHECK(strip.of(StripSection::AfterAmp)[0].block == 5);
    CHECK(strip.hasAmp);
    CHECK(strip.hasCabinet);
    // A block added at the end of Pedals goes in front of the amp.
    CHECK(strip.firstFrom(StripSection::Amp) == 3);
    CHECK(strip.firstFrom(StripSection::AfterAmp) == 5);

    // A pedal after the cabinet is "after the amp", whatever its kind; one
    // before the amp is a pedal even when it is a delay.
    const Rig other{.id = 1,
                    .name = "Other",
                    .blocks = {blockOf(1, EffectKind::Delay), blockOf(2, EffectKind::Amp),
                               blockOf(3, EffectKind::Overdrive)},
                    .nextBlock = 4};
    const RigStrip second = rigStrip(other);
    CHECK(second.of(StripSection::Pedals).size() == 1);
    CHECK(second.of(StripSection::Cabinet).empty());
    CHECK_FALSE(second.hasCabinet);
    CHECK(second.of(StripSection::AfterAmp).size() == 1);
}

TEST_CASE("rig strip: a rig with no block, and one with no amp", "[app][rig]") {
    const RigStrip none = rigStrip(Rig{.id = 1, .name = "Empty"});
    CHECK(none.blocks() == 0);
    CHECK_FALSE(none.hasAmp);
    for (const auto& entries : none.sections) {
        CHECK(entries.empty());
    }
    const RigStrip pedals =
        rigStrip(Rig{.id = 1,
                     .name = "Pedals",
                     .blocks = {blockOf(1, EffectKind::Overdrive), blockOf(2, EffectKind::Delay)},
                     .nextBlock = 3});
    CHECK_FALSE(pedals.hasAmp);
    CHECK(pedals.blocks() == 2);
    CHECK(placesOf(pedals) == upTo(2));
}

TEST_CASE("rig strip: a stretch of paths is one entry with its paths and routers", "[app][rig]") {
    // A pedal, then a split into two paths, each through a block, into a mix,
    // then the amp and a cabinet.
    const Rig rig{.id = 1,
                  .name = "Paths",
                  .blocks = {blockOf(1, EffectKind::Overdrive), blockOf(2, EffectKind::Split),
                             blockOf(3, EffectKind::Delay, {port(2, 0, 0)}),
                             blockOf(4, EffectKind::Chorus, {port(2, 1, 0)}),
                             blockOf(5, EffectKind::Mix, {port(3, 0, 0), port(4, 0, 1)}),
                             blockOf(6, EffectKind::Amp), blockOf(7, EffectKind::Cabinet)},
                  .nextBlock = 8};
    const RigStrip strip = rigStrip(rig);
    CHECK(placesOf(strip) == upTo(7));
    CHECK(strip.of(StripSection::Pedals).size() == 2);
    const StripEntry& stretch = strip.of(StripSection::Pedals)[1];
    REQUIRE(stretch.parallel());
    CHECK(stretch.routers == std::vector<std::size_t>{1, 4});
    REQUIRE(stretch.paths.size() == 2);
    CHECK(stretch.paths[0] == std::vector<std::size_t>{2});
    CHECK(stretch.paths[1] == std::vector<std::size_t>{3});
    CHECK(stretch.first() == 1);
    CHECK(strip.of(StripSection::Amp).size() == 1);
    CHECK(strip.of(StripSection::Cabinet).size() == 1);
    // A stretch has no card of its own to put a block before but its first.
    CHECK(strip.placeOf(1)->entry == 1);
    CHECK_FALSE(strip.placeOf(2).has_value());
}

namespace {

template <typename Done>
bool settle(Done done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return done();
}

void pump(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}

QQuickItem* findItem(QQuickItem* item, const QString& name) {
    if (item == nullptr || item->objectName() == name) {
        return item;
    }
    for (QQuickItem* child : item->childItems()) {
        if (QQuickItem* found = findItem(child, name)) {
            return found;
        }
    }
    return nullptr;
}

class FakeDevice final : public ghostnote::audio::OutputDevice {
public:
    float play(double seconds) {
        if (source_ == nullptr) {
            return 0.0f;
        }
        auto frames = static_cast<std::size_t>(std::lround(seconds * rate_.load()));
        std::vector<float> left(256);
        std::vector<float> right(256);
        float peak = 0.0f;
        while (frames > 0) {
            const std::size_t count = std::min(frames, left.size());
            const auto started = std::chrono::steady_clock::now();
            source_->render(std::span(left.data(), count), std::span(right.data(), count));
            if (source_->wasActive()) {
                const auto elapsed = std::chrono::steady_clock::now() - started;
                timing_.record(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed),
                               rate_.load(), count);
            }
            for (const float sample : std::span(left).first(count)) {
                peak = std::max(peak, std::abs(sample));
            }
            frames -= count;
        }
        return peak;
    }

    std::expected<void, std::string>
    open(const ghostnote::audio::OutputDeviceChoice& device) override {
        const std::scoped_lock lock(mutex_);
        rate_.store(48000.0);
        timing_.setFormat(48000.0, 256);
        name_ = device.isDefault() ? std::string("Default") : device.name;
        open_ = true;
        return {};
    }
    std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override {
        return open_ ? "Fake / " + name_ : std::string();
    }
    [[nodiscard]] double sampleRate() const override { return open_ ? rate_.load() : 0.0; }
    void setSource(ghostnote::audio::AudioSource* source) override { source_ = source; }
    void playTone(double, double) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override {
        return timing_.snapshot();
    }
    void resetBlockTiming() noexcept override {
        timing_.reset();
        if (open_) {
            timing_.setFormat(rate_.load(), 256);
        }
    }

private:
    mutable std::mutex mutex_;
    std::atomic<double> rate_{48000.0};
    std::string name_;
    bool open_ = false;
    ghostnote::audio::AudioSource* source_ = nullptr;
    ghostnote::audio::BlockTimer timing_;
};

class ScaledSound final : public ghostnote::audio::WrappedSound {
public:
    ScaledSound(std::unique_ptr<ghostnote::audio::TrackSound> inner, float factor)
        : WrappedSound(std::move(inner)), factor_(factor) {}
    void render(std::span<float> out) noexcept override {
        std::vector<float> own(out.size(), 0.0f);
        inner().render(own);
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i] += factor_ * own[i];
        }
    }
    [[nodiscard]] bool stereo() const noexcept override { return false; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        ghostnote::audio::renderInMiddle(*this, left, right);
    }

private:
    float factor_;
};

class ScaledBank final : public ghostnote::audio::SoundBank {
public:
    explicit ScaledBank(float factor) : factor_(factor) {}
    [[nodiscard]] std::unique_ptr<ghostnote::audio::TrackSound>
    make(const ghostnote::core::Instrument& instrument, double rate, bool driven) const override {
        return std::make_unique<ScaledSound>(
            ghostnote::audio::builtinBank()->make(instrument, rate, driven), factor_);
    }
    [[nodiscard]] ghostnote::audio::SoundChoice
    choose(const ghostnote::core::Instrument& instrument) const override {
        return {.name = ghostnote::audio::builtinBank()->choose(instrument).name,
                .sources = {this}};
    }

private:
    float factor_;
};

Rig gainRig(const std::string& name, double trimDb, double blockGainDb) {
    Rig held{.id = 1, .name = name, .trim = trimDb};
    Effect gain = Effect::of(EffectKind::Utility);
    gain.values[ghostnote::core::UtilityParameter::kGain] = blockGainDb;
    held.blocks.push_back(RigBlock{.id = 1, .effect = gain});
    held.nextBlock = 2;
    return held;
}

struct RigPaneHarness {
    std::unique_ptr<FakeDevice> made = std::make_unique<FakeDevice>();
    FakeDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    ::AudioController audio;
    ghostnote::app::RigEditor editor;
    QQmlEngine engine;
    QQuickWindow window;
    QStringList warnings;
    std::unique_ptr<QObject> paneObject;
    QQuickItem* pane = nullptr;

    explicit RigPaneHarness(float bankFactor, Rig held)
        : audio([this] { return std::move(made); }) {
        QObject::connect(
            &engine, &QQmlEngine::warnings, &engine, [this](const QList<QQmlError>& list) {
                for (const auto& error : list) {
                    if (!error.toString().contains(
                            QStringLiteral("The current style does not support customization"))) {
                        warnings.append(error.toString());
                    }
                }
            });
        audio.setSoundBank(std::make_shared<ScaledBank>(bankFactor));
        score.newSong(QStringLiteral("electric-guitar"));
        audio.setDocument(&score);
        REQUIRE(settle([this] { return !score.busy() && score.sequence() != nullptr; }));
        const auto before = score.sequence();
        score.typeDigit(5);
        REQUIRE(settle([this, &before] {
            return !score.busy() && score.sequence() != before &&
                   !score.sequence()->trackEvents(0).empty();
        }));
        editor.setDocument(&score);
        editor.setAudio(&audio);
        REQUIRE(editor.chooseRig(std::move(held)).has_value());
        REQUIRE(settle([this] { return !score.busy(); }));

        window.resize(960, 260);
        QQmlComponent component(&engine);
        component.loadFromModule("Ghostnote.App", "RigPane");
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        paneObject.reset(component.createWithInitialProperties(
            {{QStringLiteral("editor"), QVariant::fromValue(&editor)},
             {QStringLiteral("trackName"), QStringLiteral("Electric Guitar")},
             {QStringLiteral("width"), 960},
             {QStringLiteral("height"), 260}}));
        pane = qobject_cast<QQuickItem*>(paneObject.get());
        REQUIRE(pane != nullptr);
        pane->setParentItem(window.contentItem());
        window.show();
        REQUIRE(settle([this] { return editor.costs()->wanted(); }));
    }

    void startAndPlay(double seconds = 0.3, int pumpMs = 350) {
        audio.togglePlayback();
        REQUIRE(settle([this] { return !audio.openingDevice() && audio.playingSong(); }));
        audio.seek(0.0);
        device.play(seconds);
        pump(pumpMs);
    }

    void playAgain(double seconds = 0.3, int pumpMs = 350) {
        audio.seek(0.0);
        device.play(seconds);
        pump(pumpMs);
    }
};

} // namespace

TEST_CASE("RigPane: the snapshots take the room between the rig's name and its buttons",
          "[app][rig]") {
    Rig held = gainRig("Crunch", 0.0, 0.0);
    for (const char* name : {"Clean", "Lead", "Rhythm"}) {
        held.snapshots.push_back(
            {.slot = static_cast<std::uint8_t>(held.snapshots.size()), .name = name});
    }
    RigPaneHarness ui(1.0f, std::move(held));
    const auto* strip = findItem(ui.pane, QStringLiteral("snapshotStrip"));
    const auto* row = findItem(ui.pane, QStringLiteral("rigSnapshots"));
    REQUIRE(strip != nullptr);
    REQUIRE(row != nullptr);
    const QQuickItem* box = strip->parentItem();
    const QQuickItem* bar = row->parentItem();
    const auto hidden = [&] {
        return strip->property("contentWidth").toReal() - strip->width();
    };
    const auto middle = [&] {
        return box->mapToItem(bar, QPointF(box->width() / 2, 0)).x();
    };

    // With room, in the middle of the bar.
    REQUIRE(settle([&] { return hidden() <= 0.0; }));
    CHECK(std::abs(middle() - bar->width() / 2) < 1.0);

    // Without, off the middle but whole, and clear of the name.
    qreal width = ui.pane->width();
    while (width > 640.0 && std::abs(middle() - bar->width() / 2) < 1.0) {
        width -= 10.0;
        ui.pane->setWidth(width);
        pump(20);
        INFO("the panel " << width << " wide");
        REQUIRE(hidden() <= 0.0);
    }
    CHECK(width > 640.0);
    CHECK(middle() < bar->width() / 2);
    CHECK(box->mapToItem(bar, QPointF()).x() > 60.0);
    CHECK(ui.warnings.join(QLatin1Char('\n')).toStdString().empty());
}

TEST_CASE("RigPane shows matched level, mismatch reason and input clip across strip and board",
          "[app][rig][level][clips]") {
    SECTION("Matched instrument level updates live during playback in both strip and board") {
        RigPaneHarness ui(1.0f, gainRig("Open", 0.0, 0.0));
        ui.startAndPlay();
        REQUIRE(settle([&] {
            ui.playAgain(0.2, 260);
            return ui.editor.costs()->levelText().startsWith(QStringLiteral("Level in: "));
        }));
        CHECK(ui.editor.costs()->levelWhy().isEmpty());
        CHECK(ui.editor.costs()->levelTip().contains(QStringLiteral("matched")));

        auto* stripLevel = findItem(ui.pane, QStringLiteral("rigLevelText"));
        auto* stripWhy = findItem(ui.pane, QStringLiteral("rigLevelWhy"));
        auto* stripClip = findItem(ui.pane, QStringLiteral("rigInputClip"));
        REQUIRE(stripLevel != nullptr);
        REQUIRE(stripWhy != nullptr);
        REQUIRE(stripClip != nullptr);
        CHECK(stripLevel->isVisible());
        CHECK(stripLevel->property("text").toString().startsWith(QStringLiteral("Level in: ")));
        CHECK_FALSE(stripWhy->isVisible());
        CHECK_FALSE(stripClip->isVisible());

        ghostnote::app::AccessibleControls accessible;
        accessible.walk(ui.pane);
        INFO(accessible.problems().join(QLatin1Char('\n')).toStdString());
        CHECK(accessible.problems().isEmpty());

        const auto levelBefore = stripLevel->property("text").toString();
        ui.editor.setBoard(true);
        REQUIRE(settle(
            [&] { return findItem(ui.pane, QStringLiteral("rigBoardLevelText")) != nullptr; }));
        auto* boardLevel = findItem(ui.pane, QStringLiteral("rigBoardLevelText"));
        auto* boardWhy = findItem(ui.pane, QStringLiteral("rigBoardLevelWhy"));
        auto* boardCost = findItem(ui.pane, QStringLiteral("rigBoardCostText"));
        auto* boardClip = findItem(ui.pane, QStringLiteral("rigBoardInputClip"));
        REQUIRE(boardLevel != nullptr);
        REQUIRE(boardWhy != nullptr);
        CHECK(boardCost == nullptr);
        REQUIRE(boardClip != nullptr);
        CHECK(boardLevel->isVisible());
        CHECK(boardLevel->property("text").toString() == levelBefore);
        CHECK_FALSE(boardWhy->isVisible());
        CHECK_FALSE(boardClip->isVisible());

        accessible.walk(ui.pane);
        INFO(accessible.problems().join(QLatin1Char('\n')).toStdString());
        CHECK(accessible.problems().isEmpty());
        INFO(ui.warnings.join(QLatin1Char('\n')).toStdString());
        CHECK(ui.warnings.isEmpty());
    }

    SECTION("Probe limit and silent sound show their reasons in both strip and board") {
        RigPaneHarness faint(1.0e-3f, gainRig("Quiet", 0.0, 0.0));
        faint.startAndPlay();
        REQUIRE(settle([&] {
            faint.playAgain(0.2, 260);
            return !faint.editor.costs()->levelWhy().isEmpty();
        }));
        CHECK(faint.editor.costs()->levelText() == QStringLiteral("Level in: 30.0 dB"));
        CHECK(faint.editor.costs()->levelWhy() ==
              QStringLiteral("The instrument does not reach the level the amp was made for."));
        CHECK(faint.editor.costs()->levelTip().contains(QStringLiteral("30 dB limit")));

        auto* stripWhy = findItem(faint.pane, QStringLiteral("rigLevelWhy"));
        REQUIRE(stripWhy != nullptr);
        CHECK(stripWhy->isVisible());
        CHECK(stripWhy->property("text").toString() == faint.editor.costs()->levelWhy());

        faint.editor.setBoard(true);
        REQUIRE(settle(
            [&] { return findItem(faint.pane, QStringLiteral("rigBoardLevelWhy")) != nullptr; }));
        auto* boardLevel = findItem(faint.pane, QStringLiteral("rigBoardLevelText"));
        auto* boardWhy = findItem(faint.pane, QStringLiteral("rigBoardLevelWhy"));
        REQUIRE(boardLevel != nullptr);
        REQUIRE(boardWhy != nullptr);
        CHECK(boardLevel->property("text").toString() == QStringLiteral("Level in: 30.0 dB"));
        CHECK(boardWhy->isVisible());
        CHECK(boardWhy->property("text").toString() == faint.editor.costs()->levelWhy());

        RigPaneHarness silent(0.0f, gainRig("Silent", 0.0, 0.0));
        silent.startAndPlay();
        REQUIRE(settle([&] {
            silent.playAgain(0.2, 260);
            return silent.editor.costs()->levelText() == QStringLiteral("Level in: silent");
        }));
        CHECK(silent.editor.costs()->levelWhy() ==
              QStringLiteral("The track's sound is silent, so there is no level to set."));
        auto* silentStripWhy = findItem(silent.pane, QStringLiteral("rigLevelWhy"));
        REQUIRE(silentStripWhy != nullptr);
        CHECK(silentStripWhy->isVisible());
        CHECK(silentStripWhy->property("text").toString() == silent.editor.costs()->levelWhy());
    }

    SECTION("Input and block clip lights appear and clear in strip, board and keyboard button") {
        RigPaneHarness hot(1.0f, gainRig("Hot", 24.0, 24.0));
        hot.startAndPlay();
        REQUIRE(settle([&] {
            hot.playAgain(0.3, 260);
            return hot.editor.costs()->inputClipped() && hot.editor.costs()->anyClipped();
        }));

        auto* stripInputClip = findItem(hot.pane, QStringLiteral("rigInputClip"));
        auto* clearButton = findItem(hot.pane, QStringLiteral("rigClearClips"));
        REQUIRE(stripInputClip != nullptr);
        REQUIRE(clearButton != nullptr);
        CHECK(stripInputClip->isVisible());
        CHECK(clearButton->isVisible());
        CHECK(clearButton->activeFocusOnTab());
        CHECK(clearButton->property("text").toString() == QStringLiteral("Clear clips"));

        ghostnote::app::AccessibleControls accessible;
        accessible.walk(hot.pane);
        INFO(accessible.problems().join(QLatin1Char('\n')).toStdString());
        CHECK(accessible.problems().isEmpty());

        // Clicking the input clip light clears only the input clip.
        QMetaObject::invokeMethod(stripInputClip, "cleared");
        QCoreApplication::processEvents();
        CHECK_FALSE(hot.editor.costs()->inputClipped());
        CHECK_FALSE(stripInputClip->isVisible());
        CHECK(hot.editor.costs()->anyClipped());
        CHECK(clearButton->isVisible());

        // Clip again, then inspect and clear on the board.
        REQUIRE(settle([&] {
            hot.playAgain(0.3, 260);
            return hot.editor.costs()->inputClipped();
        }));
        hot.editor.setBoard(true);
        REQUIRE(settle(
            [&] { return findItem(hot.pane, QStringLiteral("rigBoardInputClip")) != nullptr; }));
        auto* boardInputClip = findItem(hot.pane, QStringLiteral("rigBoardInputClip"));
        auto* boardModel =
            hot.pane->findChild<ghostnote::app::RigBoardModel*>(QStringLiteral("rigBoardModel"));
        REQUIRE(boardInputClip != nullptr);
        REQUIRE(boardModel != nullptr);
        CHECK(boardInputClip->isVisible());
        CHECK(boardModel->data(boardModel->index(0), ghostnote::app::RigBoardModel::ClippedRole)
                  .toBool());
        CHECK(boardModel->data(boardModel->index(0), ghostnote::app::RigBoardModel::ClipTipRole)
                  .toString()
                  .contains(QStringLiteral("Lower the trim")));

        accessible.walk(hot.pane);
        INFO(accessible.problems().join(QLatin1Char('\n')).toStdString());
        CHECK(accessible.problems().isEmpty());

        QMetaObject::invokeMethod(boardInputClip, "cleared");
        QCoreApplication::processEvents();
        CHECK_FALSE(hot.editor.costs()->inputClipped());
        CHECK_FALSE(boardInputClip->isVisible());

        // The keyboard-reachable Clear clips button clears every remaining light.
        hot.audio.togglePlayback();
        REQUIRE(settle([&] { return !hot.audio.playingSong(); }));
        QMetaObject::invokeMethod(clearButton, "click");
        QCoreApplication::processEvents();
        CHECK_FALSE(hot.editor.costs()->anyClipped());
        CHECK_FALSE(clearButton->isVisible());
    }
}
