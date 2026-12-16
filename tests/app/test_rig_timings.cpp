// SPDX-License-Identifier: AGPL-3.0-or-later
// The timings the app keeps of a rig's kinds of block (ADR-0441, section 8):
// measured when nothing plays and nothing is pressed, one block at a time,
// given up when playback starts, kept with the machine's identity, read back,
// forgotten on another machine, and read with care when damaged. Each test
// gives the clock and the probe: nothing here times a block, or waits for 30
// seconds, or touches the settings of the person running it.
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "rig_timings.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace core = ghostnote::core;
namespace audio = ghostnote::audio;
using ghostnote::app::RigTimings;
using ghostnote::app::RigTimingsEnvironment;
using std::chrono::milliseconds;

constexpr double kRate = 48000.0;
constexpr auto kQuiet = milliseconds(30000);

// How long a test waits for something that must happen.
constexpr int kWaitMs = 5000;

template <typename Done>
bool settleWith(Done done, int ms = kWaitMs) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < ms) {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(milliseconds(1));
    }
    return done();
}

// Lets the event loop run for `ms` real milliseconds: for what must not happen.
void pumpFor(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(milliseconds(1));
    }
}

core::AssetRef captureFile(const std::string& name) {
    const std::string text = "capture " + name;
    return core::Asset::make(std::vector<std::uint8_t>(text.begin(), text.end()),
                             {.kind = core::AssetKind::Capture,
                              .extension = "nam",
                              .name = name,
                              .author = {},
                              .licence = {}});
}

core::RigBlock blockOf(core::RigBlockId id, core::EffectKind kind) {
    return core::RigBlock{.id = id, .effect = core::Effect::of(kind)};
}

// A rig of an amp, a reverb and a capture: four keys (the capture has two
// sizes), and a delay that costs nothing and has none.
core::Rig fourKeysRig() {
    core::Rig rig{.id = 1, .name = "Rig"};
    rig.blocks = {blockOf(1, core::EffectKind::Amp), blockOf(2, core::EffectKind::Reverb),
                  blockOf(3, core::EffectKind::Capture), blockOf(4, core::EffectKind::Delay)};
    rig.blocks[2].files = {captureFile("one")};
    rig.nextBlock = 5;
    return rig;
}

std::shared_ptr<const core::Song> songWith(std::vector<core::Rig> rigs) {
    auto song = std::make_shared<core::Song>();
    song->appendMeasures(1);
    song->addTrack(core::Track(
        "Guitar", core::Instrument{.kind = core::InstrumentKind::Fretted, .midiProgram = 25},
        {core::Staff{}}));
    if (!rigs.empty()) {
        song->setRigs(0, std::move(rigs));
    }
    return song;
}

// What a test gives in place of the machine: a clock it moves, and a probe
// that counts the blocks timed and says what each costs.
struct Machine {
    std::atomic<long long> now{0}; // ms
    std::atomic<int> probed{0};
    std::atomic<int> started{0};
    std::atomic<bool> fail{false};
    // While true the probe does not answer until it is told to stop.
    std::atomic<bool> hold{false};
    std::atomic<bool> gaveUp{false};
    std::mutex mutex;
    std::vector<std::string> seen; // the kinds timed, in order

    QTemporaryDir folder;
    QString settings = folder.filePath("settings.ini");
    std::string machine = "Test processor | 8 threads | 1.0 optimised";

    void advance(std::chrono::milliseconds by) { now += by.count(); }

    [[nodiscard]] RigTimingsEnvironment environment() {
        RigTimingsEnvironment env;
        env.enabled = true;
        env.clock = [this] {
            return std::chrono::steady_clock::time_point(milliseconds(now));
        };
        env.probe = [this](const core::RigBlock& block, double, audio::CaptureSize size,
                           const std::atomic<bool>& stop) -> std::optional<double> {
            ++started;
            if (hold) {
                while (!stop.load()) {
                    std::this_thread::sleep_for(milliseconds(1));
                }
                gaveUp = true;
                return std::nullopt;
            }
            ++probed;
            {
                const std::lock_guard lock(mutex);
                seen.push_back(std::string(core::nameOf(block.effect.kind)) +
                               (size == audio::CaptureSize::Full ? ":full" : ""));
            }
            if (fail) {
                return std::nullopt;
            }
            switch (block.effect.kind) {
            case core::EffectKind::Amp:
                return 0.003;
            case core::EffectKind::Reverb:
                return 0.005;
            default:
                return size == audio::CaptureSize::Full ? 0.05 : 0.02;
            }
        };
        env.machine = machine;
        env.settingsFile = settings;
        env.quiet = kQuiet;
        env.poll = milliseconds(2);
        env.watchInput = false;
        return env;
    }
};

// A rig that makes everything the probe times.
constexpr double kAll = 0.003 + 0.005 + 0.02;

} // namespace

TEST_CASE("Nothing is timed for a song with no rig, a device not known or a switched off object",
          "[app][rig][timings]") {
    Machine machine;
    RigTimings timings(machine.environment());
    timings.setSampleRate(kRate);
    timings.setSong(songWith({}));
    machine.advance(kQuiet * 2);
    pumpFor(60);
    CHECK(machine.started == 0);
    CHECK_FALSE(timings.pending());
    CHECK_FALSE(timings.measuring());

    // A rig, but no device yet.
    RigTimings noDevice(machine.environment());
    noDevice.setSong(songWith({fourKeysRig()}));
    machine.advance(kQuiet * 2);
    pumpFor(60);
    CHECK(machine.started == 0);
    CHECK_FALSE(noDevice.pending());

    // Not enabled (a check, a test that did not ask): neither read nor timed.
    RigTimingsEnvironment off = machine.environment();
    off.enabled = false;
    RigTimings disabled(off);
    disabled.setSampleRate(kRate);
    disabled.setSong(songWith({fourKeysRig()}));
    machine.advance(kQuiet * 2);
    pumpFor(60);
    CHECK(machine.started == 0);
    CHECK_FALSE(disabled.pending());
    CHECK(disabled.known() == 0);
    CHECK_FALSE(QFile::exists(machine.settings));
}

TEST_CASE("The kinds of block a rig uses are timed once the quiet has passed, one at a time",
          "[app][rig][timings]") {
    Machine machine;
    RigTimings timings(machine.environment());
    int told = 0;
    QObject::connect(&timings, &RigTimings::changed, [&told] { ++told; });
    const core::Rig rig = fourKeysRig();
    timings.setSampleRate(kRate);
    told = 0;
    timings.setSong(songWith({rig}));
    CHECK(timings.pending());
    CHECK(timings.predictedCost(rig).untimed);
    CHECK(timings.predictedCost(rig).share == 0.0);
    // Not yet: the window has not been quiet for 30 seconds.
    machine.advance(kQuiet - milliseconds(1));
    pumpFor(60);
    CHECK(machine.started == 0);
    machine.advance(milliseconds(1));
    REQUIRE(settleWith([&] { return !timings.pending(); }));
    // Amp, reverb, and the capture at both sizes; the delay has no key.
    CHECK(machine.probed == 4);
    CHECK(timings.known() == 4);
    CHECK(timings.measured() == 4);
    CHECK(told == 4);
    CHECK(std::ranges::count_if(
              machine.seen, [](const std::string& kind) { return kind.ends_with(":full"); }) == 1);
    const RigTimings::Cost light = timings.predictedCost(rig);
    CHECK_FALSE(light.untimed);
    CHECK(light.share == Catch::Approx(kAll));
    const std::vector<audio::CaptureSize> full{audio::CaptureSize::Light, audio::CaptureSize::Light,
                                               audio::CaptureSize::Full, audio::CaptureSize::Light};
    CHECK(timings.predictedCost(rig, full).share == Catch::Approx(0.003 + 0.005 + 0.05));
    // The players are handed the store as it is: the same figures.
    const std::shared_ptr<const audio::CostStore> store = timings.store();
    CHECK(store->get(audio::costKey(rig.blocks[0], kRate)).value_or(-1.0) == Catch::Approx(0.003));
    // Nothing is timed twice, and nothing more asked once all is known.
    machine.advance(kQuiet * 2);
    pumpFor(60);
    CHECK(machine.probed == 4);
}

TEST_CASE("Keys and buttons pressed put the wait off", "[app][rig][timings]") {
    Machine machine;
    RigTimings timings(machine.environment());
    timings.setSampleRate(kRate);
    timings.setSong(songWith({fourKeysRig()}));
    machine.advance(kQuiet - milliseconds(10));
    timings.noteInput();
    machine.advance(kQuiet - milliseconds(10));
    pumpFor(60);
    CHECK(machine.started == 0);
    machine.advance(milliseconds(10));
    REQUIRE(settleWith([&] { return machine.probed > 0; }));
}

TEST_CASE("A block being timed is given up the moment playback starts, and timing resumes after "
          "the quiet",
          "[app][rig][timings]") {
    Machine machine;
    RigTimings timings(machine.environment());
    timings.setSampleRate(kRate);
    timings.setSong(songWith({fourKeysRig()}));
    machine.hold = true; // the probe does not answer until it is told to stop
    machine.advance(kQuiet);
    REQUIRE(settleWith([&] { return machine.started == 1; }));
    CHECK(timings.measuring());
    // Play: the probe is told to stop, and nothing it measured is kept.
    timings.setBusy(true);
    REQUIRE(settleWith([&] { return machine.gaveUp.load() && !timings.measuring(); }));
    CHECK(timings.measured() == 0);
    CHECK(timings.known() == 0);
    // While it plays nothing starts, however long it takes.
    machine.hold = false;
    machine.advance(kQuiet * 3);
    pumpFor(60);
    CHECK(machine.started == 1);
    // Stopped: the quiet again, from that moment.
    timings.setBusy(false);
    machine.advance(kQuiet - milliseconds(1));
    pumpFor(60);
    CHECK(machine.started == 1);
    machine.advance(milliseconds(1));
    REQUIRE(settleWith([&] { return !timings.pending(); }));
    CHECK(timings.known() == 4);
}

TEST_CASE("Timings are kept in the settings and read back at the next start",
          "[app][rig][timings]") {
    Machine machine;
    const core::Rig rig = fourKeysRig();
    {
        RigTimings timings(machine.environment());
        timings.setSampleRate(kRate);
        timings.setSong(songWith({rig}));
        machine.advance(kQuiet);
        REQUIRE(settleWith([&] { return !timings.pending(); }));
    }
    REQUIRE(machine.probed == 4);
    // The next run knows them at once, and times nothing.
    RigTimings next(machine.environment());
    CHECK(next.known() == 4);
    CHECK_FALSE(next.predictedCost(rig).untimed);
    CHECK(next.predictedCost(rig).share == Catch::Approx(kAll));
    next.setSampleRate(kRate);
    next.setSong(songWith({rig}));
    machine.advance(kQuiet * 2);
    REQUIRE(settleWith([&] { return !next.pending(); }));
    CHECK(machine.probed == 4);
    CHECK(next.measured() == 0);
}

TEST_CASE("Timings of another machine or another build are forgotten", "[app][rig][timings]") {
    Machine machine;
    const core::Rig rig = fourKeysRig();
    {
        RigTimings timings(machine.environment());
        timings.setSampleRate(kRate);
        timings.setSong(songWith({rig}));
        machine.advance(kQuiet);
        REQUIRE(settleWith([&] { return !timings.pending(); }));
    }
    const std::string first = machine.machine;
    machine.machine = "Another processor | 16 threads | 1.0 optimised";
    {
        RigTimings other(machine.environment());
        CHECK(other.known() == 0);
        CHECK(other.predictedCost(rig).untimed);
    }
    // Forgotten for good: the first machine's figures are not brought back.
    machine.machine = first;
    RigTimings back(machine.environment());
    CHECK(back.known() == 0);
    // Another build of the same machine is another machine as well.
    machine.machine = "Test processor | 8 threads | 1.1 optimised";
    {
        RigTimings timings(machine.environment());
        timings.setSampleRate(kRate);
        timings.setSong(songWith({rig}));
        machine.advance(kQuiet);
        REQUIRE(settleWith([&] { return !timings.pending(); }));
    }
    machine.machine = "Test processor | 8 threads | 1.2 debug";
    RigTimings debug(machine.environment());
    CHECK(debug.known() == 0);
}

TEST_CASE("A rate that was not timed is timed when the device runs at it, and the first stays",
          "[app][rig][timings]") {
    Machine machine;
    const core::Rig rig = fourKeysRig();
    RigTimings timings(machine.environment());
    timings.setSampleRate(kRate);
    timings.setSong(songWith({rig}));
    machine.advance(kQuiet);
    REQUIRE(settleWith([&] { return !timings.pending(); }));
    REQUIRE(timings.known() == 4);
    int told = 0;
    QObject::connect(&timings, &RigTimings::changed, [&told] { ++told; });
    // Another rate: what was predicted is asked again, and nothing is timed
    // for it yet.
    timings.setSampleRate(44100.0);
    CHECK(told == 1);
    CHECK(timings.sampleRate() == 44100.0);
    CHECK(timings.predictedCost(rig).untimed);
    CHECK(timings.pending());
    machine.advance(kQuiet * 2);
    REQUIRE(settleWith([&] { return !timings.pending(); }));
    CHECK(timings.known() == 8);
    CHECK_FALSE(timings.predictedCost(rig).untimed);
    timings.setSampleRate(kRate);
    CHECK_FALSE(timings.predictedCost(rig).untimed);
}

TEST_CASE("A block that cannot be played is not asked again", "[app][rig][timings]") {
    Machine machine;
    machine.fail = true;
    RigTimings timings(machine.environment());
    timings.setSampleRate(kRate);
    timings.setSong(songWith({fourKeysRig()}));
    machine.advance(kQuiet);
    REQUIRE(settleWith([&] { return !timings.pending(); }));
    CHECK(machine.probed == 4); // once each
    CHECK(timings.known() == 0);
    CHECK(timings.measured() == 0);
    machine.advance(kQuiet * 2);
    pumpFor(60);
    CHECK(machine.probed == 4);
}

TEST_CASE("A song edited has its new blocks timed, the others kept", "[app][rig][timings]") {
    Machine machine;
    core::Rig rig = fourKeysRig();
    RigTimings timings(machine.environment());
    timings.setSampleRate(kRate);
    timings.setSong(songWith({rig}));
    machine.advance(kQuiet);
    REQUIRE(settleWith([&] { return !timings.pending(); }));
    REQUIRE(machine.probed == 4);
    // A second capture, another file: two new keys, and a repeat of a kind.
    rig.blocks.push_back(blockOf(5, core::EffectKind::Capture));
    rig.blocks.back().files = {captureFile("two")};
    rig.blocks.push_back(blockOf(6, core::EffectKind::Reverb));
    rig.nextBlock = 7;
    timings.setSong(songWith({rig}));
    CHECK(timings.pending());
    machine.advance(kQuiet);
    REQUIRE(settleWith([&] { return !timings.pending(); }));
    CHECK(machine.probed == 6);
    CHECK_FALSE(timings.predictedCost(rig).untimed);
}

TEST_CASE("A settings entry that is damaged is read with care", "[app][rig][timings]") {
    Machine machine;
    const core::Rig rig = fourKeysRig();
    const std::string ampKey = audio::costKey(rig.blocks[0], kRate);
    const std::string reverbKey = audio::costKey(rig.blocks[1], kRate);
    REQUIRE_FALSE(ampKey.empty());
    const auto write = [&](const QString& machineName, const QString& costs) {
        QSettings settings(machine.settings, QSettings::IniFormat);
        settings.clear();
        settings.setValue("rigTimings/machine", machineName);
        settings.setValue("rigTimings/costs", costs);
        settings.sync();
    };
    const QString mine = QString::fromStdString(machine.machine);
    SECTION("lines that do not read are skipped, the others kept") {
        write(mine, QString::fromStdString("0.003000000 " + ampKey +
                                           "\nnot a line\n\n"
                                           "abc " +
                                           reverbKey +
                                           "\n-1 other\nnan nan\ninf inf\n"
                                           "9999 big\n0.005 " +
                                           reverbKey + "\n"));
        RigTimings timings(machine.environment());
        CHECK(timings.known() == 2);
        CHECK(timings.store()->get(ampKey).value_or(-1.0) == Catch::Approx(0.003));
        CHECK(timings.store()->get(reverbKey).value_or(-1.0) == Catch::Approx(0.005));
    }
    SECTION("a text with no timings, or none at all, is nothing") {
        write(mine, QString());
        CHECK(RigTimings(machine.environment()).known() == 0);
        write(mine, QString(4000, QLatin1Char('x')));
        CHECK(RigTimings(machine.environment()).known() == 0);
        write(mine, QString(2'000'000, QLatin1Char('1')));
        CHECK(RigTimings(machine.environment()).known() == 0);
    }
    SECTION("no machine written is another machine's") {
        write(QString(), QString::fromStdString("0.003 " + ampKey + "\n"));
        CHECK(RigTimings(machine.environment()).known() == 0);
    }
    SECTION("too many timings are not all kept") {
        std::string many;
        for (int i = 0; i < 5000; ++i) {
            many += "0.001 key" + std::to_string(i) + "\n";
        }
        write(mine, QString::fromStdString(many));
        CHECK(RigTimings(machine.environment()).known() <= 2048);
    }
    SECTION("what was damaged is timed again, and written whole") {
        write(mine, QString("garbage"));
        {
            RigTimings timings(machine.environment());
            timings.setSampleRate(kRate);
            timings.setSong(songWith({rig}));
            machine.advance(kQuiet);
            REQUIRE(settleWith([&] { return !timings.pending(); }));
            CHECK(timings.known() == 4);
        }
        CHECK(RigTimings(machine.environment()).known() == 4);
    }
}

TEST_CASE("The machine's identity names the processor, the cores and the build",
          "[app][rig][timings]") {
    const std::string identity = ghostnote::app::machineIdentity();
    CHECK_FALSE(identity.empty());
    CHECK(identity.find("threads") != std::string::npos);
    CHECK(identity == ghostnote::app::machineIdentity());
}

// Not run with the others: `ghostnote_app_tests "[cost]"` prints what the
// timings cost the interface thread when there is nothing to time, and
// what a look for blocks to time costs a worker (docs/performance.md).
TEST_CASE("The timings cost nothing while there is nothing to time",
          "[.][app][rig][timings][cost]") {
    Machine machine;
    constexpr int kEdits = 100000;
    const auto seconds = [](auto&& work) {
        const auto begin = std::chrono::steady_clock::now();
        work();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    };
    const auto bare = songWith({});
    const auto other = songWith({});
    RigTimings none(machine.environment());
    none.setSampleRate(kRate);
    const double noRig = seconds([&] {
        for (int i = 0; i < kEdits; ++i) {
            none.setSong(i % 2 == 0 ? bare : other);
        }
    });
    std::printf("an edit of a song with no rig: %.0f ns\n", noRig / kEdits * 1e9);

    std::vector<core::Rig> rigs;
    for (int i = 0; i < 8; ++i) {
        rigs.push_back(fourKeysRig());
        rigs.back().id = static_cast<core::RigId>(i + 1);
    }
    const auto rigged = songWith(rigs);
    const auto riggedToo = songWith(rigs);
    RigTimings timings(machine.environment());
    timings.setSampleRate(kRate);
    const double withRigs = seconds([&] {
        for (int i = 0; i < kEdits; ++i) {
            timings.setSong(i % 2 == 0 ? rigged : riggedToo);
            timings.setBusy(i % 4 == 0);
        }
    });
    std::printf("an edit of a song with eight rigs, waiting for the quiet: %.0f ns\n",
                withRigs / kEdits * 1e9);
    // One look at a song of eight rigs of four kinds each, all known: what a
    // worker does once the quiet has come.
    timings.setBusy(false);
    machine.advance(kQuiet);
    const double scan = seconds([&] {
        QElapsedTimer clock;
        clock.start();
        while (timings.pending() && clock.elapsed() < kWaitMs) {
            QCoreApplication::processEvents();
        }
    });
    std::printf("timing 4 kinds, then looking once more at 8 rigs: %.0f ms (%d timed)\n",
                scan * 1e3, machine.probed.load());
    machine.probed = 0;
    const double again = seconds([&] {
        timings.setSong(songWith(rigs));
        QElapsedTimer clock;
        clock.start();
        while (timings.pending() && clock.elapsed() < kWaitMs) {
            QCoreApplication::processEvents();
        }
    });
    std::printf("looking at 8 rigs with everything known: %.2f ms (%d timed)\n", again * 1e3,
                machine.probed.load());
    SUCCEED();
}
