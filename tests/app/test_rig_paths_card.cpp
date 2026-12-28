// SPDX-License-Identifier: AGPL-3.0-or-later
// A parallel path's cost shown when it is made (docs/roadmap.md, Milestone 9;
// ADR-0441, section 8): RigPathsCard and RigMiniCard display each block's
// predicted and measured cost while wanted, hide costs when not wanted or
// bypassed, and load with zero QML warnings and valid accessibility roles.
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "rig_costs.hpp"
#include "rig_editor.hpp"
#include "score_document.hpp"
#include "settle.hpp"
#include "window.hpp"
#include <QAccessible>
#include <QAccessibleInterface>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QList>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QWheelEvent>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace {

namespace core = ghostnote::core;
using ghostnote::app::RigCosts;
using ghostnote::app::RigEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::findItem;
using ghostnote::app::testing::settle;
using ghostnote::audio::OutputDeviceChoice;
using ghostnote::audio::OutputDeviceInfo;

void pump(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QCoreApplication::processEvents();
    }
}

class FakeDevice final : public ghostnote::audio::OutputDevice {
public:
    float play(double seconds) {
        if (source_ == nullptr) {
            return 0.0f;
        }
        auto frames = static_cast<std::size_t>(std::lround(seconds * rate_));
        std::vector<float> left(256);
        std::vector<float> right(256);
        float peak = 0.0f;
        while (frames > 0) {
            const std::size_t count = std::min(frames, left.size());
            source_->render(std::span(left.data(), count), std::span(right.data(), count));
            for (const float sample : std::span(left).first(count)) {
                peak = std::max(peak, std::abs(sample));
            }
            frames -= count;
        }
        return peak;
    }

    std::expected<void, std::string> open(const OutputDeviceChoice& device) override {
        static_cast<void>(device);
        open_ = true;
        return {};
    }
    std::vector<OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override {
        return open_ ? std::string("Fake") : std::string();
    }
    [[nodiscard]] double sampleRate() const override { return open_ ? rate_ : 0.0; }
    void setSource(ghostnote::audio::AudioSource* source) override { source_ = source; }
    void playTone(double, double) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}

private:
    double rate_ = 48000.0;
    bool open_ = false;
    ghostnote::audio::AudioSource* source_ = nullptr;
};

QList<QQuickItem*> findItems(QQuickItem* root, const QString& name) {
    QList<QQuickItem*> matches;
    if (root == nullptr) {
        return matches;
    }
    if (root->objectName() == name) {
        matches.push_back(root);
    }
    for (QQuickItem* child : root->childItems()) {
        matches.append(findItems(child, name));
    }
    return matches;
}

QString blockNameOf(QQuickItem* miniCard) {
    const QVariant blockVar = miniCard->property("block");
    return blockVar.toMap().value(QStringLiteral("name")).toString();
}

int blockRowOf(QQuickItem* miniCard) {
    const QVariant blockVar = miniCard->property("block");
    return blockVar.toMap().value(QStringLiteral("row"), -1).toInt();
}

QQuickItem* miniCardForName(QQuickItem* pathsCard, const QString& name) {
    for (QQuickItem* card : findItems(pathsCard, QStringLiteral("rigMiniCard"))) {
        if (blockNameOf(card) == name) {
            return card;
        }
    }
    return nullptr;
}

QQuickItem* costLabelOf(QQuickItem* miniCard) {
    return findItem(miniCard, QStringLiteral("rigMiniCost"));
}

QStringList filteredWarnings(const QList<QQmlError>& warnings) {
    QStringList out;
    for (const QQmlError& err : warnings) {
        const QString text = err.toString();
        if (!text.contains(QStringLiteral("The current style does not support customization"))) {
            out.append(text);
        }
    }
    return out;
}

struct StripHarness {
    std::unique_ptr<FakeDevice> owned = std::make_unique<FakeDevice>();
    FakeDevice& device = *owned;
    ScoreDocument score;
    AudioController audio;
    RigEditor editor;
    QQmlEngine engine;
    QList<QQmlError> qmlWarnings;
    QQuickWindow window;
    std::unique_ptr<QObject> stripObj;
    QQuickItem* strip = nullptr;

    StripHarness() : audio([this] { return std::move(owned); }) {
        QObject::connect(
            &engine, &QQmlEngine::warnings, &engine,
            [this](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });
        score.newSong(QStringLiteral("electric-guitar"));
        REQUIRE(settle([this] { return !score.busy() && score.sequence() != nullptr; }));
        const auto before = score.sequence();
        score.typeDigit(5);
        REQUIRE(settle([this, &before] {
            return !score.busy() && score.sequence() != before &&
                   !score.sequence()->trackEvents(0).empty();
        }));
        audio.setDocument(&score);
        editor.setDocument(&score);
        editor.setAudio(&audio);

        // Start with a linear rig in Pedals: Overdrive, Reverb.
        core::Rig rig{.id = 1, .name = "Linear"};
        rig.blocks = {
            core::RigBlock{.id = 1, .effect = core::Effect::of(core::EffectKind::Overdrive)},
            core::RigBlock{.id = 2, .effect = core::Effect::of(core::EffectKind::Reverb)}};
        rig.nextBlock = 3;
        REQUIRE(editor.chooseRig(std::move(rig)).has_value());
        REQUIRE(settle([this] { return !score.busy(); }));

        window.resize(960, 320);
        window.show();
        QQmlComponent comp(&engine);
        comp.loadFromModule("Ghostnote.App", "RigStrip");
        INFO(comp.errorString().toStdString());
        REQUIRE(comp.isReady());
        stripObj.reset(comp.createWithInitialProperties(
            {{QStringLiteral("editor"), QVariant::fromValue(&editor)},
             {QStringLiteral("width"), 960.0},
             {QStringLiteral("height"), 320.0}}));
        strip = qobject_cast<QQuickItem*>(stripObj.get());
        REQUIRE(strip != nullptr);
        strip->setParentItem(window.contentItem());
        QCoreApplication::processEvents();
    }

    ~StripHarness() {
        editor.costs()->setWanted(false);
        stripObj.reset();
    }
};

} // namespace

TEST_CASE("Rig strip: a swipe that is mostly down scrolls by all of it", "[app][rig][qml]") {
    StripHarness h;
    h.strip->setWidth(320.0);
    QQuickItem* const cards = findItem(h.strip, QStringLiteral("rigCards"));
    REQUIRE(cards != nullptr);
    REQUIRE(settle([&] { return cards->property("contentWidth").toReal() > 420.0; }));
    REQUIRE(cards->property("contentX").toReal() == 0.0);
    const QPointF edge = cards->mapToScene(QPointF(3, 3)); // beside the cards, on no knob
    QWheelEvent wheel(edge, edge, QPoint(), QPoint(-8, -120), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&h.window, &wheel);
    CHECK(cards->property("contentX").toReal() == 60.0);
}

TEST_CASE("Rig paths card: shows parallel path costs when made and hides when unwanted or bypassed",
          "[app][rig][costs][qml]") {
    StripHarness h;
    REQUIRE(findItem(h.strip, QStringLiteral("rigPathsCard")) == nullptr);

    // Make a parallel path around Reverb: RigStrip loads RigPathsCard at once.
    const core::Rig& before = h.score.song()->track(0).rigs().front();
    REQUIRE(h.score.executeEdit(
        core::addRigPath(*h.score.song(), 0, before.id, before.blocks[1].id, before.blocks[1].id)));
    REQUIRE(settle([&] { return !h.score.busy(); }));

    QQuickItem* pathsCard = nullptr;
    REQUIRE(settle([&] {
        pathsCard = findItem(h.strip, QStringLiteral("rigPathsCard"));
        return pathsCard != nullptr &&
               findItems(pathsCard, QStringLiteral("rigMiniCard")).size() == 3;
    }));

    // Hidden / unwanted costs: nothing shown on any mini card.
    REQUIRE_FALSE(h.editor.costs()->wanted());
    for (QQuickItem* card : findItems(pathsCard, QStringLiteral("rigMiniCard"))) {
        QQuickItem* cost = costLabelOf(card);
        REQUIRE(cost != nullptr);
        CHECK_FALSE(cost->isVisible());
        CHECK(cost->property("text").toString().isEmpty());
    }

    // Wanted while stopped: predicted costs appear on routers and path blocks.
    h.editor.costs()->setWanted(true);
    QCoreApplication::processEvents();
    REQUIRE(h.editor.costs()->source() == RigCosts::Source::Predicted);

    QQuickItem* reverbCard = miniCardForName(pathsCard, QStringLiteral("Reverb"));
    QQuickItem* splitCard = miniCardForName(pathsCard, QStringLiteral("Split"));
    QQuickItem* mixCard = miniCardForName(pathsCard, QStringLiteral("Mix"));
    REQUIRE(reverbCard != nullptr);
    REQUIRE(splitCard != nullptr);
    REQUIRE(mixCard != nullptr);

    QQuickItem* reverbCost = costLabelOf(reverbCard);
    QQuickItem* splitCost = costLabelOf(splitCard);
    QQuickItem* mixCost = costLabelOf(mixCard);
    REQUIRE(reverbCost != nullptr);
    REQUIRE(splitCost != nullptr);
    REQUIRE(mixCost != nullptr);
    CHECK(reverbCost->isVisible());
    CHECK(reverbCost->property("text").toString() == QStringLiteral("Not timed yet"));
    CHECK(splitCost->isVisible());
    CHECK(splitCost->property("text").toString() == QStringLiteral("light"));
    CHECK(mixCost->isVisible());
    CHECK(mixCost->property("text").toString() == QStringLiteral("light"));
    CHECK(reverbCard->property("activeFocusOnTab").toBool());
    QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(reverbCard);
    REQUIRE(iface != nullptr);
    CHECK(iface->text(QAccessible::Name).contains(QStringLiteral("Reverb")));
    CHECK(iface->text(QAccessible::Description) == QStringLiteral("Not timed yet"));
    ghostnote::app::AccessibleControls controls;
    controls.walk(h.window.contentItem());
    CHECK(controls.problems().isEmpty());

    // Bypassing the pedal on the parallel path hides its cost; un-bypassing restores it.
    const int reverbRow = blockRowOf(reverbCard);
    const int reverbId =
        reverbCard->property("block").toMap().value(QStringLiteral("effectId")).toInt();
    REQUIRE(reverbRow >= 0);
    REQUIRE(reverbId > 0);
    h.editor.setBypassed(reverbRow, true);
    QCoreApplication::processEvents();
    reverbCard = miniCardForName(pathsCard, QStringLiteral("Reverb"));
    REQUIRE(reverbCard != nullptr);
    reverbCost = costLabelOf(reverbCard);
    REQUIRE(reverbCost != nullptr);
    CHECK_FALSE(reverbCost->isVisible());
    CHECK(reverbCost->property("text").toString().isEmpty());

    h.editor.setBypassed(reverbRow, false);
    QCoreApplication::processEvents();
    reverbCard = miniCardForName(pathsCard, QStringLiteral("Reverb"));
    REQUIRE(reverbCard != nullptr);
    reverbCost = costLabelOf(reverbCard);
    REQUIRE(reverbCost != nullptr);
    CHECK(reverbCost->isVisible());
    CHECK_FALSE(reverbCost->property("text").toString().isEmpty());

    // Playing switches to measured costs on the parallel path.
    h.audio.togglePlayback();
    REQUIRE(settle([&] { return h.audio.playingSong(); }));
    REQUIRE(settle([&] {
        h.audio.seek(0.0);
        h.device.play(0.3);
        pump(300);
        return h.editor.costs()->source() == RigCosts::Source::Measured;
    }));
    reverbCard = miniCardForName(pathsCard, QStringLiteral("Reverb"));
    REQUIRE(reverbCard != nullptr);
    reverbCost = costLabelOf(reverbCard);
    REQUIRE(reverbCost != nullptr);
    CHECK(reverbCost->isVisible());
    CHECK_FALSE(reverbCost->property("text").toString().contains(QStringLiteral("about")));
    CHECK_FALSE(reverbCost->property("text").toString().isEmpty());

    // Opening a block folds the strip into viewing chips, hiding cost labels.
    h.editor.setOpenId(reverbId);
    QCoreApplication::processEvents();
    for (QQuickItem* cost : findItems(pathsCard, QStringLiteral("rigMiniCost"))) {
        CHECK_FALSE(cost->isVisible());
    }

    const QStringList warnings = filteredWarnings(h.qmlWarnings);
    INFO(warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(warnings.isEmpty());
}
