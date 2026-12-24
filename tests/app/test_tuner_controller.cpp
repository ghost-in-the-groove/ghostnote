// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/microphone_input.hpp>

#include "failure_text.hpp"
#include "tuner_controller.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QList>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQmlIncubator>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <expected>
#include <future>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <thread>

namespace {

// An input that is not there: it opens nothing, says why, and counts how
// often it was asked. The tuner asks on a worker.
struct MissingInput {
    std::atomic<int> asked = 0;
    std::string reason = "no input device"; // changed only while no job runs

    struct Source final : ghostnote::audio::MicrophoneSource {
        explicit Source(MissingInput& input) : missing(input) {}

        std::expected<void, std::string> open() override {
            ++missing.asked;
            return std::unexpected(missing.reason);
        }
        void close() override {}
        bool isOpen() const noexcept override { return false; }
        std::string deviceDescription() const override { return {}; }
        double sampleRate() const override { return 0.0; }
        float takePeak() noexcept override { return 0.0f; }
        std::size_t read(std::span<float> /*out*/) noexcept override { return 0; }

        MissingInput& missing;
    };

    TunerController::InputMaker maker() {
        return [this] {
            return std::make_unique<Source>(*this);
        };
    }
};

struct TestInput final : ghostnote::audio::MicrophoneSource {
    TestInput(double sampleRate, bool& available) : rate(sampleRate), connected(available) {}

    std::expected<void, std::string> open() override {
        if (!connected) {
            return std::unexpected(std::string("unplugged"));
        }
        return {};
    }
    void close() override {}
    bool isOpen() const noexcept override { return connected; }
    std::string deviceDescription() const override { return "Test input"; }
    double sampleRate() const override { return rate; }
    float takePeak() noexcept override { return 0.5f; }

    std::size_t read(std::span<float> out) noexcept override {
        if (!connected) {
            return 0;
        }
        const auto count = std::min(out.size(), std::size_t{16384} - frame);
        for (auto& sample : out.first(count)) {
            const double phase =
                2.0 * std::numbers::pi * 440.0 * static_cast<double>(frame++) / rate;
            sample = static_cast<float>(std::sin(phase) * 0.5);
        }
        return count;
    }

    double rate;
    bool& connected;
    std::size_t frame = 0;
};

bool waitFor(const std::function<bool()>& ready) {
    QElapsedTimer clock;
    clock.start();
    while (!ready() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return ready();
}

} // namespace

TEST_CASE("tuner: an input that does not open says why, and is asked again on retry") {
    MissingInput input;
    TunerController tuner(input.maker());

    // Closed, it asks for nothing, and a retry does not open it.
    tuner.retry();
    CHECK(input.asked == 0);
    CHECK(tuner.errorMessage().isEmpty());

    tuner.setActive(true);
    REQUIRE(waitFor([&] { return !tuner.opening(); }));
    CHECK(input.asked == 1);
    CHECK_FALSE(tuner.listening());
    CHECK(tuner.errorMessage() ==
          ghostnote::app::failureText(ghostnote::app::Attempt::OpenInput, "no input device"));

    // Retried, it asks again and says the new reason.
    input.reason = "access denied";
    tuner.retry();
    REQUIRE(waitFor([&] { return !tuner.opening(); }));
    CHECK(input.asked == 2);
    CHECK_FALSE(tuner.listening());
    CHECK(tuner.errorMessage() ==
          ghostnote::app::failureText(ghostnote::app::Attempt::OpenInput, "access denied"));

    tuner.setActive(false);
    tuner.retry();
    CHECK(input.asked == 2);
}

TEST_CASE("tuner: the reference A4 is remembered for the next start only when asked") {
    const QTemporaryDir dir;
    const QString settings = dir.filePath(QStringLiteral("settings.ini"));
    MissingInput input;
    {
        // Checks and screenshots leave the person's A4 alone.
        TunerController check(input.maker());
        check.setSettingsFile(settings);
        check.setA4(432);
    }
    {
        TunerController first(input.maker());
        first.setSettingsFile(settings);
        first.setRemember(true);
        CHECK(first.a4() == 440);
        first.setA4(442);
    }
    TunerController next(input.maker());
    next.setSettingsFile(settings);
    CHECK(next.a4() == 440); // read only once it remembers
    next.setRemember(true);
    CHECK(next.remember());
    CHECK(next.a4() == 442);
}

TEST_CASE("tuner: disconnect clears the pitch and Retry uses the reconnected input's rate") {
    bool connected = true;
    double rate = 48000.0;
    int made = 0;
    TunerController tuner([&] {
        ++made;
        return std::make_unique<TestInput>(rate, connected);
    });
    tuner.setActive(true);
    REQUIRE(waitFor([&] { return tuner.hasReading(); }));
    CHECK(tuner.noteName() == QStringLiteral("A"));

    connected = false;
    REQUIRE(waitFor([&] { return !tuner.listening(); }));
    CHECK_FALSE(tuner.hasReading());
    CHECK_FALSE(tuner.errorMessage().isEmpty());

    connected = true;
    rate = 44100.0;
    tuner.retry();
    REQUIRE(waitFor([&] { return tuner.hasReading(); }));
    CHECK(tuner.noteName() == QStringLiteral("A"));
    CHECK(std::abs(tuner.frequency() - 440.0) < 2.0);
    CHECK(tuner.errorMessage().isEmpty());
    CHECK(made == 2); // a lost input is made anew, so the devices are scanned again
}

namespace {

// An input whose device takes as long as the test likes to open, on the
// thread the tuner opens it on.
struct SlowInput final : ghostnote::audio::MicrophoneSource {
    SlowInput(std::shared_future<void> release, std::atomic<int>& left)
        : gate(std::move(release)), alive(left) {
        ++alive;
    }
    ~SlowInput() override { --alive; }
    SlowInput(const SlowInput&) = delete;
    SlowInput& operator=(const SlowInput&) = delete;
    SlowInput(SlowInput&&) = delete;
    SlowInput& operator=(SlowInput&&) = delete;

    std::expected<void, std::string> open() override {
        openedOn = std::this_thread::get_id();
        gate.wait();
        isListening = true;
        ++opens;
        return {};
    }
    void close() override {
        closedOn = std::this_thread::get_id();
        isListening = false;
        ++closes;
    }
    bool isOpen() const noexcept override { return isListening; }
    std::string deviceDescription() const override { return "Slow input"; }
    double sampleRate() const override { return 48000.0; }
    float takePeak() noexcept override { return 0.0f; }
    std::size_t read(std::span<float> /*out*/) noexcept override { return 0; }

    std::shared_future<void> gate;
    std::atomic<int>& alive;
    std::atomic<std::thread::id> openedOn;
    std::atomic<std::thread::id> closedOn;
    std::atomic<bool> isListening = false;
    std::atomic<int> opens = 0;
    std::atomic<int> closes = 0;
};

} // namespace

TEST_CASE("tuner: the input opens and closes on a worker, so showing it waits for nothing") {
    std::promise<void> release;
    std::atomic<int> alive = 0;
    int made = 0;
    SlowInput* input = nullptr;
    auto tuner = std::make_unique<TunerController>([&] {
        ++made;
        auto slow = std::make_unique<SlowInput>(release.get_future().share(), alive);
        input = slow.get();
        return slow;
    });

    // Shown, it says it opens the input and returns while the device has
    // not opened yet.
    tuner->setActive(true);
    CHECK(tuner->opening());
    CHECK_FALSE(tuner->listening());
    CHECK(tuner->errorMessage().isEmpty());

    SECTION("the tuning and reference chosen during startup survive the open") {
        tuner->setTuning(1);
        tuner->setA4(442);
        release.set_value();
        REQUIRE(waitFor([&] { return tuner->listening(); }));
        CHECK(tuner->tuning() == 1);
        CHECK(tuner->a4() == 442);
    }

    SECTION("it listens once the device has opened") {
        release.set_value();
        REQUIRE(waitFor([&] { return tuner->listening(); }));
        CHECK_FALSE(tuner->opening());
        CHECK(input->openedOn.load() != std::this_thread::get_id());
        CHECK(tuner->deviceDescription() == QStringLiteral("Slow input"));

        // Closed, it stops listening at once and the device closes on a worker.
        tuner->setActive(false);
        CHECK_FALSE(tuner->listening());
        REQUIRE(waitFor([&] { return input->closes == 1; }));
        CHECK(input->closedOn.load() != std::this_thread::get_id());
        CHECK(tuner->deviceDescription().isEmpty());
    }

    SECTION("closed while the device opens, it closes it once it has opened") {
        tuner->setActive(false);
        release.set_value();
        REQUIRE(waitFor([&] { return !tuner->opening() && input->closes == 1; }));
        CHECK_FALSE(tuner->listening());
        CHECK_FALSE(input->isListening);
        CHECK(tuner->errorMessage().isEmpty());
    }

    SECTION("closed and shown again while the device opens, it listens once") {
        tuner->setActive(false);
        tuner->setActive(true);
        CHECK(tuner->opening());
        release.set_value();
        REQUIRE(waitFor([&] { return tuner->listening(); }));
        CHECK_FALSE(tuner->opening());

        // Lost later, it says so and waits for Retry rather than opening a
        // new input by itself.
        input->isListening = false;
        REQUIRE(waitFor([&] { return !tuner->listening() && alive == 0; }));
        CHECK_FALSE(tuner->errorMessage().isEmpty());
        CHECK_FALSE(tuner->opening());
        CHECK(made == 1);
    }

    SECTION("destroyed while the device opens, it waits for it") {
        // A plain thread joined by hand: Apple's libc++ has no std::jthread.
        std::thread later([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            release.set_value();
        });
        QElapsedTimer clock;
        clock.start();
        tuner.reset(); // returns once the job has: it uses the input
        later.join();
        CHECK(clock.elapsed() >= 40);
        CHECK(alive == 0);
    }
}

TEST_CASE("tuner: the panel can close during first load without starting the microphone") {
    QQmlIncubationController incubation;
    QQmlEngine engine;
    engine.setIncubationController(&incubation);
    QQuickWindow window;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TunerPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);
    pane->setParentItem(window.contentItem());
    pane->setSize(QSizeF(320, 600));
    auto* tuner = pane->findChild<TunerController*>();
    auto* pending = pane->findChild<QQuickItem*>(QStringLiteral("tunerPending"));
    REQUIRE(tuner);
    REQUIRE(pending);
    REQUIRE(pane->setProperty("opened", true));
    CHECK(pending->isVisible());
    CHECK_FALSE(tuner->active());
    CHECK(incubation.incubatingObjectCount() > 0);
    REQUIRE(pane->setProperty("opened", false));
    incubation.incubateFor(5000);
    QCoreApplication::processEvents();
    CHECK(pane->property("panelReady").toBool());
    CHECK_FALSE(pending->isVisible());
    CHECK_FALSE(tuner->active());
    CHECK_FALSE(tuner->opening());
    // Reopening uses the same controls. A close before the queued start
    // must cancel the request even when loading already finished.
    REQUIRE(pane->setProperty("opened", true));
    CHECK_FALSE(pending->isVisible());
    REQUIRE(pane->setProperty("opened", false));
    QCoreApplication::processEvents();
    CHECK_FALSE(tuner->active());
}

namespace {

struct SimulatedAudioState {
    struct Chunk {
        double frequency = 0.0;
        std::size_t samples = 0;
        float amplitude = 0.5f;
    };

    std::mutex mutex;
    std::deque<Chunk> chunks;
    double phase = 0.0;
    std::atomic<bool> failOpen{false};
    std::atomic<bool> isOpen{false};
    std::atomic<int> opens{0};
    std::atomic<int> closes{0};
    std::atomic<float> peak{0.0f};
    std::string error = "no input device";

    void enqueueTone(double frequency, std::size_t samples = 1700, float amplitude = 0.5f) {
        const std::scoped_lock lock(mutex);
        chunks.push_back({.frequency = frequency, .samples = samples, .amplitude = amplitude});
        peak.store(amplitude);
    }

    void clear() {
        const std::scoped_lock lock(mutex);
        chunks.clear();
        phase = 0.0;
        peak.store(0.0f);
    }

    struct Source final : ghostnote::audio::MicrophoneSource {
        explicit Source(std::shared_ptr<SimulatedAudioState> shared) : state(std::move(shared)) {}

        std::expected<void, std::string> open() override {
            ++state->opens;
            if (state->failOpen.load()) {
                return std::unexpected(state->error);
            }
            state->isOpen.store(true);
            return {};
        }

        void close() override {
            if (state->isOpen.exchange(false)) {
                ++state->closes;
            }
        }

        bool isOpen() const noexcept override { return state->isOpen.load(); }
        std::string deviceDescription() const override { return "Simulated input"; }
        double sampleRate() const override { return 48000.0; }
        float takePeak() noexcept override { return state->peak.load(); }

        std::size_t read(std::span<float> out) noexcept override {
            if (!state->isOpen.load() || out.empty()) {
                return 0;
            }
            const std::scoped_lock lock(state->mutex);
            if (state->chunks.empty()) {
                return 0;
            }
            auto& chunk = state->chunks.front();
            const std::size_t count = std::min(out.size(), chunk.samples);
            for (std::size_t i = 0; i < count; ++i) {
                if (chunk.frequency > 0.0 && chunk.amplitude > 0.0f) {
                    out[i] = static_cast<float>(std::sin(state->phase) *
                                                static_cast<double>(chunk.amplitude));
                    state->phase += 2.0 * std::numbers::pi * chunk.frequency / 48000.0;
                } else {
                    out[i] = 0.0f;
                }
            }
            chunk.samples -= count;
            if (chunk.samples == 0) {
                state->chunks.pop_front();
            }
            return count;
        }

        std::shared_ptr<SimulatedAudioState> state;
    };

    static TunerController::InputMaker maker(const std::shared_ptr<SimulatedAudioState>& shared) {
        return [shared] {
            return std::make_unique<Source>(shared);
        };
    }
};

void polishTree(QQuickItem* item) {
    if (!item) {
        return;
    }
    for (int pass = 0; pass < 2; ++pass) {
        const auto polish = [](const auto& self, QQuickItem* each) -> void {
            for (QQuickItem* child : each->childItems()) {
                self(self, child);
            }
            each->ensurePolished();
        };
        polish(polish, item);
        QCoreApplication::processEvents();
    }
}

QString firstOutOfBoundsChild(const QQuickItem* item, const QQuickItem* frame) {
    if (!item) {
        return {};
    }
    for (const QQuickItem* child : item->childItems()) {
        if (!child->isVisible() || child->width() <= 0.0) {
            continue;
        }
        const QRectF rect =
            child->mapRectToItem(frame, QRectF(0.0, 0.0, child->width(), child->height()));
        if (rect.left() < -0.5 || rect.right() > frame->width() + 0.5) {
            return QStringLiteral("%1 (%2..%3 vs 0..%4)")
                .arg(child->objectName().isEmpty()
                         ? QString::fromLatin1(child->metaObject()->className())
                         : child->objectName())
                .arg(rect.left())
                .arg(rect.right())
                .arg(frame->width());
        }
        if (QString nested = firstOutOfBoundsChild(child, frame); !nested.isEmpty()) {
            return nested;
        }
    }
    return {};
}

QRectF rectInPane(const QQuickItem* item, const QQuickItem* pane) {
    return item->mapRectToItem(pane, QRectF(0.0, 0.0, item->width(), item->height()));
}

QQuickItem* findQuickItem(QQuickItem* root, const QString& name) {
    if (!root) {
        return nullptr;
    }
    if (root->objectName() == name) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (auto* found = findQuickItem(child, name)) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("tuner: controller exposes reading stability across steady and unsteady pitches") {
    auto state = std::make_shared<SimulatedAudioState>();
    TunerController tuner(SimulatedAudioState::maker(state));
    tuner.setTuning(0); // chromatic
    tuner.setActive(true);
    REQUIRE(waitFor([&] { return tuner.listening(); }));

    CHECK_FALSE(tuner.hasReading());
    CHECK_FALSE(tuner.stable());

    // First window only: reading is present, not yet steady.
    state->enqueueTone(440.0, 3400);
    REQUIRE(waitFor([&] { return tuner.hasReading(); }));
    CHECK_FALSE(tuner.stable());

    // Second steady window: stable becomes true.
    state->enqueueTone(440.1, 1700);
    REQUIRE(waitFor([&] { return tuner.stable(); }));

    // Oscillating estimates around 440 Hz stay unsteady.
    state->clear();
    state->enqueueTone(434.0, 3400);
    state->enqueueTone(446.0, 3400);
    state->enqueueTone(435.0, 3400);
    state->enqueueTone(445.0, 3400);
    REQUIRE(waitFor([&] { return !tuner.stable(); }));
    CHECK(tuner.hasReading());

    tuner.setActive(false);
    REQUIRE(waitFor([&] { return !tuner.listening() && state->closes.load() >= 1; }));
    CHECK_FALSE(tuner.stable());
}

TEST_CASE(
    "tuner: pane distinguishes states, fits narrow/wide/detached panels, and stops on close") {
    auto state = std::make_shared<SimulatedAudioState>();
    QQmlIncubationController incubation;
    QQmlEngine engine;
    engine.setIncubationController(&incubation);

    QList<QQmlError> qmlWarnings;
    QObject::connect(&engine, &QQmlEngine::warnings, [&](const QList<QQmlError>& warnings) {
        for (const QQmlError& err : warnings) {
            // ghostnote_app_tests runs without qtquickcontrols2.conf, so the
            // native Windows style warns on customized Picker/Scroll controls.
            if (!err.description().contains(
                    QStringLiteral("The current style does not support customization"))) {
                qmlWarnings.append(err);
            }
        }
    });

    QQuickWindow window;
    window.resize(440, 720);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TunerPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());

    std::unique_ptr<QObject> object(component.create());
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);
    pane->setParentItem(window.contentItem());
    pane->setSize(QSizeF(320, 640));

    auto* tuner = pane->findChild<TunerController*>();
    REQUIRE(tuner);
    tuner->setInputMaker(SimulatedAudioState::maker(state));
    tuner->setTuning(0); // chromatic

    // Missing input state.
    state->failOpen.store(true);
    REQUIRE(pane->setProperty("opened", true));
    REQUIRE(waitFor([&] {
        incubation.incubateFor(50);
        return pane->property("panelReady").toBool() && state->opens.load() >= 1 &&
               !tuner->opening();
    }));
    polishTree(pane);
    CHECK(pane->property("readingState").toString() == QStringLiteral("missing"));
    auto* stage = pane->findChild<QQuickItem*>(QStringLiteral("tunerReadingStage"));
    auto* retryButton = pane->findChild<QQuickItem*>(QStringLiteral("tunerRetryButton"));
    REQUIRE(stage);
    REQUIRE(retryButton);
    CHECK(retryButton->isVisible());
    auto* reason = pane->findChild<QQuickItem*>(QStringLiteral("tunerInputReason"));
    REQUIRE(reason);
    CHECK(reason->property("text").toString() == tuner->errorMessage());
    CHECK(retryButton->property("text").toString() == QStringLiteral("Retry input"));
    CHECK_FALSE(rectInPane(stage, pane).intersects(rectInPane(retryButton, pane)));

    // Retry with working input enters silent state.
    state->failOpen.store(false);
    REQUIRE(QMetaObject::invokeMethod(retryButton, "clicked"));
    REQUIRE(waitFor([&] { return tuner->listening(); }));
    polishTree(pane);
    CHECK(pane->property("readingState").toString() == QStringLiteral("silent"));
    CHECK(pane->property("quiet").toBool());

    // Silent hint state when unheard becomes true.
    REQUIRE(pane->setProperty("unheard", true));
    polishTree(pane);
    CHECK(pane->property("readingState").toString() == QStringLiteral("silent-hint"));
    auto* silentHint = pane->findChild<QQuickItem*>(QStringLiteral("tunerSilentHint"));
    REQUIRE(silentHint);
    CHECK(silentHint->isVisible());

    // Unstable input: must show unstable, never in-tune.
    state->enqueueTone(434.0, 3400);
    state->enqueueTone(446.0, 3400);
    state->enqueueTone(435.0, 3400);
    state->enqueueTone(445.0, 3400);
    REQUIRE(waitFor([&] { return tuner->hasReading() && !tuner->stable(); }));
    polishTree(pane);
    CHECK(pane->property("readingState").toString() == QStringLiteral("unstable"));
    CHECK_FALSE(pane->property("inTune").toBool());

    // Flat steady input (435 Hz -> ~-19.8 cents from A4).
    state->clear();
    state->enqueueTone(435.0, 3400);
    state->enqueueTone(435.0, 1700);
    state->enqueueTone(435.0, 1700);
    state->enqueueTone(435.0, 1700);
    state->enqueueTone(435.0, 1700);
    REQUIRE(waitFor([&] {
        return tuner->stable() &&
               pane->property("readingState").toString() == QStringLiteral("flat");
    }));
    polishTree(pane);
    CHECK(pane->property("shownName").toString() == QStringLiteral("A"));
    CHECK(pane->property("shownOctave").toString() == QStringLiteral("4"));
    CHECK(pane->property("offset").toDouble() < -5.0);

    // Sharp steady input (445 Hz -> ~+19.6 cents from A4).
    state->clear();
    state->enqueueTone(445.0, 3400);
    state->enqueueTone(445.0, 1700);
    state->enqueueTone(445.0, 1700);
    state->enqueueTone(445.0, 1700);
    state->enqueueTone(445.0, 1700);
    REQUIRE(waitFor([&] {
        return tuner->stable() &&
               pane->property("readingState").toString() == QStringLiteral("sharp");
    }));
    polishTree(pane);
    CHECK(pane->property("offset").toDouble() > 5.0);

    // Centred steady input (C#4 at 277.18 Hz): accidental note + in-tune, arrows stay clear of
    // text.
    state->clear();
    state->enqueueTone(277.1826, 3400);
    state->enqueueTone(277.1826, 1700);
    state->enqueueTone(277.1826, 1700);
    state->enqueueTone(277.1826, 1700);
    state->enqueueTone(277.1826, 1700);
    REQUIRE(waitFor([&] {
        return tuner->stable() &&
               pane->property("readingState").toString() == QStringLiteral("in-tune");
    }));
    polishTree(pane);
    CHECK(pane->property("inTune").toBool());
    auto* noteRow = pane->findChild<QQuickItem*>(QStringLiteral("tunerNoteRow"));
    auto* leftArrow = findQuickItem(pane, QStringLiteral("tunerArrowLeft"));
    auto* rightArrow = findQuickItem(pane, QStringLiteral("tunerArrowRight"));
    REQUIRE(noteRow);
    REQUIRE(leftArrow);
    REQUIRE(rightArrow);
    CHECK_FALSE(rectInPane(leftArrow, pane).intersects(rectInPane(noteRow, pane)));
    CHECK_FALSE(rectInPane(rightArrow, pane).intersects(rectInPane(noteRow, pane)));

    // Switch to 8-string guitar tuning (widest string chip row) and check narrow, docked, wide,
    // and short-wide (detached) dimensions.
    const auto labels = tuner->tuningLabels();
    for (int i = 0; i < labels.size(); ++i) {
        if (labels.at(i).contains(QStringLiteral("Eight"), Qt::CaseInsensitive) ||
            labels.at(i).contains(QStringLiteral("8"))) {
            tuner->setTuning(i);
            break;
        }
    }
    REQUIRE(tuner->stringNames().size() == 8);

    auto* controls = pane->findChild<QQuickItem*>(QStringLiteral("tunerControls"));
    auto* inputLevel = pane->findChild<QQuickItem*>(QStringLiteral("tunerInputLevel"));
    auto* deviceLabel = pane->findChild<QQuickItem*>(QStringLiteral("tunerDevice"));
    REQUIRE(controls);
    REQUIRE(inputLevel);
    REQUIRE(deviceLabel);

    struct CaseSize {
        qreal width;
        qreal height;
        bool expectWide;
    };
    for (const CaseSize cs :
         {CaseSize{240, 460, false}, CaseSize{320, 640, false}, CaseSize{440, 720, false},
          CaseSize{720, 340, true}, CaseSize{880, 560, true}}) {
        pane->setSize(QSizeF(cs.width, cs.height));
        polishTree(pane);
        INFO("size " << cs.width << "x" << cs.height);
        CHECK(pane->property("wideLayout").toBool() == cs.expectWide);
        CHECK(firstOutOfBoundsChild(pane, pane).isEmpty());
        const QRectF stageRect = rectInPane(stage, pane);
        CHECK_FALSE(stageRect.intersects(rectInPane(controls, pane)));
        CHECK_FALSE(stageRect.intersects(rectInPane(inputLevel, pane)));
        CHECK_FALSE(stageRect.intersects(rectInPane(deviceLabel, pane)));
    }

    // Verify grow adapts to both width and height.
    pane->setSize(QSizeF(240, 460));
    polishTree(pane);
    const double narrowGrow = pane->property("grow").toDouble();
    pane->setSize(QSizeF(440, 720));
    polishTree(pane);
    const double dockedWideGrow = pane->property("grow").toDouble();
    pane->setSize(QSizeF(480, 320));
    polishTree(pane);
    const double shortDetachedGrow = pane->property("grow").toDouble();
    pane->setSize(QSizeF(480, 720));
    polishTree(pane);
    const double tallDetachedGrow = pane->property("grow").toDouble();
    CHECK(narrowGrow < dockedWideGrow);
    CHECK(shortDetachedGrow < tallDetachedGrow);

    // Detached PanelWindow smoke check.
    QQmlComponent panelWinComponent(&engine);
    panelWinComponent.loadFromModule("Ghostnote.App", "PanelWindow");
    INFO(panelWinComponent.errorString().toStdString());
    REQUIRE(panelWinComponent.isReady());
    std::unique_ptr<QObject> winObj(panelWinComponent.createWithInitialProperties(
        {{QStringLiteral("panel"), QStringLiteral("tuner")}}));
    auto* panelWin = qobject_cast<QQuickWindow*>(winObj.get());
    REQUIRE(panelWin);
    auto* slot = panelWin->findChild<QQuickItem*>(QStringLiteral("panelWindowSlot"));
    REQUIRE(slot);
    REQUIRE(waitFor([&] { return slot->width() >= 240.0 && slot->height() >= 160.0; }));
    pane->setParentItem(slot);
    pane->setSize(QSizeF(slot->width(), slot->height()));
    polishTree(pane);
    const QString detachedBounds = firstOutOfBoundsChild(pane, pane);
    INFO(detachedBounds.toStdString());
    CHECK(detachedBounds.isEmpty());
    pane->setParentItem(window.contentItem());
    panelWin->close();
    winObj.reset();

    // Closing stops listening and closes the input on the worker.
    const int closesBeforeClose = state->closes.load();
    REQUIRE(pane->setProperty("opened", false));
    REQUIRE(waitFor([&] {
        return !tuner->listening() && !state->isOpen.load() &&
               state->closes.load() == closesBeforeClose + 1;
    }));
    CHECK_FALSE(tuner->active());
    CHECK_FALSE(tuner->stable());

    QStringList warningStrings;
    for (const QQmlError& err : qmlWarnings) {
        warningStrings << err.toString();
    }
    INFO("QML warnings (" << qmlWarnings.size()
                          << "): " << warningStrings.join(QStringLiteral(" | ")).toStdString());
    CHECK(qmlWarnings.isEmpty());
}
