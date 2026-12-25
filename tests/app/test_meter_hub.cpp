// SPDX-License-Identifier: AGPL-3.0-or-later
// The window's meters (ADR-0413, section 4): one meter a point however many
// displays show it, read on a timer that runs only while the song plays or a
// tail sounds, and displays that ask for their point only while they show.
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "audio_controller.hpp"
#include "compressor_editor.hpp"
#include "compressor_items.hpp"
#include "effect_chain_editor.hpp"
#include "eq_items.hpp"
#include "limiter_items.hpp"
#include "meter_bars_item.hpp"
#include "meter_hub.hpp"
#include "multiband_editor.hpp"
#include "multiband_items.hpp"
#include "score_document.hpp"
#include "transient_editor.hpp"
#include "transient_items.hpp"
#include "utility_items.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQuickItem>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using ghostnote::app::LevelMeterItem;
using ghostnote::app::MeterHub;
using ghostnote::app::meterPointOf;
using ghostnote::app::ReductionMeterItem;
using ghostnote::audio::MeterPoint;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

// A device that plays its source only when told to, as the audio thread
// would, a block at a time.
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
    [[nodiscard]] const ghostnote::audio::AudioSource* source() const { return source_; }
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

// A song with a note on its first track, a transport on it and the hub.
struct Rig {
    std::unique_ptr<StillDevice> made = std::make_unique<StillDevice>();
    StillDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    AudioController audio;
    MeterHub hub;

    Rig() : audio([this] { return std::move(made); }) {
        score.newSong(QStringLiteral("electric-guitar"));
        audio.setDocument(&score);
        hub.setTransport(&audio);
    }

    bool typeANote() {
        if (!settle([this] { return !score.busy() && score.sequence() != nullptr; })) {
            return false;
        }
        const auto before = score.sequence();
        score.typeDigit(5);
        return settle([this, &before] {
            return !score.busy() && score.sequence() != before &&
                   !score.sequence()->trackEvents(0).empty();
        });
    }
    bool plays() {
        audio.togglePlayback();
        return settle([this] { return audio.playingSong(); });
    }
    // Plays a tick's worth of sound, then reads it as the timer would.
    void tick(double seconds = 0.034) {
        device.play(seconds);
        QCoreApplication::processEvents();
        hub.tick();
    }
};

double loudest(const ghostnote::app::MeterLevels* levels) {
    return levels != nullptr ? std::max(levels->reading.peak, levels->reading.truePeak) : -HUGE_VAL;
}

} // namespace

TEST_CASE("Meter hub: a point as the window writes it", "[app][meters]") {
    CHECK(meterPointOf(QStringLiteral("master")) == MeterPoint::master());
    CHECK(meterPointOf(QStringLiteral("reverb")) ==
          MeterPoint::ofBus(ghostnote::core::Bus::Reverb));
    CHECK(meterPointOf(QStringLiteral("delay")) == MeterPoint::ofBus(ghostnote::core::Bus::Delay));
    CHECK(meterPointOf(QStringLiteral("track:3")) == MeterPoint::ofTrack(3));
    CHECK(meterPointOf(QStringLiteral("track:3:before:1")) ==
          MeterPoint::before(ghostnote::core::ChainPlace::ofTrack(3), 1));
    CHECK(meterPointOf(QStringLiteral("master:after:%1").arg(ghostnote::core::kMaxEffectId)) ==
          MeterPoint::after(ghostnote::core::ChainPlace::ofBus(ghostnote::core::Bus::Master),
                            ghostnote::core::kMaxEffectId));
    CHECK_FALSE(meterPointOf(QStringLiteral("track:-1")).has_value());
    CHECK_FALSE(meterPointOf(QStringLiteral("track:")).has_value());
    CHECK_FALSE(meterPointOf(QString()).has_value());
    CHECK_FALSE(meterPointOf(QStringLiteral("tracks")).has_value());
    CHECK_FALSE(meterPointOf(QStringLiteral("0")).has_value());
    CHECK_FALSE(meterPointOf(QStringLiteral("0:before:1")).has_value());
    CHECK_FALSE(meterPointOf(QStringLiteral("track:3:before:0")).has_value());
    CHECK_FALSE(meterPointOf(QStringLiteral("track:3:before:%1")
                                 .arg(static_cast<qulonglong>(ghostnote::core::kMaxEffectId) + 1))
                    .has_value());
    CHECK_FALSE(meterPointOf(QStringLiteral("master:")).has_value());
    CHECK_FALSE(meterPointOf(QStringLiteral("track:3:before:1:extra")).has_value());
    // In a rig of a track (ADR-0448), never taken for an effect of its chain.
    CHECK(meterPointOf(QStringLiteral("track:3:rig:2:in")) == MeterPoint::rigInput(3, 2));
    CHECK(meterPointOf(QStringLiteral("track:3:rig:2:out")) == MeterPoint::rigOutput(3, 2));
    CHECK(meterPointOf(QStringLiteral("track:3:rig:2:before:7")) ==
          MeterPoint::beforeBlock(3, 2, 7));
    CHECK(meterPointOf(QStringLiteral("track:3:rig:2:after:7")) == MeterPoint::afterBlock(3, 2, 7));
    for (const char* wrong : {"track:3:rig", "track:3:rig:2", "track:3:rig:0:in",
                              "track:3:rig:2:before", "track:3:rig:2:in:7", "track:3:rig:2:after:0",
                              "track:3:rig:2:inside:7", "master:rig:2:in", "rig:2:in"}) {
        CAPTURE(wrong);
        CHECK_FALSE(meterPointOf(QString::fromLatin1(wrong)).has_value());
    }
}

TEST_CASE("Meter hub: one meter a point however many ask, let go with the last", "[app][meters]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    // Paused: the points are counted, but nothing is read and no meter is
    // held, so the audio thread copies nothing.
    rig.hub.ask(MeterPoint::master());
    rig.hub.ask(MeterPoint::master());
    rig.hub.ask(MeterPoint::ofTrack(0));
    CHECK(rig.hub.asked() == 2);
    CHECK(rig.hub.askers(MeterPoint::master()) == 2);
    CHECK(rig.hub.askers(MeterPoint::ofTrack(0)) == 1);
    CHECK_FALSE(rig.hub.running());
    CHECK(rig.hub.meters() == 0);

    // Playing, a meter a point: two, not three.
    REQUIRE(rig.plays());
    CHECK(rig.hub.running());
    CHECK(rig.hub.meters() == 2);
    rig.tick();
    rig.tick();
    const auto* master = rig.hub.levels(MeterPoint::master());
    REQUIRE(master != nullptr);
    CHECK(master->live);
    CHECK(master->reading.frames > 0);

    // One of the master's two displays goes: its meter stays; the second
    // goes, and the meter with it.
    rig.hub.letGo(MeterPoint::master());
    CHECK(rig.hub.askers(MeterPoint::master()) == 1);
    CHECK(rig.hub.meters() == 2);
    rig.hub.letGo(MeterPoint::master());
    CHECK(rig.hub.asked() == 1);
    CHECK(rig.hub.levels(MeterPoint::master()) == nullptr);
    CHECK(rig.hub.meters() == 1);
    // A point let go that nobody asked for changes nothing.
    rig.hub.letGo(MeterPoint::master());
    CHECK(rig.hub.asked() == 1);

    // The last let go: no point, no timer, though the song plays.
    rig.hub.letGo(MeterPoint::ofTrack(0));
    CHECK(rig.hub.asked() == 0);
    CHECK(rig.hub.meters() == 0);
    CHECK_FALSE(rig.hub.running());
    CHECK(rig.audio.playingSong());
}

TEST_CASE("Meter hub: paused, it reads the tail until silent, then stops", "[app][meters]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.hub.ask(MeterPoint::master());
    REQUIRE(rig.plays());
    REQUIRE(rig.hub.running());
    for (int i = 0; i < 6; ++i) {
        rig.tick();
    }
    CHECK(loudest(rig.hub.levels(MeterPoint::master())) > MeterHub::kSilence);

    // Paused: what still sounds is read, and once nothing does, the timer
    // stops and the meters go.
    rig.audio.togglePlayback();
    REQUIRE(settle([&rig] { return !rig.audio.playingSong(); }));
    bool stopped = false;
    for (int i = 0; i < 300 && !stopped; ++i) {
        rig.tick(0.05);
        stopped = !rig.hub.running();
    }
    CHECK(stopped);
    CHECK(rig.hub.meters() == 0);
    CHECK(rig.hub.asked() == 1);
    const auto* master = rig.hub.levels(MeterPoint::master());
    REQUIRE(master != nullptr);
    CHECK_FALSE(master->live);
    CHECK(loudest(master) <= MeterHub::kSilence);

    // Played again, it reads again, from a meter made anew.
    REQUIRE(rig.plays());
    CHECK(rig.hub.running());
    CHECK(rig.hub.meters() == 1);
    rig.tick();
    CHECK(rig.hub.levels(MeterPoint::master())->live);
    CHECK(rig.hub.longestTick().count() > 0);
}

TEST_CASE("Meter hub: the timer ticks thirty times a second while it runs", "[app][meters]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.hub.ask(MeterPoint::master());
    REQUIRE(rig.plays());
    int ticks = 0;
    QObject::connect(&rig.hub, &MeterHub::ticked, [&ticks] { ++ticks; });
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 400) {
        rig.device.play(0.005);
        QCoreApplication::processEvents();
    }
    // About twelve in 400 ms; the machine may be busy.
    CHECK(ticks >= 4);
    CHECK(ticks <= 14);
}

TEST_CASE("Meter hub: a gain reduction is named by its effect's identifier", "[app][meters]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&rig.score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    REQUIRE(chain.add(QStringLiteral("limiter")));
    chain.setValue(1, QStringLiteral("gain"), 24.0);
    chain.setValue(1, QStringLiteral("ceiling"), -24.0);
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    const auto utility = static_cast<ghostnote::core::EffectId>(
        chain.data(chain.index(0), ghostnote::app::EffectChainEditor::EffectIdRole).toInt());
    const auto limiter = static_cast<ghostnote::core::EffectId>(
        chain.data(chain.index(1), ghostnote::app::EffectChainEditor::EffectIdRole).toInt());
    REQUIRE(utility != limiter);

    rig.hub.ask(MeterPoint::ofTrack(0));
    REQUIRE(rig.plays());
    std::array<float, ghostnote::audio::kMeteredBands> bands{};
    bool reduced = false;
    for (int i = 0; i < 60 && !reduced; ++i) {
        rig.tick();
        const auto* levels = rig.hub.levels(MeterPoint::ofTrack(0));
        reduced = levels != nullptr && levels->reductionOf(limiter, bands) == 1 && bands[0] > 0.0f;
    }
    CHECK(reduced);
    const auto* levels = rig.hub.levels(MeterPoint::ofTrack(0));
    REQUIRE(levels != nullptr);
    CHECK(levels->reductionOf(utility, bands) == 1);
    CHECK(bands[0] == 0.0f);
    CHECK(levels->reductionOf(99, bands) == 0);
    CHECK(levels->reductionOf(0, bands) == 0);

    // The limiter moved first: its reduction follows it, not its place.
    // The song loads again with the chain in its new order; once it has,
    // played from its note again.
    chain.move(1, 0);
    bool loaded = false;
    for (int i = 0; i < 150 && !loaded; ++i) {
        rig.tick();
        const auto* moved = rig.hub.levels(MeterPoint::ofTrack(0));
        loaded = moved != nullptr && moved->ids[0] == limiter && moved->ids[1] == utility;
    }
    REQUIRE(loaded);
    rig.audio.seek(0.0);
    if (!rig.audio.playingSong()) {
        REQUIRE(rig.plays()); // it reached the song's end meanwhile
    }
    reduced = false;
    for (int i = 0; i < 30 && !reduced; ++i) {
        rig.tick();
        const auto* moved = rig.hub.levels(MeterPoint::ofTrack(0));
        reduced = moved->reductionOf(limiter, bands) == 1 && bands[0] > 0.0f &&
                  moved->reading.gainReduction[0] > 0.0f;
    }
    CHECK(reduced);
}

TEST_CASE("Meter hub: a gain reduction in a rig is named by its block's identifier",
          "[app][meters]") {
    namespace core = ghostnote::core;
    Rig rig;
    REQUIRE(rig.typeANote());
    const auto edit = [&rig](std::unique_ptr<core::Command> command) {
        REQUIRE(command != nullptr);
        REQUIRE(rig.score.executeEdit(std::move(command)));
    };
    const auto song = [&rig]() -> const core::Song& {
        return *rig.score.song();
    };
    const auto current = [&song]() -> const core::Rig& {
        return song().track(0).rigs().front();
    };
    edit(core::addRig(song(), 0, "Test"));
    const core::RigId id = current().id;
    edit(core::addRigBlock(song(), 0, id, core::EffectKind::Utility));
    edit(core::addRigBlock(song(), 0, id, core::EffectKind::Limiter));
    const core::RigBlockId utility = current().blocks[0].id;
    const core::RigBlockId limiter = current().blocks[1].id;
    edit(core::setRigBlockParameter(song(), 0, id, limiter, core::LimiterParameter::kGain, 24.0));
    edit(core::setRigBlockParameter(song(), 0, id, limiter, core::LimiterParameter::kCeiling,
                                    -24.0));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));

    const std::optional<MeterPoint> point =
        meterPointOf(QStringLiteral("track:0:rig:%1:out").arg(id));
    REQUIRE(point.has_value());
    rig.hub.ask(*point);
    REQUIRE(rig.plays());
    std::array<float, ghostnote::audio::kMeteredBands> bands{};
    bool reduced = false;
    for (int i = 0; i < 60 && !reduced; ++i) {
        rig.tick();
        const auto* levels = rig.hub.levels(*point);
        reduced = levels != nullptr && levels->reductionOf(limiter, bands) == 1 && bands[0] > 0.0f;
    }
    CHECK(reduced);
    const auto* levels = rig.hub.levels(*point);
    REQUIRE(levels != nullptr);
    CHECK(levels->reductionOf(utility, bands) == 1);
    CHECK(bands[0] == 0.0f);
    CHECK(levels->reductionOf(99, bands) == 0);
}

TEST_CASE("Meter hub: a display asks only while it shows, and a hidden one costs nothing",
          "[app][meters]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    QQuickWindow window;
    window.resize(200, 200);
    QQuickItem panel(window.contentItem());
    LevelMeterItem level(&panel);
    level.setSize({24, 120});
    level.setHub(&rig.hub);
    level.setPoint(QStringLiteral("master"));
    LevelMeterItem other(&panel);
    other.setHub(&rig.hub);
    other.setPoint(QStringLiteral("master"));
    ReductionMeterItem reduction(&panel);
    reduction.setHub(&rig.hub);
    reduction.setPoint(QStringLiteral("track:0"));

    // Not shown yet: nothing asked.
    CHECK_FALSE(level.asking());
    CHECK(rig.hub.asked() == 0);
    window.show();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));
    CHECK(level.asking());
    CHECK(rig.hub.asked() == 2);
    CHECK(rig.hub.askers(MeterPoint::master()) == 2);

    // Played, each display reads its point.
    REQUIRE(rig.plays());
    for (int i = 0; i < 6; ++i) {
        rig.tick();
    }
    CHECK(level.live());
    CHECK(level.values().peak > -60.0);
    CHECK(rig.hub.meters() == 2);

    // Its panel hidden: neither display asks; the hub lets every point go
    // and stops, though the song plays.
    panel.setVisible(false);
    CHECK_FALSE(level.asking());
    CHECK_FALSE(reduction.asking());
    CHECK(rig.hub.asked() == 0);
    CHECK(rig.hub.meters() == 0);
    CHECK_FALSE(rig.hub.running());
    panel.setVisible(true);
    CHECK(rig.hub.asked() == 2);
    CHECK(rig.hub.running());

    // Made inactive (a view folded), or another point: asked as it says.
    other.setActive(false);
    CHECK(rig.hub.askers(MeterPoint::master()) == 1);
    level.setPoint(QStringLiteral("reverb"));
    CHECK(rig.hub.askers(MeterPoint::master()) == 0);
    CHECK(rig.hub.askers(MeterPoint::ofBus(ghostnote::core::Bus::Reverb)) == 1);
    level.setPoint(QString());
    CHECK_FALSE(level.asking());

    // The window hidden: nothing asks.
    window.hide();
    REQUIRE(settle([&reduction] { return !reduction.asking(); }));
    CHECK(rig.hub.asked() == 0);
    CHECK_FALSE(rig.hub.running());
}

TEST_CASE("Meter hub: a display gone lets its point go", "[app][meters]") {
    Rig rig;
    QQuickWindow window;
    window.show();
    {
        LevelMeterItem level(window.contentItem());
        level.setHub(&rig.hub);
        level.setPoint(QStringLiteral("track:0"));
        REQUIRE(settle([&level] { return level.asking(); }));
        CHECK(rig.hub.asked() == 1);
    }
    CHECK(rig.hub.asked() == 0);
}

TEST_CASE("Meter hub: another player made for a new rate is read in its place", "[app][meters]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.hub.ask(MeterPoint::master());
    REQUIRE(rig.plays());
    rig.tick();
    const auto* before = rig.device.source();
    rig.device.rate = 44100.0;
    REQUIRE(settle([&rig, before] { return rig.device.source() != before; }));
    rig.audio.seek(0.0);
    CHECK(rig.hub.meters() == 1);
    bool read = false;
    for (int i = 0; i < 30 && !read; ++i) {
        rig.tick();
        read = loudest(rig.hub.levels(MeterPoint::master())) > MeterHub::kSilence;
    }
    CHECK(read);
}

TEST_CASE("Meter hub: a spectrum is worked out only while a spectrum display shows",
          "[app][meters][eq]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&rig.score);
    REQUIRE(chain.add(QStringLiteral("eq")));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    const auto id = static_cast<ghostnote::core::EffectId>(
        chain.data(chain.index(0), ghostnote::app::EffectChainEditor::EffectIdRole).toInt());
    const MeterPoint before = MeterPoint::before(ghostnote::core::ChainPlace::ofTrack(0), id);
    const MeterPoint after = MeterPoint::after(ghostnote::core::ChainPlace::ofTrack(0), id);
    CHECK(meterPointOf(QStringLiteral("track:0:before:%1").arg(id)) == before);
    CHECK(meterPointOf(QStringLiteral("track:0:after:%1").arg(id)) == after);
    CHECK_FALSE(meterPointOf(QStringLiteral("track:0:within:%1").arg(id)).has_value());
    CHECK_FALSE(meterPointOf(QStringLiteral("track:0:before:0")).has_value());

    QQuickWindow window;
    window.resize(300, 200);
    QQuickItem panel(window.contentItem());
    ghostnote::app::EqSpectrumItem spectrum(&panel);
    spectrum.setSize({300, 160});
    spectrum.setHub(&rig.hub);
    spectrum.setPoint(QStringLiteral("track:0:before:%1").arg(id));
    ghostnote::app::EqSpectrumItem later(&panel);
    later.setHub(&rig.hub);
    later.setPoint(QStringLiteral("track:0:after:%1").arg(id));
    LevelMeterItem level(&panel);
    level.setHub(&rig.hub);
    level.setPoint(QStringLiteral("master"));

    // Hidden: no spectrum asked for.
    CHECK(rig.hub.spectrumAskers(before) == 0);
    window.show();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));
    CHECK(spectrum.asking());
    CHECK(rig.hub.spectrumAskers(before) == 1);
    CHECK(rig.hub.spectrumAskers(after) == 1);
    CHECK(rig.hub.spectrumAskers(MeterPoint::master()) == 0);

    // Played: the spectra before and after the equaliser, and none for the
    // level, which does not ask for one.
    REQUIRE(rig.plays());
    bool heard = false;
    for (int i = 0; i < 30 && !heard; ++i) {
        rig.tick();
        heard = std::ranges::any_of(
            spectrum.shown(), [](float db) { return db > ghostnote::app::EqSpectrumItem::kFloor; });
    }
    CHECK(heard);
    const auto* inside = rig.hub.levels(before);
    REQUIRE(inside != nullptr);
    CHECK(inside->spectral);
    const auto* master = rig.hub.levels(MeterPoint::master());
    REQUIRE(master != nullptr);
    CHECK_FALSE(master->spectral);

    // Its panel hidden: no spectrum asked for, though the song plays.
    panel.setVisible(false);
    CHECK(rig.hub.spectrumAskers(before) == 0);
    CHECK(rig.hub.spectrumAskers(after) == 0);
    CHECK(rig.hub.asked() == 0);
}

TEST_CASE("Meter hub: a compressor's history and curve read the points inside its chain",
          "[app][meters][compressor]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&rig.score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    chain.setOpenId(chain.currentId());
    const int id = chain.openId();
    REQUIRE(id > 0);
    ghostnote::app::CompressorEditor editor;
    editor.setEditor(&chain);
    REQUIRE(editor.active());

    QQuickWindow window;
    window.resize(400, 200);
    QQuickItem panel(window.contentItem());
    ghostnote::app::CompressorHistoryItem history(&panel);
    history.setSize({300, 160});
    history.setHub(&rig.hub);
    history.setPoint(QStringLiteral("track:0"));
    history.setBefore(QStringLiteral("track:0:before:%1").arg(id));
    history.setAfter(QStringLiteral("track:0:after:%1").arg(id));
    history.setEffectId(id);
    ghostnote::app::MeterAskItem askBefore(&panel);
    askBefore.setHub(&rig.hub);
    askBefore.setPoint(QStringLiteral("track:0:before:%1").arg(id));
    ghostnote::app::MeterAskItem askAfter(&panel);
    askAfter.setHub(&rig.hub);
    askAfter.setPoint(QStringLiteral("track:0:after:%1").arg(id));
    ghostnote::app::CompressorTransferItem transfer(&panel);
    transfer.setSize({160, 160});
    transfer.setEditor(&editor);
    transfer.setHub(&rig.hub);
    transfer.setPoint(QStringLiteral("track:0:before:%1").arg(id));
    const MeterPoint before = MeterPoint::before(ghostnote::core::ChainPlace::ofTrack(0),
                                                 static_cast<ghostnote::core::EffectId>(id));
    const MeterPoint after = MeterPoint::after(ghostnote::core::ChainPlace::ofTrack(0),
                                               static_cast<ghostnote::core::EffectId>(id));

    // Hidden: nothing asked for, nothing held.
    CHECK(rig.hub.asked() == 0);
    window.show();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));
    // The points inside the chain and the chain's own, each asked once or
    // twice, no spectrum.
    CHECK(rig.hub.askers(before) == 2); // the history's ask and the transfer's
    CHECK(rig.hub.askers(after) == 1);
    CHECK(rig.hub.askers(MeterPoint::ofTrack(0)) == 1);
    CHECK(rig.hub.spectrumAskers(before) == 0);
    CHECK(history.history().size() == 0);
    // Until something plays, what it does to the example.
    history.setExample(&editor);
    CHECK(history.exampleShown());

    // Played, the history gathers a reading a tick and the dot finds a level.
    REQUIRE(rig.plays());
    for (int i = 0; i < 12; ++i) {
        rig.tick();
    }
    CHECK(history.history().size() > 0);
    CHECK_FALSE(history.exampleShown());
    bool in = false;
    for (std::size_t i = 0; i < history.history().size(); ++i) {
        in = in || history.history().at(i).input > -100.0f;
    }
    CHECK(in);
    // Its panel hidden: every point let go, the history kept.
    const std::size_t kept = history.history().size();
    panel.setVisible(false);
    CHECK(rig.hub.askers(before) == 0);
    CHECK(rig.hub.askers(after) == 0);
    CHECK(rig.hub.asked() == 0);
    CHECK(history.history().size() == kept);
}

TEST_CASE("Meter hub: a transient shaper's view has the followers run over the point before it",
          "[app][meters][transient-shaper]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&rig.score);
    REQUIRE(chain.add(QStringLiteral("transient-shaper")));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    chain.setOpenId(chain.currentId());
    const int id = chain.openId();
    REQUIRE(id > 0);
    chain.commit(static_cast<int>(ghostnote::core::TransientShaperParameter::kAttack), 9.0);
    ghostnote::app::TransientEditor shaper;
    shaper.setEditor(&chain);
    REQUIRE(shaper.active());

    QQuickWindow window;
    window.resize(400, 200);
    QQuickItem panel(window.contentItem());
    const QString before = QStringLiteral("track:0:before:%1").arg(id);
    ghostnote::app::TransientHistoryItem history(&panel);
    history.setSize({300, 160});
    history.setHub(&rig.hub);
    history.setPoint(before);
    history.setEditor(&shaper);
    ghostnote::app::TransientResponseItem response(&panel);
    response.setSize({160, 160});
    response.setHub(&rig.hub);
    response.setPoint(before);
    response.setEditor(&shaper);
    const MeterPoint point = MeterPoint::before(ghostnote::core::ChainPlace::ofTrack(0),
                                                static_cast<ghostnote::core::EffectId>(id));

    // Hidden: nothing asked for, nothing held.
    CHECK(rig.hub.asked() == 0);
    window.show();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));
    CHECK(rig.hub.askers(point) == 2);
    CHECK(history.history().size() == 0);

    // Played: the readings carry the followers, the history gathers a reading a
    // tick, and they were run with the shaper's values (the attack is 9 dB).
    REQUIRE(rig.plays());
    for (int i = 0; i < 12; ++i) {
        rig.tick();
    }
    const auto* levels = rig.hub.levels(point);
    REQUIRE(levels != nullptr);
    CHECK(levels->reading.followers.listening);
    CHECK(history.history().size() > 0);
    bool heard = false;
    for (std::size_t i = 0; i < history.history().size(); ++i) {
        heard = heard || history.history().at(i).fast > -100.0f;
    }
    CHECK(heard);
    // A value dragged changes what the meters run with, at the next tick.
    shaper.grab(ghostnote::app::TransientEditor::Attack);
    shaper.move(ghostnote::app::TransientEditor::Attack, 0.0, 0.5); // 0 dB
    rig.tick();
    shaper.cancel(ghostnote::app::TransientEditor::Attack);
    // Its panel hidden: every point let go, the history kept.
    const std::size_t kept = history.history().size();
    panel.setVisible(false);
    CHECK(rig.hub.askers(point) == 0);
    CHECK(rig.hub.asked() == 0);
    CHECK(history.history().size() == kept);
}

TEST_CASE("Meter hub: the limiter's numbers and the utility's correlation read their points",
          "[app][meters][limiter][utility]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&rig.score);
    REQUIRE(chain.add(QStringLiteral("limiter")));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    const int limiterId = chain.currentId();
    REQUIRE(chain.add(QStringLiteral("utility")));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    const int utilityId = chain.currentId();
    REQUIRE(limiterId > 0);
    REQUIRE(utilityId > 0);

    QQuickWindow window;
    window.resize(400, 200);
    QQuickItem panel(window.contentItem());
    ghostnote::app::MeterNumbersItem numbers(&panel);
    numbers.setHub(&rig.hub);
    numbers.setPoint(QStringLiteral("track:0:after:%1").arg(limiterId));
    ghostnote::app::UtilityCorrelationItem correlation(&panel);
    correlation.setSize({200, 20});
    correlation.setHub(&rig.hub);
    correlation.setPoint(QStringLiteral("track:0:after:%1").arg(utilityId));
    correlation.setBefore(QStringLiteral("track:0:before:%1").arg(utilityId));
    ghostnote::app::MeterAskItem askBefore(&panel);
    askBefore.setHub(&rig.hub);
    askBefore.setPoint(QStringLiteral("track:0:before:%1").arg(utilityId));
    const MeterPoint after = MeterPoint::after(ghostnote::core::ChainPlace::ofTrack(0),
                                               static_cast<ghostnote::core::EffectId>(limiterId));

    CHECK(rig.hub.asked() == 0);
    window.show();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));
    CHECK(rig.hub.askers(after) == 1);
    CHECK(std::isinf(numbers.peak()));

    REQUIRE(rig.plays());
    bool heard = false;
    for (int i = 0; i < 40 && !heard; ++i) {
        rig.tick(0.1);
        heard = std::isfinite(numbers.truePeak());
    }
    REQUIRE(heard);
    // The numbers are the point's own readings.
    const auto* levels = rig.hub.levels(after);
    REQUIRE(levels != nullptr);
    CHECK(numbers.truePeak() <= levels->reading.truePeakHeld + 1e-9);
    CHECK(numbers.peak() <= levels->reading.peakHeld + 1e-9);
    // The utility's: both correlations are read.
    CHECK(correlation.lit());
    CHECK(correlation.afterNow() >= -1.0);
    CHECK(correlation.afterNow() <= 1.0);
    // Hidden: every point let go.
    panel.setVisible(false);
    CHECK(rig.hub.asked() == 0);
}

TEST_CASE("Meter hub: a multiband's display draws the reduction the processor reports band by band",
          "[app][meters][multiband]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&rig.score);
    REQUIRE(chain.add(QStringLiteral("multiband")));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    const int id = chain.currentId();
    REQUIRE(id > 0);
    // Every band taking a lot off whatever it hears.
    chain.setValue(0, QStringLiteral("depth"), 100.0);
    for (const char* band : {"low", "mid", "high"}) {
        chain.setValue(0, QString::fromLatin1(band) + QStringLiteral("-threshold"), -60.0);
        chain.setValue(0, QString::fromLatin1(band) + QStringLiteral("-ratio"), 20.0);
    }
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    chain.setOpenId(id);
    ghostnote::app::MultibandEditor editor;
    editor.setEditor(&chain);
    REQUIRE(editor.active());

    QQuickWindow window;
    window.resize(400, 200);
    QQuickItem panel(window.contentItem());
    ghostnote::app::MultibandDisplayItem display(&panel);
    display.setSize({400, 200});
    display.setHub(&rig.hub);
    display.setPoint(QStringLiteral("track:0"));
    display.setEffectId(id);
    display.setEditor(&editor);
    window.show();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));
    CHECK(rig.hub.asked() == 1);

    REQUIRE(rig.plays());
    // The deepest each band went in what the hub read, and in what the display
    // showed: the same numbers, the display only letting them fall.
    std::array<float, ghostnote::audio::kMeteredBands> deepest{};
    std::array<float, ghostnote::audio::kMeteredBands> drawn{};
    for (int i = 0; i < 60; ++i) {
        rig.tick();
        const auto* levels = rig.hub.levels(MeterPoint::ofTrack(0));
        std::array<float, ghostnote::audio::kMeteredBands> taken{};
        if (levels != nullptr &&
            levels->reductionOf(static_cast<ghostnote::core::EffectId>(id), taken) == 3) {
            for (std::size_t b = 0; b < 3; ++b) {
                deepest[b] = std::max(deepest[b], taken[b]);
                drawn[b] = std::max(drawn[b],
                                    static_cast<float>(display.reductionOf(static_cast<int>(b))));
                CHECK(static_cast<float>(display.reductionOf(static_cast<int>(b))) >= taken[b]);
            }
        }
    }
    CHECK(*std::ranges::max_element(deepest) > 0.0f);
    for (std::size_t b = 0; b < 3; ++b) {
        CHECK(drawn[b] == deepest[b]);
    }
    CHECK(display.reductionOf(7) == 0.0);
    // Hidden: its point is let go and nothing is asked for.
    panel.setVisible(false);
    CHECK(rig.hub.asked() == 0);
}
