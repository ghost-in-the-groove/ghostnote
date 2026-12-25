// SPDX-License-Identifier: AGPL-3.0-or-later
// Qt Quick item tests for RecordingLaneView: defaults, recording/sync-point
// management, offscreen painting, zero redundant repaints, marker hover/cursor,
// live drag preview with optional attack snapping & Shift bypass, Escape cancel,
// double-click pinning, and Delete/Backspace removal (ADR-0383).
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include "lower_panel.hpp"
#include "recording_lane.hpp"
#include "recording_lane_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QHoverEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointF>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::LowerLanes;
using ghostnote::app::RecordingLaneView;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::PeakPair;
using ghostnote::audio::RecordingPeaks;
using ghostnote::audio::RecordingSyncPoint;

std::shared_ptr<RecordingPeaks> makePeaks(std::size_t bucketCount, std::uint32_t sampleRate = 1000,
                                          std::uint32_t framesPerBucket = 10) {
    auto peaks = std::make_shared<RecordingPeaks>();
    peaks->sampleRate = sampleRate;
    peaks->framesPerBucket = framesPerBucket;
    peaks->totalFrames =
        static_cast<std::uint64_t>(bucketCount) * static_cast<std::uint64_t>(framesPerBucket);
    peaks->buckets.assign(bucketCount, PeakPair{.low = 0, .high = 0});
    return peaks;
}

bool sendHoverMove(QQuickItem& item, const QPointF& pos) {
    QHoverEvent event(QEvent::HoverMove, pos, pos, pos);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMousePress(QQuickItem& item, const QPointF& pos, Qt::MouseButton button,
                    Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QMouseEvent event(QEvent::MouseButtonPress, pos, pos, button, button, modifiers);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMouseMove(QQuickItem& item, const QPointF& pos, Qt::MouseButton button,
                   Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QMouseEvent event(QEvent::MouseMove, pos, pos, Qt::NoButton, button, modifiers);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMouseRelease(QQuickItem& item, const QPointF& pos, Qt::MouseButton button,
                      Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QMouseEvent event(QEvent::MouseButtonRelease, pos, pos, button, Qt::NoButton, modifiers);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMouseDoubleClick(QQuickItem& item, const QPointF& pos, Qt::MouseButton button,
                          Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QMouseEvent event(QEvent::MouseButtonDblClick, pos, pos, button, button, modifiers);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendKeyPress(QQuickItem& item, Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QKeyEvent event(QEvent::KeyPress, key, modifiers);
    return QCoreApplication::sendEvent(&item, &event);
}

bool hasInk(const QImage& image, QRgb background) {
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixel(x, y) != background) {
                return true;
            }
        }
    }
    return false;
}

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

void pump(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QCoreApplication::processEvents();
    }
}

struct DragEvent {
    int measure = -1;
    double recordingSeconds = 0.0;
    bool snapped = false;
};

struct PinEvent {
    int measure = -1;
    double recordingSeconds = 0.0;
};

} // namespace

TEST_CASE("RecordingLaneView: defaults, data setters, painting, and zero redundant repaints",
          "[app][recording_lane_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.typeDigit(5);
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    window.resize(800, 120);

    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(800.0);
    axis.scrollTo(0.0);
    // Use 100 px/s by zooming from default 60 px/s around 0.
    axis.zoomAround(100.0 / axis.pixelsPerSecond(), 0.0);
    REQUIRE(axis.pixelsPerSecond() == Approx(100.0));

    RecordingLaneView view(window.contentItem());
    CHECK(view.axis() == nullptr);
    CHECK(view.document() == nullptr);
    CHECK(view.referenceA4Hz() == Approx(440.0));
    CHECK(view.snapToAttacks());
    CHECK(view.snapRadiusPx() == Approx(10.0));
    CHECK_FALSE(view.hasRecording());
    CHECK(view.recordingName().isEmpty());
    CHECK(view.syncPointCount() == 0);
    CHECK(view.hoveredMeasure() == -1);
    CHECK_FALSE(view.dragging());
    CHECK(view.activeFocusOnTab());
    CHECK(view.cursor().shape() == Qt::ArrowCursor);

    view.setSize(QSizeF(800.0, 96.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setWaveColour(QColor(0x2e, 0x86, 0xde));
    view.setMarkerColour(QColor(0x55, 0x55, 0x55));
    view.setPinnedMarkerColour(QColor(0x6c, 0x4c, 0xf5));
    view.setAttackColour(QColor(0xd9, 0x77, 0x06));
    view.setSurface(QColor(Qt::white));
    view.setLineColour(QColor(Qt::gray));
    view.setInk(QColor(Qt::black));

    // Empty state paints placeholder text cleanly without stealing focus on click.
    const int emptyPaintsBefore = RecordingLaneView::paints();
    QImage emptyImg(800, 96, QImage::Format_ARGB32_Premultiplied);
    emptyImg.fill(Qt::white);
    {
        QPainter painter(&emptyImg);
        view.paint(&painter);
    }
    CHECK(RecordingLaneView::paints() == emptyPaintsBefore + 1);
    CHECK(hasInk(emptyImg, QColor(Qt::white).rgb()));
    sendMousePress(view, QPointF(100.0, 48.0), Qt::LeftButton);
    CHECK_FALSE(view.hasFocus());

    // Reference tuning & snap radius clamp and ignore non-finite values.
    view.setReferenceA4Hz(std::numeric_limits<double>::quiet_NaN());
    CHECK(view.referenceA4Hz() == Approx(440.0));
    view.setReferenceA4Hz(500.0);
    CHECK(view.referenceA4Hz() == Approx(ghostnote::audio::kMaxReferenceA4Hz));
    view.setReferenceA4Hz(440.0);
    view.setSnapRadiusPx(-5.0);
    CHECK(view.snapRadiusPx() == Approx(0.0));
    view.setSnapRadiusPx(std::numeric_limits<double>::infinity());
    CHECK(view.snapRadiusPx() == Approx(0.0));
    view.setSnapRadiusPx(10.0);

    // Attach peaks, sync points, and attack markers -> updates properties and signals.
    auto peaks = makePeaks(800);
    peaks->buckets[100] = PeakPair{.low = -120, .high = 120};
    peaks->buckets[260] = PeakPair{.low = -127, .high = 127};

    int recordingSignals = 0;
    int syncSignals = 0;
    QObject::connect(&view, &RecordingLaneView::recordingChanged,
                     [&recordingSignals] { ++recordingSignals; });
    QObject::connect(&view, &RecordingLaneView::syncPointsChanged,
                     [&syncSignals] { ++syncSignals; });

    view.setRecordingData(peaks,
                          {RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0},
                           RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.0}},
                          {2.60, 1.00}, QStringLiteral("take-1.wav"));
    CHECK(view.hasRecording());
    CHECK(view.recordingName() == QStringLiteral("take-1.wav"));
    CHECK(view.syncPointCount() == 2);
    CHECK(recordingSignals == 1);
    CHECK(syncSignals == 1);
    // Unsorted attack inputs are normalized to ascending order.
    REQUIRE(view.attackSeconds() == std::vector<double>{1.00, 2.60});

    // Paint populated waveform, attacks, and markers.
    QImage waveImg(800, 96, QImage::Format_ARGB32_Premultiplied);
    waveImg.fill(Qt::white);
    {
        QPainter painter(&waveImg);
        view.paint(&painter);
    }
    CHECK(hasInk(waveImg, QColor(Qt::white).rgb()));
    CHECK(waveImg != emptyImg);
    CHECK(!view.geometry().columns.empty());
    CHECK(!view.geometry().markers.empty());
    CHECK(!view.geometry().attacks.empty());

    // Show window, place pointer over empty space (not (0, 0) where marker 0 sits), and settle.
    const auto moveWindowPointer = [&window](const QPointF& pos) {
        QMouseEvent event(QEvent::MouseMove, pos, pos, window.mapToGlobal(pos), Qt::NoButton,
                          Qt::NoButton, Qt::NoModifier);
        return QCoreApplication::sendEvent(&window, &event);
    };
    const int beforeShow = RecordingLaneView::paints();
    window.show();
    REQUIRE(settle([&] { return RecordingLaneView::paints() > beforeShow; }));
    pump(60);
    // Move pointer away from (0, 0) (where marker 0 sits) before capturing the steady-state count.
    moveWindowPointer(QPointF(100.0, 48.0));
    pump(60);
    REQUIRE(view.hoveredMeasure() == -1);
    const int settledPaints = RecordingLaneView::paints();

    // Playback cursor ticks and caret moves must trigger ZERO repaints.
    for (int tick = 1; tick <= 6; ++tick) {
        axis.setPosition(0.15 * static_cast<double>(tick));
        QCoreApplication::processEvents();
    }
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    REQUIRE(loaded.laidOut());
    pump(60);
    CHECK(RecordingLaneView::paints() == settledPaints);

    // Identical setters and size must trigger ZERO repaints.
    view.setSyncPoints({RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0},
                        RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.0}});
    view.setReferenceA4Hz(440.0);
    view.setSnapToAttacks(true);
    view.setSize(QSizeF(800.0, 96.0));
    pump(60);
    CHECK(RecordingLaneView::paints() == settledPaints);

    // Hovering empty space causes zero repaints and keeps ArrowCursor.
    moveWindowPointer(QPointF(120.0, 48.0));
    pump(40);
    CHECK(view.hoveredMeasure() == -1);
    CHECK(view.cursor().shape() == Qt::ArrowCursor);
    CHECK(RecordingLaneView::paints() == settledPaints);

    // Hovering marker 1 updates hoveredMeasure, cursor shape, and repaints once.
    REQUIRE(view.geometry().markers.size() >= 2);
    const double m1X = view.geometry().markers[1].x;
    moveWindowPointer(QPointF(m1X + 2.0, 20.0));
    CHECK(view.hoveredMeasure() == 1);
    CHECK(view.cursor().shape() == Qt::SizeHorCursor);
    REQUIRE(settle([&] { return RecordingLaneView::paints() > settledPaints; }));
    const int hoveredPaints = RecordingLaneView::paints();

    // Moving slightly within the same marker does NOT repaint again.
    moveWindowPointer(QPointF(m1X + 3.0, 30.0));
    pump(40);
    CHECK(RecordingLaneView::paints() == hoveredPaints);

    // Moving the pointer outside the item resets hoveredMeasure and cursor.
    moveWindowPointer(QPointF(100.0, 110.0));
    CHECK(view.hoveredMeasure() == -1);
    CHECK(view.cursor().shape() == Qt::ArrowCursor);
    REQUIRE(settle([&] { return RecordingLaneView::paints() > hoveredPaints; }));

    // Clear recording resets state cleanly.
    view.clearRecording();
    CHECK_FALSE(view.hasRecording());
    CHECK(view.recordingName().isEmpty());
    CHECK(view.syncPointCount() == 0);
    CHECK(recordingSignals == 2);
    CHECK(syncSignals == 2);
}

TEST_CASE("RecordingLaneView: drag preview, attack snap, Shift bypass, Escape, pin, and delete",
          "[app][recording_lane_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.setMeasureCount(4); // 4 measures total (4/4 at 120 BPM = 2.0s each -> 0..8s)
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    window.resize(900, 120);

    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(900.0);
    axis.scrollTo(0.0);
    axis.zoomAround(100.0 / axis.pixelsPerSecond(), 0.0);
    REQUIRE(axis.pixelsPerSecond() == Approx(100.0));

    RecordingLaneView view(window.contentItem());
    view.setSize(QSizeF(900.0, 96.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setSnapToAttacks(true);
    view.setSnapRadiusPx(10.0);

    // Anchors: m0=0.0s, m2=4.8s -> local stretch rate = 1.2x (m1 inferred at 2.40s, x = 200 px).
    // Attack at 2.60s sits at seq = 2.60 / 1.2 = 2.1667s (x = 216.67 px).
    auto peaks = makePeaks(800);
    peaks->buckets[260] = PeakPair{.low = -127, .high = 127};
    const std::vector<RecordingSyncPoint> initialSync{
        RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0},
        RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.8},
    };
    view.setRecordingData(peaks, initialSync, {2.60}, QStringLiteral("drums.wav"));

    // Prime geometry with an offscreen paint.
    QImage frame(900, 96, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::white);
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    REQUIRE(view.geometry().markers.size() >= 3);
    REQUIRE_FALSE(view.geometry().markers[1].pinned);
    CHECK(view.geometry().markers[1].x == Approx(200.0));
    CHECK(view.geometry().markers[1].recordingSeconds == Approx(2.40));

    std::vector<DragEvent> drags;
    std::vector<PinEvent> pins;
    std::vector<int> removals;
    QObject::connect(
        &view, &RecordingLaneView::syncPointDragged,
        [&](int measure, double sec, bool snapped) { drags.push_back({measure, sec, snapped}); });
    QObject::connect(&view, &RecordingLaneView::syncPointPinned,
                     [&](int measure, double sec) { pins.push_back({measure, sec}); });
    QObject::connect(&view, &RecordingLaneView::syncPointRemoved,
                     [&](int measure) { removals.push_back(measure); });

    // 1. Click without moving focuses marker 1 without emitting syncPointDragged.
    const QPointF m1Pos(200.0, 20.0);
    REQUIRE(sendMousePress(view, m1Pos, Qt::LeftButton));
    CHECK(view.dragging());
    CHECK(view.hasFocus());
    CHECK(view.cursor().shape() == Qt::SizeHorCursor);
    REQUIRE(sendMouseRelease(view, m1Pos, Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    CHECK(drags.empty());
    CHECK(view.syncPoints() == initialSync);

    // Nor does one whose hand slips a pixel, though an attack is in reach of the snap.
    view.setSnapRadiusPx(30.0);
    REQUIRE(sendMousePress(view, m1Pos, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, m1Pos + QPointF(1.0, 0.0), Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, m1Pos + QPointF(1.0, 0.0), Qt::LeftButton));
    CHECK(drags.empty());
    view.setSnapRadiusPx(10.0);

    // 2. Drag inferred marker 1 close to attack 2.60s (x=214 -> raw rec = 2.4 + 0.14*1.2 = 2.568s,
    // within 0.12s radius -> snaps to 2.60s!) then cancel with Escape: zero edits emitted!
    REQUIRE(sendMousePress(view, m1Pos, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(214.0, 20.0), Qt::LeftButton));
    CHECK(view.dragging());
    CHECK(view.syncPoints() == initialSync); // not mutated during drag!
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    REQUIRE(view.geometry().markers.size() >= 3);
    CHECK(view.geometry().markers[1].pinned);
    CHECK(view.geometry().markers[1].recordingSeconds == Approx(2.60));
    REQUIRE(view.geometry().attacks.size() == 1);
    CHECK(view.geometry().attacks[0].suggested);

    REQUIRE(sendKeyPress(view, Qt::Key_Escape));
    CHECK_FALSE(view.dragging());
    CHECK(drags.empty());
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    CHECK_FALSE(view.geometry().markers[1].pinned);
    CHECK(view.geometry().markers[1].recordingSeconds == Approx(2.40));
    CHECK_FALSE(view.geometry().attacks[0].suggested);

    // 3. Drag marker 1 with snap enabled and release -> emits syncPointDragged(1, 2.60, true).
    REQUIRE(sendMousePress(view, m1Pos, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(214.0, 20.0), Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, QPointF(214.0, 20.0), Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    REQUIRE(drags.size() == 1);
    CHECK(drags.back().measure == 1);
    CHECK(drags.back().recordingSeconds == Approx(2.60));
    CHECK(drags.back().snapped);
    CHECK(view.syncPoints() == initialSync); // still decoupled until controller applies it!

    // 4. Drag marker 1 with Shift held -> bypasses attack snap!
    drags.clear();
    REQUIRE(sendMousePress(view, m1Pos, Qt::LeftButton, Qt::ShiftModifier));
    REQUIRE(sendMouseMove(view, QPointF(214.0, 20.0), Qt::LeftButton, Qt::ShiftModifier));
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    CHECK_FALSE(view.geometry().attacks[0].suggested);
    CHECK(view.geometry().markers[1].recordingSeconds == Approx(2.40 + 0.14 * 1.2));
    REQUIRE(sendMouseRelease(view, QPointF(214.0, 20.0), Qt::LeftButton, Qt::ShiftModifier));
    REQUIRE(drags.size() == 1);
    CHECK(drags.back().measure == 1);
    CHECK(drags.back().recordingSeconds == Approx(2.40 + 0.14 * 1.2));
    CHECK_FALSE(drags.back().snapped);

    // 5. Double-clicking an inferred marker emits syncPointPinned.
    REQUIRE(sendMouseDoubleClick(view, m1Pos, Qt::LeftButton));
    REQUIRE(pins.size() == 1);
    CHECK(pins.back().measure == 1);
    CHECK(pins.back().recordingSeconds == Approx(2.40));

    // 6. Delete/Backspace on unpinned marker does NOT emit syncPointRemoved;
    // on pinned focused or hovered marker DOES emit syncPointRemoved.
    REQUIRE(sendKeyPress(view, Qt::Key_Delete));
    CHECK(removals.empty());

    // Apply sync point at measure 1 (simulating parent controller commit).
    view.setSyncPoints({RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0},
                        RecordingSyncPoint{.measure = 1, .recordingSeconds = 2.60},
                        RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.8}});
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    REQUIRE(view.geometry().markers[1].pinned);

    // Focused pinned marker 1 + Delete emits syncPointRemoved(1).
    REQUIRE(sendKeyPress(view, Qt::Key_Delete));
    REQUIRE(removals == std::vector<int>{1});

    // Clear focus via Escape, hover pinned marker 2 at x=400, press Backspace -> emits 2.
    REQUIRE(sendKeyPress(view, Qt::Key_Escape));
    CHECK_FALSE(view.focusedMeasure().has_value());
    sendHoverMove(view, QPointF(400.0, 20.0));
    CHECK(view.hoveredMeasure() == 2);
    REQUIRE(sendKeyPress(view, Qt::Key_Backspace));
    REQUIRE(removals == std::vector<int>{1, 2});

    // Left/Right keyboard navigation cycles focusedMeasure across visible markers.
    REQUIRE(sendKeyPress(view, Qt::Key_Right));
    REQUIRE(view.focusedMeasure().has_value());
    CHECK(*view.focusedMeasure() == 0);
    REQUIRE(sendKeyPress(view, Qt::Key_Right));
    CHECK(*view.focusedMeasure() == 1);
    REQUIRE(sendKeyPress(view, Qt::Key_Left));
    CHECK(*view.focusedMeasure() == 0);

    // Dark theme painting differs cleanly and Speed Trainer keeps drag alignment exact.
    view.setSurface(QColor(0x1c, 0x1b, 0x20));
    view.setWaveColour(QColor(0x6c, 0x8e, 0xf5));
    view.setInk(QColor(0xf2, 0xf0, 0xeb));
    QImage darkFrame(900, 96, QImage::Format_ARGB32_Premultiplied);
    darkFrame.fill(QColor(0x1c, 0x1b, 0x20));
    {
        QPainter painter(&darkFrame);
        view.paint(&painter);
    }
    CHECK(hasInk(darkFrame, QColor(0x1c, 0x1b, 0x20).rgb()));
    CHECK(darkFrame != frame);

    doc.setSpeed(75);
    REQUIRE(loaded.laidOut());
    drags.clear();
    view.setSyncPoints(initialSync);
    {
        QPainter painter(&darkFrame);
        view.paint(&painter);
    }
    REQUIRE(view.geometry().markers.size() >= 3);
    CHECK(view.geometry().markers[1].x == Approx(200.0));
    REQUIRE(sendMousePress(view, m1Pos, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(214.0, 20.0), Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, QPointF(214.0, 20.0), Qt::LeftButton));
    REQUIRE(drags.size() == 1);
    CHECK(drags.back().measure == 1);
    CHECK(drags.back().recordingSeconds == Approx(2.60));
    CHECK(drags.back().snapped);
}

TEST_CASE("RecordingLaneView: the arrows go past a repeat, and Enter pins the time reached",
          "[app][recording_lane_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.setMeasureCount(4);
    REQUIRE(loaded.laidOut());
    doc.setRepeats(1, {{QStringLiteral("start"), true}, {QStringLiteral("times"), 2}});
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    TimeAxis axis;
    axis.setWidth(900.0);
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    RecordingLaneView view(window.contentItem());
    view.setSize(QSizeF(900.0, 96.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setRecordingData(makePeaks(1200), {{.measure = 0, .recordingSeconds = 0.0}}, {},
                          QStringLiteral("drums.wav"));
    QImage frame(900, 96, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&frame);
    view.paint(&painter);
    const std::size_t markers = view.geometry().markers.size();
    REQUIRE(markers == 5); // 1 2 2 3 4

    std::vector<PinEvent> pins;
    QObject::connect(&view, &RecordingLaneView::syncPointPinned,
                     [&](int measure, double sec) { pins.push_back({measure, sec}); });
    for (std::size_t at = 0; at < markers; ++at) {
        REQUIRE(sendKeyPress(view, Qt::Key_Right));
        REQUIRE(sendKeyPress(view, Qt::Key_Return));
        REQUIRE(pins.size() == at + 1);
        CHECK(pins[at].measure == static_cast<int>(view.geometry().markers[at].measure));
        CHECK(pins[at].recordingSeconds == view.geometry().markers[at].recordingSeconds);
    }
}

TEST_CASE("RecordingLaneView: right-click contextMenuRequested across empty, unpinned, and pinned",
          "[app][recording_lane_view]") {
    struct ContextEvent {
        double x = 0.0;
        double y = 0.0;
        bool hasRecording = false;
        int measure = -1;
        bool pinned = false;
        double recordingSeconds = 0.0;
    };

    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.setMeasureCount(4); // 4 measures at 120 BPM (2.0s each)
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    window.resize(900, 120);

    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(900.0);
    axis.scrollTo(0.0);
    axis.zoomAround(100.0 / axis.pixelsPerSecond(), 0.0);
    REQUIRE(axis.pixelsPerSecond() == Approx(100.0));

    RecordingLaneView view(window.contentItem());
    view.setSize(QSizeF(900.0, 96.0));
    view.setAxis(&axis);
    view.setDocument(&doc);

    std::vector<ContextEvent> events;
    QObject::connect(
        &view, &RecordingLaneView::contextMenuRequested,
        [&](double x, double y, bool hasRecording, int measure, bool pinned, double recSec) {
            events.push_back(ContextEvent{
                .x = x,
                .y = y,
                .hasRecording = hasRecording,
                .measure = measure,
                .pinned = pinned,
                .recordingSeconds = recSec,
            });
        });

    // 1. Empty recording: emits hasRecording=false, measure=-1, pinned=false, recordingSeconds=0.
    REQUIRE(sendMousePress(view, QPointF(150.0, 40.0), Qt::RightButton));
    CHECK_FALSE(view.hasFocus());
    REQUIRE(events.size() == 1);
    CHECK(events.back().x == Approx(150.0));
    CHECK(events.back().y == Approx(40.0));
    CHECK_FALSE(events.back().hasRecording);
    CHECK(events.back().measure == -1);
    CHECK_FALSE(events.back().pinned);
    CHECK(events.back().recordingSeconds == Approx(0.0));

    // Populate recording with anchors m0=0.0s, m2=4.8s -> 1.2x stretch (m1 inferred at 2.40s,
    // x=200).
    auto peaks = makePeaks(800);
    peaks->buckets[260] = PeakPair{.low = -127, .high = 127};
    view.setRecordingData(peaks,
                          {RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0},
                           RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.8}},
                          {2.60}, QStringLiteral("take.wav"));

    QImage frame(900, 96, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::white);
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }

    // 2. Unpinned measure space: right-click at x=250 (2.5s written in m1 -> 2.5 * 1.2 = 3.0s).
    events.clear();
    REQUIRE(sendMousePress(view, QPointF(250.0, 52.0), Qt::RightButton));
    CHECK(view.hasFocus());
    REQUIRE(events.size() == 1);
    CHECK(events.back().x == Approx(250.0));
    CHECK(events.back().y == Approx(52.0));
    CHECK(events.back().hasRecording);
    CHECK(events.back().measure == 1);
    CHECK_FALSE(events.back().pinned);
    CHECK(events.back().recordingSeconds == Approx(3.0));

    // 3. Inferred marker hit at x=200 -> measure=1, pinned=false, recordingSeconds=2.40.
    events.clear();
    REQUIRE(sendMousePress(view, QPointF(202.0, 18.0), Qt::RightButton));
    REQUIRE(events.size() == 1);
    CHECK(events.back().x == Approx(202.0));
    CHECK(events.back().y == Approx(18.0));
    CHECK(events.back().hasRecording);
    CHECK(events.back().measure == 1);
    CHECK_FALSE(events.back().pinned);
    CHECK(events.back().recordingSeconds == Approx(2.40));

    // 4. Pinned marker hit at x=400 (m2=4.80s) -> measure=2, pinned=true, recordingSeconds=4.80.
    events.clear();
    REQUIRE(sendMousePress(view, QPointF(398.0, 16.0), Qt::RightButton));
    REQUIRE(events.size() == 1);
    CHECK(events.back().x == Approx(398.0));
    CHECK(events.back().y == Approx(16.0));
    CHECK(events.back().hasRecording);
    CHECK(events.back().measure == 2);
    CHECK(events.back().pinned);
    CHECK(events.back().recordingSeconds == Approx(4.80));

    // 5. Speed Trainer active (50% speed) + active drag cancellation on right-click.
    doc.setSpeed(50);
    REQUIRE(loaded.laidOut());
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    REQUIRE(sendMousePress(view, QPointF(200.0, 20.0), Qt::LeftButton));
    CHECK(view.dragging());
    events.clear();
    REQUIRE(sendMousePress(view, QPointF(450.0, 30.0), Qt::RightButton));
    CHECK_FALSE(view.dragging());
    REQUIRE(events.size() == 1);
    CHECK(events.back().hasRecording);
    CHECK(events.back().measure == 2);
    CHECK(events.back().pinned);
    // At x=450 px (4.5s written -> 0.5s into m2 where m2..m4 has baseRate 1.0), rec = 4.8 + 0.5
    // = 5.3s.
    CHECK(events.back().recordingSeconds == Approx(5.30));
}
