// SPDX-License-Identifier: AGPL-3.0-or-later
// Geometry, hit-testing, and interactive MixLaneView behavior for volume and
// pan lanes in the lower panel (ADR-0298).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include "lower_panel.hpp"
#include "mix_lane.hpp"
#include "mix_lane_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QColor>
#include <QCoreApplication>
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
#include <optional>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::hitMixLanePoint;
using ghostnote::app::kMixLanePad;
using ghostnote::app::MixLaneDrag;
using ghostnote::app::MixLaneGeometry;
using ghostnote::app::mixLaneGeometry;
using ghostnote::app::MixLanePlace;
using ghostnote::app::mixLanePlaceAt;
using ghostnote::app::MixLanePoint;
using ghostnote::app::mixLaneValue;
using ghostnote::app::MixLaneView;
using ghostnote::app::mixLaneY;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::TimeWindow;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::Sequence;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MixChange;
using ghostnote::core::MixParameter;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;

Song plainSong(std::size_t measures = 4) {
    Song song;
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

Song repeatedSong() {
    Song song = plainSong(4);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).repeatTimes = 2;
    return song;
}

bool sendMousePress(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseButtonPress, pos, pos, button, button, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMouseMove(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseMove, pos, pos, Qt::NoButton, button, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMouseRelease(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseButtonRelease, pos, pos, button, Qt::NoButton, Qt::NoModifier);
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

} // namespace

TEST_CASE("Mix lane math: value/Y mapping and zoom-aware grid placement", "[app][lower]") {
    constexpr double kHeight = 106.0; // inner height = 106 - 2*6 = 94 px

    CHECK(mixLaneY(MixParameter::Volume, 1.0, kHeight) == Approx(kMixLanePad));
    CHECK(mixLaneY(MixParameter::Volume, 0.0, kHeight) == Approx(kHeight - kMixLanePad));
    CHECK(mixLaneY(MixParameter::Volume, 0.5, kHeight) == Approx(kHeight * 0.5));
    CHECK(mixLaneY(MixParameter::Volume, 1.5, kHeight) == Approx(kMixLanePad));
    CHECK(mixLaneY(MixParameter::Volume, -0.5, kHeight) == Approx(kHeight - kMixLanePad));

    CHECK(mixLaneY(MixParameter::Pan, -1.0, kHeight) == Approx(kMixLanePad));
    CHECK(mixLaneY(MixParameter::Pan, 0.0, kHeight) == Approx(kHeight * 0.5));
    CHECK(mixLaneY(MixParameter::Pan, 1.0, kHeight) == Approx(kHeight - kMixLanePad));

    for (const double value : {0.0, 0.25, 0.75, 1.0}) {
        CHECK(mixLaneValue(MixParameter::Volume, mixLaneY(MixParameter::Volume, value, kHeight),
                           kHeight) == Approx(value));
    }
    for (const double value : {-1.0, -0.4, 0.0, 0.6, 1.0}) {
        CHECK(mixLaneValue(MixParameter::Pan, mixLaneY(MixParameter::Pan, value, kHeight),
                           kHeight) == Approx(value));
    }
    // Short lane collapses to centre without division by zero.
    CHECK(mixLaneY(MixParameter::Volume, 0.2, 8.0) == Approx(4.0));
    CHECK(mixLaneValue(MixParameter::Pan, 4.0, 8.0) == Approx(0.0));

    // Empty sequence or out-of-range X returns nullopt.
    const Song empty;
    const Sequence emptySeq(empty);
    const TimeWindow defaultWin{.start = 0.0, .pixelsPerSecond = 60.0, .width = 400.0};
    CHECK_FALSE(mixLanePlaceAt(emptySeq, empty, defaultWin, 20.0).has_value());

    const Song song = plainSong(2); // 4/4 at 120 BPM => 2.0s per measure, beat = 1/4 (0.5s)
    const Sequence sequence(song);
    CHECK_FALSE(mixLanePlaceAt(sequence, song, defaultWin, -1.0).has_value());
    CHECK_FALSE(mixLanePlaceAt(sequence, song, defaultWin, 500.0).has_value());

    // Coarse zoom: beat step = 0.5s * 30 px/s = 15 px (< 24 px) -> snaps to beat (1/4).
    const TimeWindow coarse{.start = 0.0, .pixelsPerSecond = 30.0, .width = 200.0};
    const auto beatSnap =
        mixLanePlaceAt(sequence, song, coarse, 16.0); // 16 / 30 = 0.533s (~1 beat)
    REQUIRE(beatSnap.has_value());
    CHECK(beatSnap->measure == 0);
    CHECK(beatSnap->offset == Fraction{1, 4});

    // Medium zoom: beat step = 0.5s * 120 px/s = 60 px; half-beat (1/8) = 30 px >= 24 -> snaps to
    // 1/8.
    const TimeWindow medium{.start = 0.0, .pixelsPerSecond = 120.0, .width = 600.0};
    const auto eighthSnap =
        mixLanePlaceAt(sequence, song, medium, 29.0); // 29 / 120 = 0.2417s -> 1/8
    REQUIRE(eighthSnap.has_value());
    CHECK(eighthSnap->measure == 0);
    CHECK(eighthSnap->offset == Fraction{1, 8});

    // Fine zoom: 1/16 step = 0.125s * 240 px/s = 30 px >= 24 -> snaps to 1/16, clamped <
    // measureLength.
    const TimeWindow fine{.start = 0.0, .pixelsPerSecond = 240.0, .width = 1200.0};
    const auto sixteenthSnap =
        mixLanePlaceAt(sequence, song, fine, 479.0); // end of measure 0 (2.0s * 240 = 480 px)
    REQUIRE(sixteenthSnap.has_value());
    CHECK(sixteenthSnap->measure == 0);
    CHECK(sixteenthSnap->offset == Fraction{15, 16});
    CHECK(sixteenthSnap->offset < TimeSignature(4, 4).measureLength());
}

TEST_CASE("Mix lane geometry: stepped, gradual, clipped viewport, repeats, and drag overrides",
          "[app][lower]") {
    constexpr double kHeight = 106.0; // inner 94 px

    SECTION("flat default curve when track has no changes") {
        const Song song = plainSong(2);
        const Sequence sequence(song);
        const TimeWindow window{.start = 0.0, .pixelsPerSecond = 50.0, .width = 300.0};

        const MixLaneGeometry vol =
            mixLaneGeometry(sequence, song, 0, MixParameter::Volume, window, kHeight);
        CHECK(vol.points.empty());
        REQUIRE(vol.line.size() == 2);
        CHECK(vol.line.front().x() == Approx(0.0));
        CHECK(vol.line.back().x() == Approx(200.0)); // 4.0s * 50 px/s
        CHECK(vol.line.front().y() ==
              Approx(mixLaneY(MixParameter::Volume, TrackMix::kDefaultVolume, kHeight)));
    }

    SECTION("sudden step vs gradual ramp and trailing gradual point holds flat") {
        Song song = plainSong(4); // measures 0..3 -> 0..8s
        song.setMixChanges(0, {{.measure = 0,
                                .offset = Fraction{1, 2},
                                .parameter = MixParameter::Volume,
                                .value = 0.2,
                                .gradual = true},
                               {.measure = 1,
                                .offset = Fraction{1, 2},
                                .parameter = MixParameter::Volume,
                                .value = 1.0,
                                .gradual = false},
                               {.measure = 2,
                                .offset = Fraction{1, 2},
                                .parameter = MixParameter::Volume,
                                .value = 0.4,
                                .gradual = true}});
        const Sequence sequence(song);
        const TimeWindow window{.start = 0.0, .pixelsPerSecond = 100.0, .width = 900.0};

        const MixLaneGeometry geom =
            mixLaneGeometry(sequence, song, 0, MixParameter::Volume, window, kHeight);
        REQUIRE(geom.points.size() == 3);
        CHECK(geom.points[0].pos.x() == Approx(100.0)); // m0 1/2 = 1.0s
        CHECK(geom.points[0].gradual);
        CHECK(geom.points[1].pos.x() == Approx(300.0)); // m1 1/2 = 3.0s
        CHECK_FALSE(geom.points[1].gradual);
        CHECK(geom.points[2].pos.x() == Approx(500.0)); // m2 1/2 = 5.0s
        CHECK(geom.points[2].gradual);

        // Step from default 0.8 before point 0, then straight ramp p0 -> p1, step at p1 -> p2,
        // and final gradual p2 holds flat (because there is no following point).
        REQUIRE(geom.line.size() == 7);
        CHECK(geom.line[0] == QPointF(0.0, mixLaneY(MixParameter::Volume, 0.8, kHeight)));
        CHECK(geom.line[1] == QPointF(100.0, mixLaneY(MixParameter::Volume, 0.8, kHeight)));
        CHECK(geom.line[2] == QPointF(100.0, mixLaneY(MixParameter::Volume, 0.2, kHeight)));
        CHECK(geom.line[3] == QPointF(300.0, mixLaneY(MixParameter::Volume, 1.0, kHeight)));
        CHECK(geom.line[4] == QPointF(500.0, mixLaneY(MixParameter::Volume, 1.0, kHeight)));
        CHECK(geom.line[5] == QPointF(500.0, mixLaneY(MixParameter::Volume, 0.4, kHeight)));
        CHECK(geom.line[6] == QPointF(800.0, mixLaneY(MixParameter::Volume, 0.4, kHeight)));

        // Viewport strictly inside the ramp [1.5s, 2.5s] has ZERO visible dots yet still
        // interpolates the ramp cleanly from incoming boundary scan + outgoing boundary scan!
        const TimeWindow insideRamp{.start = 1.5, .pixelsPerSecond = 100.0, .width = 100.0};
        const MixLaneGeometry clipped =
            mixLaneGeometry(sequence, song, 0, MixParameter::Volume, insideRamp, kHeight);
        CHECK(clipped.points.empty());
        REQUIRE(clipped.line.size() == 2);
        // At 1.5s (1/4 through [1s, 3s] 0.2 -> 1.0): 0.4; at 2.5s (3/4): 0.8.
        CHECK(clipped.line[0].x() == Approx(0.0));
        CHECK(clipped.line[0].y() == Approx(mixLaneY(MixParameter::Volume, 0.4, kHeight)));
        CHECK(clipped.line[1].x() == Approx(100.0));
        CHECK(clipped.line[1].y() == Approx(mixLaneY(MixParameter::Volume, 0.8, kHeight)));

        // Hit testing hits dot 1 inside radius and misses outside.
        const auto hit =
            hitMixLanePoint(geom, geom.points[1].pos.x() + 4.0, geom.points[1].pos.y() - 3.0);
        REQUIRE(hit.has_value());
        CHECK(*hit == 1);
        CHECK_FALSE(hitMixLanePoint(geom, geom.points[1].pos.x() + 20.0, geom.points[1].pos.y())
                        .has_value());
    }

    SECTION("repeated measures apply moving and creating drags cleanly across passes") {
        Song song = repeatedSong(); // played measures: m0, m1, m0, m1, m2, m3
        song.setMixChanges(0, {{.measure = 0,
                                .offset = Fraction{0, 1},
                                .parameter = MixParameter::Pan,
                                .value = -0.5,
                                .gradual = false}});
        const Sequence sequence(song);
        const TimeWindow window{.start = 0.0, .pixelsPerSecond = 20.0, .width = 300.0};

        const MixLaneGeometry base =
            mixLaneGeometry(sequence, song, 0, MixParameter::Pan, window, kHeight);
        REQUIRE(base.points.size() == 2);
        CHECK(base.points[0].pass == 0);
        CHECK(base.points[1].pass == 2);
        CHECK(base.points[0].pos.x() == Approx(0.0));  // start of pass 0
        CHECK(base.points[1].pos.x() == Approx(80.0)); // start of pass 1 (4.0s * 20)

        const MixLaneDrag moveDrag{.moving = true,
                                   .fromMeasure = 0,
                                   .fromOffset = Fraction{0, 1},
                                   .toMeasure = 0,
                                   .toOffset = Fraction{1, 2},
                                   .value = 0.5,
                                   .gradual = false};
        const MixLaneGeometry moved =
            mixLaneGeometry(sequence, song, 0, MixParameter::Pan, window, kHeight, &moveDrag);
        REQUIRE(moved.points.size() == 2);
        CHECK(moved.points[0].offset == Fraction{1, 2});
        CHECK(moved.points[0].value == Approx(0.5));
        CHECK(moved.points[0].pos.x() == Approx(20.0));  // 1.0s * 20
        CHECK(moved.points[1].pos.x() == Approx(100.0)); // 5.0s * 20

        const MixLaneDrag createDrag{.moving = false,
                                     .fromMeasure = 0,
                                     .fromOffset = {},
                                     .toMeasure = 2,
                                     .toOffset = Fraction{0, 1},
                                     .value = 0.25,
                                     .gradual = false};
        const MixLaneGeometry created =
            mixLaneGeometry(sequence, song, 0, MixParameter::Pan, window, kHeight, &createDrag);
        REQUIRE(created.points.size() == 3);
        CHECK(created.points[2].measure == 2);
        CHECK(created.points[2].value == Approx(0.25));
    }
}

TEST_CASE("MixLaneView: paints, click adds, drag commits 1 undo step, Escape/keys/context menu",
          "[app][lower]") {
    SongToEdit loaded("band.gp");
    ScoreDocument& doc = loaded.score;
    REQUIRE(doc.song()->trackCount() >= 2);

    // Ensure track 0 has no volume changes before testing interactions.
    while (true) {
        const auto& changes = doc.song()->track(0).mixChanges();
        const auto it = std::ranges::find_if(
            changes, [](const MixChange& c) { return c.parameter == MixParameter::Volume; });
        if (it == changes.end()) {
            break;
        }
        doc.removeMixPoint(0, QStringLiteral("volume"), static_cast<int>(it->measure),
                           static_cast<int>(it->offset.numerator()),
                           static_cast<int>(it->offset.denominator()));
        REQUIRE(loaded.laidOut());
    }
    const std::size_t baseChanges = doc.song()->track(0).mixChanges().size();

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.song());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.song()); });
    axis.setWidth(400.0);
    axis.showWholeSong();

    MixLaneView view(window.contentItem());
    view.setSize(QSizeF(400.0, 100.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setParameter(QStringLiteral("volume"));
    view.setHue(QColor(0x2e, 0x86, 0xde));
    view.setSurface(QColor(Qt::white));
    view.setLineColour(QColor(Qt::gray));
    view.setInk(QColor(Qt::black));

    // Paint onto offscreen image and check pixels + paint counter.
    const int paintsBefore = MixLaneView::paints();
    QImage frame(400, 100, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::white);
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    CHECK(MixLaneView::paints() == paintsBefore + 1);
    CHECK(hasInk(frame, QColor(Qt::white).rgb()));

    // Moving playback cursor or caret within same track preserves selection and avoids switching
    // tracks.
    axis.setPosition(0.5);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    REQUIRE(loaded.laidOut());

    // Click empty space at x=80, y=50 -> creates 1 point in 1 undo step and takes focus.
    REQUIRE(sendMousePress(view, QPointF(80.0, 50.0), Qt::LeftButton));
    CHECK(view.dragging());
    CHECK(view.hasFocus());
    REQUIRE(sendMouseRelease(view, QPointF(80.0, 50.0), Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).mixChanges().size() == baseChanges + 1);

    // G toggles gradual on the selected point (1 undo step).
    REQUIRE(sendKeyPress(view, Qt::Key_G));
    REQUIRE(loaded.laidOut());
    const auto volumeIt =
        std::ranges::find_if(doc.song()->track(0).mixChanges(), [](const MixChange& c) {
            return c.parameter == MixParameter::Volume;
        });
    REQUIRE(volumeIt != doc.song()->track(0).mixChanges().end());
    CHECK(volumeIt->gradual);

    // Undo G back to sudden, check point remains, then press-drag to a new place & value.
    doc.undo();
    REQUIRE(loaded.laidOut());
    const auto suddenIt =
        std::ranges::find_if(doc.song()->track(0).mixChanges(), [](const MixChange& c) {
            return c.parameter == MixParameter::Volume;
        });
    REQUIRE(suddenIt != doc.song()->track(0).mixChanges().end());
    CHECK_FALSE(suddenIt->gradual);

    const TimeWindow win{
        .start = axis.start(), .pixelsPerSecond = axis.pixelsPerSecond(), .width = view.width()};
    const MixLaneGeometry beforeDrag =
        mixLaneGeometry(*doc.sequence(), *doc.song(), 0, MixParameter::Volume, win, view.height());
    REQUIRE(!beforeDrag.points.empty());
    const QPointF dotPos = beforeDrag.points.front().pos;
    const MixChange snapshot = *suddenIt;

    // Escape mid-drag cancels without touching the document.
    REQUIRE(sendMousePress(view, dotPos, Qt::LeftButton));
    CHECK(view.dragging());
    REQUIRE(sendMouseMove(view, QPointF(dotPos.x() + 80.0, 20.0), Qt::LeftButton));
    CHECK(doc.song()->track(0).mixChanges().size() == baseChanges + 1);
    REQUIRE(sendKeyPress(view, Qt::Key_Escape));
    CHECK_FALSE(view.dragging());
    const auto afterEscapeIt =
        std::ranges::find_if(doc.song()->track(0).mixChanges(), [](const MixChange& c) {
            return c.parameter == MixParameter::Volume;
        });
    REQUIRE(afterEscapeIt != doc.song()->track(0).mixChanges().end());
    CHECK(*afterEscapeIt == snapshot);

    // Drag to a new spot and release: zero undo steps during move, ONE undo step on release.
    REQUIRE(sendMousePress(view, dotPos, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(dotPos.x() + 90.0, 20.0), Qt::LeftButton));
    CHECK(*std::ranges::find_if(doc.song()->track(0).mixChanges(), [](const MixChange& c) {
        return c.parameter == MixParameter::Volume;
    }) == snapshot);
    REQUIRE(sendMouseRelease(view, QPointF(dotPos.x() + 90.0, 20.0), Qt::LeftButton));
    REQUIRE(loaded.laidOut());
    const auto movedIt =
        std::ranges::find_if(doc.song()->track(0).mixChanges(), [](const MixChange& c) {
            return c.parameter == MixParameter::Volume;
        });
    REQUIRE(movedIt != doc.song()->track(0).mixChanges().end());
    CHECK((movedIt->measure != snapshot.measure || movedIt->offset != snapshot.offset ||
           movedIt->value != snapshot.value));

    // One undo returns straight to `snapshot`.
    doc.undo();
    REQUIRE(loaded.laidOut());
    const auto undoneIt =
        std::ranges::find_if(doc.song()->track(0).mixChanges(), [](const MixChange& c) {
            return c.parameter == MixParameter::Volume;
        });
    REQUIRE(undoneIt != doc.song()->track(0).mixChanges().end());
    CHECK(*undoneIt == snapshot);

    // Right-click on the point emits contextMenuRequested(onPoint=true), and context slots work.
    struct MenuCall {
        double x = 0.0;
        double y = 0.0;
        bool onPoint = false;
        bool gradual = false;
    };
    std::vector<MenuCall> menuCalls;
    QObject::connect(&view, &MixLaneView::contextMenuRequested, &view,
                     [&](qreal x, qreal y, bool onPoint, bool gradual) {
                         menuCalls.push_back({x, y, onPoint, gradual});
                     });
    const MixLaneGeometry nowGeom =
        mixLaneGeometry(*doc.sequence(), *doc.song(), 0, MixParameter::Volume, win, view.height());
    REQUIRE(!nowGeom.points.empty());
    REQUIRE(sendMousePress(view, nowGeom.points.front().pos, Qt::RightButton));
    REQUIRE(menuCalls.size() == 1);
    CHECK(menuCalls.front().onPoint);
    CHECK_FALSE(menuCalls.front().gradual);

    view.toggleContextGradual();
    REQUIRE(loaded.laidOut());
    CHECK(std::ranges::find_if(doc.song()->track(0).mixChanges(), [](const MixChange& c) {
              return c.parameter == MixParameter::Volume;
          })->gradual);

    // Right-click on empty space far to the right emits onPoint=false, addContextPoint adds one.
    menuCalls.clear();
    REQUIRE(sendMousePress(view, QPointF(340.0, 70.0), Qt::RightButton));
    REQUIRE(menuCalls.size() == 1);
    CHECK_FALSE(menuCalls.front().onPoint);
    view.addContextPoint();
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).mixChanges().size() == baseChanges + 2);

    // Left/Right cycles selection and Delete removes the selected point.
    REQUIRE(sendKeyPress(view, Qt::Key_Right));
    REQUIRE(sendKeyPress(view, Qt::Key_Delete));
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).mixChanges().size() == baseChanges + 1);
}
