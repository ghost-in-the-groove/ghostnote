// SPDX-License-Identifier: AGPL-3.0-or-later
// Interactive A/B loop endpoint handles on SongString (SE-09): whole-measure
// snapping, crossing prevention, 1-measure narrowing, click-to-seek outside
// handles, keyboard stepping, and AccessibleControls compliance.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include "../../src/app/src/accessible_controls.hpp"
#include "../../src/app/src/played_measures.hpp"
#include <QCoreApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QMetaObject>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

using ghostnote::app::AccessibleControls;
using ghostnote::app::PlayedMeasures;

// The played measures of a song of `measureCount` measures of 4/4, each
// `measureSeconds` long.
PlayedMeasures playedLine(int measureCount, double measureSeconds) {
    using ghostnote::core::Instrument;
    using ghostnote::core::InstrumentKind;
    using ghostnote::core::Staff;
    using ghostnote::core::Track;
    ghostnote::core::Song song;
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(static_cast<std::size_t>(measureCount));
    // At 120 a measure lasts two seconds.
    const ghostnote::audio::Sequence sequence(song, {.speed = 2.0 / measureSeconds});
    return PlayedMeasures(sequence.measures());
}

QQuickItem* findItem(QQuickItem* root, const QString& objectName) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == objectName) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findItem(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

void sendMouse(QQuickWindow& window, QEvent::Type type, const QPointF& scenePos,
               Qt::MouseButton button = Qt::LeftButton) {
    const Qt::MouseButtons held =
        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(button);
    QMouseEvent event(type, scenePos, window.mapToGlobal(scenePos),
                      type == QEvent::MouseMove ? Qt::NoButton : button, held, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &event);
    QCoreApplication::processEvents();
}

void sendKey(QQuickWindow& window, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    QCoreApplication::sendEvent(&window, &press);
    QCoreApplication::sendEvent(&window, &release);
    QCoreApplication::processEvents();
}

class SignalSpy : public QObject {
    Q_OBJECT

public:
    explicit SignalSpy(QQuickItem* songString) : songString_(songString) {
        connect(songString_, SIGNAL(seekRequested(double)), this, SLOT(onSeek(double)));
        connect(songString_, SIGNAL(loopRangePreview(int, int)), this, SLOT(onPreview(int, int)));
        connect(songString_, SIGNAL(loopMeasuresAdjusted(int, int)), this,
                SLOT(onAdjusted(int, int)));
    }

    bool applyToLoop = false;
    std::vector<double> seeks;
    std::vector<std::pair<int, int>> previews;
    std::vector<std::pair<int, int>> adjusted;

    void clear() {
        seeks.clear();
        previews.clear();
        adjusted.clear();
    }

public slots:
    void onSeek(double seconds) { seeks.push_back(seconds); }
    void onPreview(int firstMeasure, int lastMeasure) {
        previews.emplace_back(firstMeasure, lastMeasure);
    }
    void onAdjusted(int firstMeasure, int lastMeasure) {
        adjusted.emplace_back(firstMeasure, lastMeasure);
        if (applyToLoop) {
            const auto line = songString_->property("playedMeasures").value<PlayedMeasures>();
            if (firstMeasure >= 0 && lastMeasure >= firstMeasure && lastMeasure < line.count()) {
                songString_->setProperty("loopFrom", line.startOf(firstMeasure));
                songString_->setProperty("loopTo", line.endOf(lastMeasure));
            }
        }
    }

private:
    QQuickItem* songString_ = nullptr;
};

struct Harness {
    QQmlEngine engine;
    QStringList warnings;
    QQuickWindow window;
    std::unique_ptr<QQuickItem> songString;
    std::unique_ptr<SignalSpy> spy;

    explicit Harness(int measureCount = 8, double measureSeconds = 2.0) {
        QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                         [this](const QList<QQmlError>& list) {
                             for (const QQmlError& error : list) {
                                 warnings.append(error.toString());
                             }
                         });

        window.resize(800, 120);
        window.show();

        QQmlComponent component(&engine);
        component.loadFromModule("Ghostnote.App", "SongString");
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());

        std::unique_ptr<QObject> created(component.createWithInitialProperties(
            {{QStringLiteral("width"), 800.0},
             {QStringLiteral("height"), 24.0},
             {QStringLiteral("enabled"), true},
             {QStringLiteral("duration"), measureCount * measureSeconds},
             {QStringLiteral("playedMeasures"),
              QVariant::fromValue(playedLine(measureCount, measureSeconds))},
             {QStringLiteral("position"), 0.0},
             {QStringLiteral("loopMarked"), false},
             {QStringLiteral("looping"), true},
             {QStringLiteral("loopFrom"), 3 * measureSeconds},
             {QStringLiteral("loopTo"), 7 * measureSeconds}}));
        songString.reset(qobject_cast<QQuickItem*>(created.release()));
        REQUIRE(songString != nullptr);
        songString->setParentItem(window.contentItem());
        songString->setPosition(QPointF(0.0, 40.0));
        spy = std::make_unique<SignalSpy>(songString.get());
        QCoreApplication::processEvents();
    }

    double xAt(double seconds) const {
        double out = 0.0;
        REQUIRE(QMetaObject::invokeMethod(songString.get(), "xAt", Qt::DirectConnection,
                                          Q_RETURN_ARG(double, out), Q_ARG(double, seconds)));
        return out;
    }

    QQuickItem* startHandle() const {
        return findItem(songString.get(), QStringLiteral("loopStartHandle"));
    }

    QQuickItem* endHandle() const {
        return findItem(songString.get(), QStringLiteral("loopEndHandle"));
    }

    QQuickItem* loopBand() const { return findItem(songString.get(), QStringLiteral("loopBand")); }

    void dragHandle(QQuickItem* handle, double targetRootX) {
        REQUIRE(handle != nullptr);
        const QPointF startScene =
            handle->mapToScene(QPointF(handle->width() / 2.0, handle->height() / 2.0));
        const QPointF midScene = songString->mapToScene(
            QPointF((startScene.x() + targetRootX) / 2.0, songString->height() / 2.0));
        const QPointF endScene =
            songString->mapToScene(QPointF(targetRootX, songString->height() / 2.0));
        sendMouse(window, QEvent::MouseButtonPress, startScene);
        sendMouse(window, QEvent::MouseMove, midScene);
        sendMouse(window, QEvent::MouseMove, endScene);
        sendMouse(window, QEvent::MouseButtonRelease, endScene);
    }
};

} // namespace

TEST_CASE("SongString keeps section names inside their time spans", "[app][songstring]") {
    Harness h;
    CHECK(h.songString->property("mode").toInt() == 0);
    CHECK(h.songString->property("compact").toBool());
    CHECK(h.songString->implicitHeight() == 24);
    REQUIRE(h.songString->setProperty("compact", false));
    CHECK(h.songString->implicitHeight() == 64);
    REQUIRE(h.songString->setProperty("compact", true));
    REQUIRE(findItem(h.songString.get(), QStringLiteral("timeMark0")) != nullptr);
    const QVariantList sections{
        QVariantMap{{QStringLiteral("name"), QStringLiteral("A very long opening section")},
                    {QStringLiteral("seconds"), 0.0}},
        QVariantMap{{QStringLiteral("name"), QStringLiteral("Verse")},
                    {QStringLiteral("seconds"), 2.0}}};
    h.songString->setProperty("sections", sections);
    QCoreApplication::processEvents();

    auto* label = findItem(h.songString.get(), QStringLiteral("sectionName0"));
    REQUIRE(label != nullptr);
    CHECK(label->isVisible());
    CHECK(label->property("text").toString() == QStringLiteral("A very long opening section"));
    CHECK(label->mapToItem(h.songString.get(), QPointF(label->width(), 0)).x() <= h.xAt(2.0));

    CHECK(findItem(h.songString.get(), QStringLiteral("timeMark0")) == nullptr);
    const QPointF name = label->mapToScene(QPointF(30, label->height() / 2));
    sendMouse(h.window, QEvent::MouseButtonPress, name);
    sendMouse(h.window, QEvent::MouseButtonRelease, name);
    REQUIRE(h.spy->seeks.size() == 1);
    CHECK(h.spy->seeks.front() == 0.0);

    // A click that slips by a pixel is the same click; a drag goes on from it.
    h.spy->clear();
    sendMouse(h.window, QEvent::MouseButtonPress, name);
    sendMouse(h.window, QEvent::MouseMove, name + QPointF(1, 0));
    CHECK(h.spy->seeks == std::vector<double>{0.0});
    sendMouse(h.window, QEvent::MouseMove, name + QPointF(40, 0));
    sendMouse(h.window, QEvent::MouseButtonRelease, name + QPointF(40, 0));
    REQUIRE(h.spy->seeks.size() == 2);
    CHECK(h.spy->seeks.back() > 0.0);

    h.songString->setWidth(120);
    QCoreApplication::processEvents();
    CHECK_FALSE(label->isVisible());
    CHECK(h.warnings.empty());
}

TEST_CASE("SongString loop handles: visibility and AccessibleControls walk", "[app][songstring]") {
    Harness h;
    QQuickItem* start = h.startHandle();
    QQuickItem* end = h.endHandle();
    REQUIRE(start != nullptr);
    REQUIRE(end != nullptr);

    CHECK(start->isVisible());
    CHECK(end->isVisible());
    CHECK(start->isEnabled());
    CHECK(end->isEnabled());
    CHECK(start->property("label").toString() == QStringLiteral("Loop start, measure 4"));
    CHECK(end->property("label").toString() == QStringLiteral("Loop end, measure 7"));

    AccessibleControls controls;
    controls.walk(h.window.contentItem());
    INFO(controls.problems().join(QStringLiteral("; ")).toStdString());
    CHECK(controls.problems().isEmpty());
    CHECK(controls.controls() >= 3);

    // Marked (A only, not looping yet) hides the A/B drag handles while keeping the A mark.
    h.songString->setProperty("looping", false);
    h.songString->setProperty("loopMarked", true);
    QCoreApplication::processEvents();
    CHECK(h.loopBand()->isVisible());
    CHECK_FALSE(start->isVisible());
    CHECK_FALSE(end->isVisible());

    // No played measures, or a disabled SongString, also hides the handles.
    h.songString->setProperty("loopMarked", false);
    h.songString->setProperty("looping", true);
    h.songString->setProperty("enabled", false);
    QCoreApplication::processEvents();
    CHECK_FALSE(start->isVisible());
    CHECK_FALSE(end->isVisible());

    h.songString->setProperty("enabled", true);
    REQUIRE(h.songString->setProperty("playedMeasures", QVariant::fromValue(PlayedMeasures{})));
    QCoreApplication::processEvents();
    CHECK_FALSE(start->isVisible());
    CHECK_FALSE(end->isVisible());

    INFO(h.warnings.join(QStringLiteral("; ")).toStdString());
    CHECK(h.warnings.isEmpty());
}

TEST_CASE("SongString loop handles: drag snaps to inclusive whole measures (4-7 to 5-6)",
          "[app][songstring]") {
    Harness h;
    h.spy->applyToLoop = true;

    // Shorten 4-7 (0-based 3-6) to 5-7 (0-based 4-6) by dragging handle A near measure 5 start.
    h.dragHandle(h.startHandle(), h.xAt(8.1));
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{4, 6}});
    CHECK(h.spy->previews.back() == std::pair{4, 6});
    CHECK(h.spy->seeks.empty());
    CHECK(h.songString->property("loopFrom").toDouble() == Catch::Approx(8.0));
    CHECK(h.songString->property("loopTo").toDouble() == Catch::Approx(14.0));
    CHECK(h.startHandle()->property("label").toString() == QStringLiteral("Loop start, measure 5"));

    // Shorten 5-7 to 5-6 (0-based 4-5) by dragging handle B near end of measure 6.
    h.spy->clear();
    h.dragHandle(h.endHandle(), h.xAt(11.9));
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{4, 5}});
    CHECK(h.spy->seeks.empty());
    CHECK(h.songString->property("loopFrom").toDouble() == Catch::Approx(8.0));
    CHECK(h.songString->property("loopTo").toDouble() == Catch::Approx(12.0));
    CHECK(h.endHandle()->property("label").toString() == QStringLiteral("Loop end, measure 6"));
    CHECK(h.loopBand()->x() == Catch::Approx(h.xAt(8.0)));
    CHECK(h.loopBand()->width() == Catch::Approx(h.xAt(12.0) - h.xAt(8.0)));

    CHECK(h.warnings.isEmpty());
}

TEST_CASE("SongString loop handles: a press that slips leaves a loop made by beats as it is",
          "[app][songstring]") {
    Harness h;
    // From the third beat of the third measure to the third beat of the sixth.
    h.songString->setProperty("loopFrom", 5.0);
    h.songString->setProperty("loopTo", 11.0);
    QCoreApplication::processEvents();
    for (auto* handle : {h.startHandle(), h.endHandle()}) {
        const QPointF at = handle->mapToScene(QPointF(handle->width() / 2, handle->height() / 2));
        for (const QPointF slip : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 2)}) {
            sendMouse(h.window, QEvent::MouseButtonPress, at);
            sendMouse(h.window, QEvent::MouseMove, at + slip);
            sendMouse(h.window, QEvent::MouseButtonRelease, at + slip);
        }
    }
    CHECK(h.spy->previews.empty());
    CHECK(h.spy->adjusted.empty());
    CHECK(h.warnings.isEmpty());
}

TEST_CASE("SongString loop handles: 1-measure loop, crossing prevention, and song bounds",
          "[app][songstring]") {
    Harness h;
    h.spy->applyToLoop = true;

    // Drag A past B: clamps to [6, 6] (1-measure loop), never crosses.
    h.dragHandle(h.startHandle(), h.xAt(15.5));
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{6, 6}});
    CHECK(h.songString->property("loopFrom").toDouble() == Catch::Approx(12.0));
    CHECK(h.songString->property("loopTo").toDouble() == Catch::Approx(14.0));

    // Drag B before A while at [6, 6]: stays clamped at [6, 6] (no emission since unchanged).
    h.spy->clear();
    h.dragHandle(h.endHandle(), h.xAt(2.0));
    CHECK(h.spy->adjusted.empty());
    CHECK(h.songString->property("loopFrom").toDouble() == Catch::Approx(12.0));
    CHECK(h.songString->property("loopTo").toDouble() == Catch::Approx(14.0));

    // Expand A to song start and B past song end: clamps to [0, 7].
    h.dragHandle(h.startHandle(), -25.0);
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{0, 6}});
    h.spy->clear();
    h.dragHandle(h.endHandle(), 900.0);
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{0, 7}});
    CHECK(h.songString->property("loopFrom").toDouble() == Catch::Approx(0.0));
    CHECK(h.songString->property("loopTo").toDouble() == Catch::Approx(16.0));

    CHECK(h.warnings.isEmpty());
}

TEST_CASE("SongString loop handles: narrow 1-measure loop in a long song keeps handles usable",
          "[app][songstring]") {
    Harness h(64, 1.0);
    h.spy->applyToLoop = true;
    // Set 1-measure loop at measure 20 (about 11px wide on an 800px string).
    h.songString->setProperty("loopFrom", 20.0);
    h.songString->setProperty("loopTo", 21.0);
    QCoreApplication::processEvents();

    QQuickItem* start = h.startHandle();
    QQuickItem* end = h.endHandle();
    CHECK(start->x() + start->width() <= end->x() + 0.01);

    // Dragging A left widens to [15, 20], then dragging B right widens to [15, 25].
    h.dragHandle(start, h.xAt(15.0));
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{15, 20}});
    h.spy->clear();
    h.dragHandle(end, h.xAt(26.0));
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{15, 25}});

    CHECK(h.warnings.isEmpty());
}

TEST_CASE("SongString loop handles: standalone preview persists across sequential drags and Escape "
          "cancels",
          "[app][songstring]") {
    Harness h;
    // Note: applyToLoop stays false (standalone SongString before parent updates loopFrom/loopTo).
    h.dragHandle(h.startHandle(), h.xAt(8.0));
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{4, 6}});
    CHECK(h.loopBand()->x() == Catch::Approx(h.xAt(8.0)));

    // Second drag on B still knows A moved to 4.
    h.spy->clear();
    h.dragHandle(h.endHandle(), h.xAt(12.0));
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{4, 5}});
    CHECK(h.loopBand()->width() == Catch::Approx(h.xAt(12.0) - h.xAt(8.0)));

    // Drag A and cancel with Escape: restores [4, 5] and emits no adjustment on release.
    h.spy->clear();
    QQuickItem* start = h.startHandle();
    const QPointF startScene =
        start->mapToScene(QPointF(start->width() / 2.0, start->height() / 2.0));
    const QPointF targetScene =
        h.songString->mapToScene(QPointF(h.xAt(2.0), h.songString->height() / 2.0));
    sendMouse(h.window, QEvent::MouseButtonPress, startScene);
    sendMouse(h.window, QEvent::MouseMove, targetScene);
    CHECK(h.spy->previews == std::vector<std::pair<int, int>>{{1, 5}});
    sendKey(h.window, Qt::Key_Escape);
    sendMouse(h.window, QEvent::MouseButtonRelease, targetScene);
    CHECK(h.spy->adjusted.empty());
    CHECK(h.loopBand()->x() == Catch::Approx(h.xAt(8.0)));

    CHECK(h.warnings.isEmpty());
}

TEST_CASE("SongString loop handles: click-to-seek outside handles and keyboard stepping",
          "[app][songstring]") {
    Harness h;
    h.spy->applyToLoop = true;

    // Click between the two handles (inside loopBand): seeks, does not adjust loop.
    const QPointF insideBand =
        h.songString->mapToScene(QPointF(h.xAt(10.0), h.songString->height() / 2.0));
    sendMouse(h.window, QEvent::MouseButtonPress, insideBand);
    sendMouse(h.window, QEvent::MouseButtonRelease, insideBand);
    REQUIRE(h.spy->seeks.size() == 1);
    CHECK(h.spy->seeks.front() == Catch::Approx(10.0).margin(0.15));
    CHECK(h.spy->adjusted.empty());

    // Click outside the loop band: seeks.
    h.spy->clear();
    const QPointF outsideBand =
        h.songString->mapToScene(QPointF(h.xAt(2.0), h.songString->height() / 2.0));
    sendMouse(h.window, QEvent::MouseButtonPress, outsideBand);
    sendMouse(h.window, QEvent::MouseButtonRelease, outsideBand);
    REQUIRE(h.spy->seeks.size() == 1);
    CHECK(h.spy->seeks.front() == Catch::Approx(2.0).margin(0.15));
    CHECK(h.spy->adjusted.empty());

    // Keyboard stepping on focused handles adjusts endpoints without seeking.
    h.spy->clear();
    h.startHandle()->forceActiveFocus();
    QCoreApplication::processEvents();
    sendKey(h.window, Qt::Key_Right);
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{4, 6}});
    CHECK(h.spy->seeks.empty());

    h.spy->clear();
    h.endHandle()->forceActiveFocus();
    QCoreApplication::processEvents();
    sendKey(h.window, Qt::Key_Left);
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{4, 5}});
    CHECK(h.spy->seeks.empty());

    // Stepping past each other stays clamped to [4, 4] and [5, 5].
    h.spy->clear();
    sendKey(h.window, Qt::Key_Left);
    sendKey(h.window, Qt::Key_Left); // attempt to cross past A=4
    REQUIRE(h.spy->adjusted == std::vector<std::pair<int, int>>{{4, 4}});

    CHECK(h.warnings.isEmpty());
}

#include "test_song_string_loop.moc"
