// SPDX-License-Identifier: AGPL-3.0-or-later
// Geometry, hit-testing, and interactive MixLaneView behavior for volume and
// pan lanes in the lower panel (ADR-0298).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "lower_panel.hpp"
#include "mix_lane.hpp"
#include "mix_lane_item.hpp"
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
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <QTemporaryDir>
#include <QUrl>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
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
using ghostnote::app::PlayedTime;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::TimeWindow;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MeasureRepeat;
using ghostnote::core::MixChange;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;
using ghostnote::core::Tuplet;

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
    CHECK_FALSE(mixLanePlaceAt(PlayedTime(emptySeq, empty, defaultWin), 20.0).has_value());

    const Song song = plainSong(2); // 4/4 at 120 BPM => 2.0s per measure, beat = 1/4 (0.5s)
    const Sequence sequence(song);
    CHECK_FALSE(mixLanePlaceAt(PlayedTime(sequence, song, defaultWin), -1.0).has_value());
    CHECK_FALSE(mixLanePlaceAt(PlayedTime(sequence, song, defaultWin), 500.0).has_value());

    // Coarse zoom: beat step = 0.5s * 30 px/s = 15 px (< 24 px) -> snaps to beat (1/4).
    const TimeWindow coarse{.start = 0.0, .pixelsPerSecond = 30.0, .width = 200.0};
    const auto beatSnap =
        mixLanePlaceAt(PlayedTime(sequence, song, coarse), 16.0); // 16 / 30 = 0.533s (~1 beat)
    REQUIRE(beatSnap.has_value());
    CHECK(beatSnap->measure == 0);
    CHECK(beatSnap->offset == Fraction{1, 4});

    // Medium zoom: beat step = 0.5s * 120 px/s = 60 px; half-beat (1/8) = 30 px >= 24 -> snaps to
    // 1/8.
    const TimeWindow medium{.start = 0.0, .pixelsPerSecond = 120.0, .width = 600.0};
    const auto eighthSnap =
        mixLanePlaceAt(PlayedTime(sequence, song, medium), 29.0); // 29 / 120 = 0.2417s -> 1/8
    REQUIRE(eighthSnap.has_value());
    CHECK(eighthSnap->measure == 0);
    CHECK(eighthSnap->offset == Fraction{1, 8});

    // Fine zoom: 1/16 step = 0.125s * 240 px/s = 30 px >= 24 -> snaps to 1/16, clamped <
    // measureLength.
    const TimeWindow fine{.start = 0.0, .pixelsPerSecond = 240.0, .width = 1200.0};
    const auto sixteenthSnap = mixLanePlaceAt(PlayedTime(sequence, song, fine),
                                              479.0); // end of measure 0 (2.0s * 240 = 480 px)
    REQUIRE(sixteenthSnap.has_value());
    CHECK(sixteenthSnap->measure == 0);
    CHECK(sixteenthSnap->offset == Fraction{15, 16});
    CHECK(sixteenthSnap->offset < TimeSignature(4, 4).measureLength());
}

TEST_CASE("Mix lane grid placement adapts to tuplets and compound time", "[app][lower]") {
    Song song = plainSong(4); // 4/4 at 120 BPM => 2.0s per measure

    // Measure 0: all eighth-note triplets (1/12 each).
    auto& m0 = song.track(0).staff(0).measure(0).voices[0];
    for (int i = 0; i < 12; ++i) {
        Beat b;
        b.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2));
        b.notes.push_back(Note{.pitch = Pitch::fromMidi(60)});
        m0.beats.push_back(b);
    }

    // Measure 1: mixed — beat 0 straight quarter, beat 1 eighth triplets, beat 2 sixteenth
    // quintuplets (5:4 = 1/20), beat 3 straight quarter.
    auto& m1 = song.track(0).staff(0).measure(1).voices[0];
    {
        Beat q;
        q.duration = Duration(NoteValue::Quarter);
        q.notes.push_back(Note{.pitch = Pitch::fromMidi(60)});
        m1.beats.push_back(q);
    }
    for (int i = 0; i < 3; ++i) {
        Beat t;
        t.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2));
        t.notes.push_back(Note{.pitch = Pitch::fromMidi(62)});
        m1.beats.push_back(t);
    }
    for (int i = 0; i < 5; ++i) {
        Beat p;
        p.duration = Duration(NoteValue::Sixteenth, 0, Tuplet(5, 4));
        p.notes.push_back(Note{.pitch = Pitch::fromMidi(64)});
        m1.beats.push_back(p);
    }
    {
        Beat q;
        q.duration = Duration(NoteValue::Quarter);
        q.notes.push_back(Note{.pitch = Pitch::fromMidi(65)});
        m1.beats.push_back(q);
    }

    // Measure 2: repeats measure 0 (triplet measure via repeatSource).
    song.track(0).staff(0).measure(2).repeat = MeasureRepeat::One;

    // Measure 3: 6/8 with eighth-note duplets (2:3 -> 3/16 each) in beat 0, straight eighths in
    // beat 1.
    song.measureHeader(3).timeSignature = TimeSignature(6, 8);
    auto& m3 = song.track(0).staff(0).measure(3).voices[0];
    for (int i = 0; i < 2; ++i) {
        Beat d;
        d.duration = Duration(NoteValue::Eighth, 0, Tuplet(2, 3));
        d.notes.push_back(Note{.pitch = Pitch::fromMidi(67)});
        m3.beats.push_back(d);
    }
    for (int i = 0; i < 3; ++i) {
        Beat e;
        e.duration = Duration(NoteValue::Eighth);
        e.notes.push_back(Note{.pitch = Pitch::fromMidi(69)});
        m3.beats.push_back(e);
    }

    const Sequence seq(song);

    // Coarse zoom on measure 0 (1/4 = 48 px, 1/12 = 16 px < 24 px): snaps to 1/4, not 1/8.
    const TimeWindow coarse{.start = 0.0, .pixelsPerSecond = 96.0, .width = 400.0};
    const auto m0Coarse = mixLanePlaceAt(PlayedTime(seq, song, coarse), 25.0);
    REQUIRE(m0Coarse.has_value());
    CHECK(m0Coarse->measure == 0);
    CHECK(m0Coarse->offset == Fraction{1, 4});
    const auto m0CoarseZero = mixLanePlaceAt(PlayedTime(seq, song, coarse), 23.0);
    REQUIRE(m0CoarseZero.has_value());
    CHECK(m0CoarseZero->offset == Fraction{0, 1});

    // Medium zoom on measure 0 (1/4 = 72 px, 1/12 = 24 px): snaps to 1/12.
    const TimeWindow med{.start = 0.0, .pixelsPerSecond = 144.0, .width = 800.0};
    const auto m0Trip = mixLanePlaceAt(PlayedTime(seq, song, med), 25.0);
    REQUIRE(m0Trip.has_value());
    CHECK(m0Trip->measure == 0);
    CHECK(m0Trip->offset == Fraction{1, 12});

    // Fine zoom on measure 0 (1/4 = 144 px, 1/24 = 24 px): snaps to 1/24.
    const TimeWindow fine{.start = 0.0, .pixelsPerSecond = 288.0, .width = 1600.0};
    const auto m0SixteenthTrip = mixLanePlaceAt(PlayedTime(seq, song, fine), 23.0);
    REQUIRE(m0SixteenthTrip.has_value());
    CHECK(m0SixteenthTrip->measure == 0);
    CHECK(m0SixteenthTrip->offset == Fraction{1, 24});

    // Mixed measure 1 (starts at 2.0s; at 240 px/s -> 480 px/measure, 1/4 = 120 px, 1/20 = 24 px,
    // 1/16 = 30 px, 1/12 = 40 px):
    const TimeWindow mixedWin{.start = 2.0, .pixelsPerSecond = 240.0, .width = 600.0};
    const PlayedTime mixedTime(seq, song, mixedWin);

    // Beat 0 straight (x = 91 px ~ 3/16 = 90 px).
    const auto straightBeat = mixLanePlaceAt(mixedTime, 91.0);
    REQUIRE(straightBeat.has_value());
    CHECK(straightBeat->measure == 1);
    CHECK(straightBeat->offset == Fraction{3, 16});

    // Beat 1 triplet (x = 120 + 41 = 161 px ~ 1/4 + 1/12 = 1/3).
    const auto tripletBeat = mixLanePlaceAt(mixedTime, 161.0);
    REQUIRE(tripletBeat.has_value());
    CHECK(tripletBeat->measure == 1);
    CHECK(tripletBeat->offset == Fraction{1, 3});

    // Beat 2 quintuplet (x = 240 + 49 = 289 px ~ 1/2 + 2/20 = 3/5).
    const auto quintBeat = mixLanePlaceAt(mixedTime, 289.0);
    REQUIRE(quintBeat.has_value());
    CHECK(quintBeat->measure == 1);
    CHECK(quintBeat->offset == Fraction{3, 5});

    // Measure 2 (repeat of measure 1, starts at 4.0s): beat 1 [72, 144) px repeats measure 1's
    // eighth-triplet beat and snaps to 1/4 + 1/12 = 1/3 at med zoom.
    const TimeWindow repWin{.start = 4.0, .pixelsPerSecond = 144.0, .width = 400.0};
    const auto repPlace = mixLanePlaceAt(PlayedTime(seq, song, repWin), 95.0);
    REQUIRE(repPlace.has_value());
    CHECK(repPlace->measure == 2);
    CHECK(repPlace->offset == Fraction{1, 3});

    // Measure 3 (6/8, starts at 6.0s, length = 1.5s; at 100 px/s -> 3/8 = 75 px, 3/16 = 37.5 px,
    // 1/8 = 25 px):
    const TimeWindow win68{.start = 6.0, .pixelsPerSecond = 100.0, .width = 300.0};
    const PlayedTime time68(seq, song, win68);
    // Beat 0 duplet: x = 38 px (~3/16).
    const auto duplet68 = mixLanePlaceAt(time68, 38.0);
    REQUIRE(duplet68.has_value());
    CHECK(duplet68->measure == 3);
    CHECK(duplet68->offset == Fraction{3, 16});
    // Beat 1 straight 6/8: x = 75 + 26 = 101 px (~3/8 + 1/8 = 1/2).
    const auto straight68 = mixLanePlaceAt(time68, 101.0);
    REQUIRE(straight68.has_value());
    CHECK(straight68->measure == 3);
    CHECK(straight68->offset == Fraction{1, 2});
}

TEST_CASE("Mix lane geometry: stepped, gradual, clipped viewport, repeats, and drag overrides",
          "[app][lower]") {
    constexpr double kHeight = 106.0; // inner 94 px

    SECTION("flat default curve when track has no changes") {
        const Song song = plainSong(2);
        const Sequence sequence(song);
        const TimeWindow window{.start = 0.0, .pixelsPerSecond = 50.0, .width = 300.0};

        const MixLaneGeometry vol =
            mixLaneGeometry(PlayedTime(sequence, song, window), 0, MixParameter::Volume, kHeight);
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
            mixLaneGeometry(PlayedTime(sequence, song, window), 0, MixParameter::Volume, kHeight);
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
        const MixLaneGeometry clipped = mixLaneGeometry(PlayedTime(sequence, song, insideRamp), 0,
                                                        MixParameter::Volume, kHeight);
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
            mixLaneGeometry(PlayedTime(sequence, song, window), 0, MixParameter::Pan, kHeight);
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
        const MixLaneGeometry moved = mixLaneGeometry(PlayedTime(sequence, song, window), 0,
                                                      MixParameter::Pan, kHeight, &moveDrag);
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
        const MixLaneGeometry created = mixLaneGeometry(PlayedTime(sequence, song, window), 0,
                                                        MixParameter::Pan, kHeight, &createDrag);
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
    const MixLaneGeometry beforeDrag = mixLaneGeometry(
        PlayedTime(*doc.sequence(), *doc.song(), win), 0, MixParameter::Volume, view.height());
    REQUIRE(!beforeDrag.points.empty());
    const QPointF dotPos = beforeDrag.points.front().pos;
    const MixChange snapshot = *suddenIt;

    // A click beside its middle whose hand slips a pixel moves nothing.
    const auto held = [&]() -> const MixChange& {
        return *std::ranges::find(doc.song()->track(0).mixChanges(), MixParameter::Volume,
                                  &MixChange::parameter);
    };
    const QPointF beside = dotPos + QPointF(-4.0, 5.0);
    REQUIRE(sendMousePress(view, beside, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, beside + QPointF(-1.0, 0.0), Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, beside + QPointF(-1.0, 0.0), Qt::LeftButton));
    CHECK(held() == snapshot);

    // Dragged straight up from there it keeps its beat, and its distance from
    // the hand.
    REQUIRE(sendMousePress(view, beside, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, beside + QPointF(1.0, -10.0), Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, beside + QPointF(1.0, -10.0), Qt::LeftButton));
    REQUIRE(loaded.laidOut());
    CHECK(held().measure == snapshot.measure);
    CHECK(held().offset == snapshot.offset);
    CHECK(held().value ==
          Approx(mixLaneValue(MixParameter::Volume, dotPos.y() - 10.0, view.height()))
              .margin(0.006)); // to the hundredth
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(held() == snapshot);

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
    const MixLaneGeometry nowGeom = mixLaneGeometry(PlayedTime(*doc.sequence(), *doc.song(), win),
                                                    0, MixParameter::Volume, view.height());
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

TEST_CASE("Mix lane: a pan is written as the tracks write it", "[app][lower]") {
    using ghostnote::app::PanText;
    CHECK(PanText::written(-0.3) == QStringLiteral("30 L"));
    CHECK(PanText::written(0.3) == QStringLiteral("30 R"));
    CHECK(PanText::written(0.004) == QStringLiteral("C"));

    MixLaneView view;
    view.setParameter(QStringLiteral("pan"));
    CHECK(view.maxLabel() == QStringLiteral("100 L"));
    CHECK(view.minLabel() == QStringLiteral("100 R"));

    // The number typed and stepped from is the one shown, on half a percent too.
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import Ghostnote.App
        MixValue { pan: true; value: -0.125; tint: "red" }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    const std::unique_ptr<QObject> value(component.create());
    REQUIRE(value != nullptr);
    CHECK(value->property("text").toString() == QStringLiteral("13 L"));
    CHECK(value->property("number").toInt() == -13);
}

TEST_CASE("Mix lane math: effect parameter scaling, clamping, and formatting", "[app][lower]") {
    using ghostnote::app::effectLaneClampValue;
    using ghostnote::app::effectLaneValue;
    using ghostnote::app::effectLaneY;
    using ghostnote::app::formatEffectName;
    using ghostnote::app::formatEffectParamName;
    using ghostnote::app::formatEffectValue;
    using ghostnote::core::CompressorParameter;
    using ghostnote::core::EffectKind;
    using ghostnote::core::EffectParameter;
    using ghostnote::core::effectParameters;
    using ghostnote::core::EqParameter;
    using ghostnote::core::UtilityParameter;

    const double h = 100.0;
    const auto utilityParams = effectParameters(EffectKind::Utility);
    const EffectParameter& gain = utilityParams[UtilityParameter::kGain];
    CHECK(effectLaneY(gain, gain.max, h) == Approx(kMixLanePad));
    CHECK(effectLaneY(gain, gain.min, h) == Approx(h - kMixLanePad));
    CHECK(effectLaneValue(gain, kMixLanePad, h) == Approx(gain.max));
    CHECK(effectLaneValue(gain, h - kMixLanePad, h) == Approx(gain.min));
    CHECK(formatEffectValue(gain, 3.0) == QStringLiteral("+3.0 dB"));
    CHECK(formatEffectValue(gain, -0.0) == QStringLiteral("0.0 dB"));
    CHECK(formatEffectValue(gain, -6.5) == QStringLiteral("-6.5 dB"));

    const auto eqParams = effectParameters(EffectKind::Equalizer);
    const EffectParameter& freq = eqParams[EqParameter::of(0, EqParameter::kFrequency)];
    const double geoMid = std::sqrt(freq.min * freq.max);
    CHECK(effectLaneY(freq, geoMid, h) == Approx(h * 0.5).margin(0.5));
    CHECK(effectLaneValue(freq, h * 0.5, h) == Approx(geoMid).epsilon(0.01));
    CHECK(formatEffectValue(freq, 440.0).contains(QStringLiteral("Hz")));
    CHECK(formatEffectValue(freq, 2500.0).contains(QStringLiteral("kHz")));

    const EffectParameter& qParam = eqParams[EqParameter::of(0, EqParameter::kQ)];
    const double qMid = std::sqrt(qParam.min * qParam.max);
    CHECK(effectLaneY(qParam, qMid, h) == Approx(h * 0.5).margin(0.5));
    CHECK(formatEffectValue(qParam, 0.707).contains(QStringLiteral("Q")));

    const EffectParameter& phase = utilityParams[UtilityParameter::kPhase];
    CHECK(effectLaneValue(phase, kMixLanePad + 2.0, h) == Approx(1.0));
    CHECK(effectLaneValue(phase, h - kMixLanePad - 2.0, h) == Approx(0.0));
    CHECK(formatEffectValue(phase, 0.0) == QStringLiteral("Off"));
    CHECK(formatEffectValue(phase, 1.0) == QStringLiteral("On"));

    const EffectParameter& shape = eqParams[EqParameter::of(0, EqParameter::kShape)];
    CHECK(effectLaneValue(shape, h * 0.5, h) == Approx(3.0));
    CHECK(effectLaneClampValue(shape, 2.6) == Approx(3.0));
    CHECK(formatEffectValue(shape, 1.0) == QStringLiteral("Bell"));

    const auto compParams = effectParameters(EffectKind::Compressor);
    const EffectParameter& hp = compParams[CompressorParameter::kSidechainHp];
    CHECK(effectLaneY(hp, 500.0, h) == Approx(h * 0.5).margin(0.5));

    // The reverb's decay, in seconds on a log scale (ADR-0345).
    const auto reverbParams = effectParameters(EffectKind::Reverb);
    const EffectParameter& decay = reverbParams[ghostnote::core::ReverbParameter::kDecay];
    CHECK(effectLaneY(decay, std::sqrt(decay.min * decay.max), h) == Approx(h * 0.5).margin(0.5));
    CHECK(formatEffectValue(decay, 1.8) == QStringLiteral("1.8 s"));
    CHECK(formatEffectValue(decay, 12.0) == QStringLiteral("12 s"));
    const EffectParameter& release = compParams[CompressorParameter::kRelease];
    const double relMid = std::sqrt(release.min * release.max);
    CHECK(effectLaneY(release, relMid, h) == Approx(h * 0.5).margin(0.5));
    CHECK(formatEffectValue(release, 150.0) == QStringLiteral("150 ms"));
    // A time from nothing up to 300 ms: 12 ms stand about half-way, not at the
    // bottom, and nothing is still its least.
    const EffectParameter& attack = compParams[CompressorParameter::kAttack];
    REQUIRE(attack.min == 0.0);
    CHECK(effectLaneY(attack, 0.0, h) == Approx(h - kMixLanePad));
    CHECK(effectLaneY(attack, attack.max, h) == Approx(kMixLanePad));
    CHECK(effectLaneY(attack, 12.0, h) == Approx(h * 0.5).margin(1.0));
    CHECK(effectLaneValue(attack, effectLaneY(attack, 12.0, h), h) == Approx(12.0));
    CHECK(effectLaneValue(attack, h - kMixLanePad, h) == 0.0);

    const EffectParameter& ratio = compParams[CompressorParameter::kRatio];
    const double inf = std::numeric_limits<double>::infinity();
    CHECK(effectLaneY(ratio, 1.0, h) == Approx(h - kMixLanePad));
    CHECK(effectLaneY(ratio, 4.0, h) == Approx(h * 0.5));
    CHECK(effectLaneY(ratio, inf, h) == Approx(kMixLanePad));
    CHECK(std::isinf(effectLaneValue(ratio, kMixLanePad, h)));
    CHECK(effectLaneValue(ratio, h * 0.5, h) == Approx(4.0).margin(1e-6));
    CHECK(formatEffectValue(ratio, 4.0) == QStringLiteral("4.0:1"));
    CHECK(formatEffectValue(ratio, inf) == QStringLiteral("\u221E:1"));

    CHECK(formatEffectName(EffectKind::Equalizer) == QStringLiteral("Equalizer"));
    CHECK(
        formatEffectParamName(EffectKind::Equalizer, EqParameter::of(0, EqParameter::kFrequency)) ==
        QStringLiteral("Band 1 Frequency"));
    CHECK(formatEffectParamName(EffectKind::Compressor, CompressorParameter::kThreshold) ==
          QStringLiteral("Threshold"));
}

TEST_CASE("Mix lane geometry: effect parameter holds initial value, ramps, clamps discrete glide, "
          "and supports drag",
          "[app][lower]") {
    using ghostnote::app::effectLaneGeometry;
    using ghostnote::app::effectLaneY;
    using ghostnote::core::ChainPlace;
    using ghostnote::core::Effect;
    using ghostnote::core::EffectChange;
    using ghostnote::core::EffectKind;
    using ghostnote::core::effectParameters;
    using ghostnote::core::UtilityParameter;

    Song song = plainSong(4);
    Effect util = Effect::of(EffectKind::Utility);
    util.values[UtilityParameter::kGain] = -6.0;
    util.changes = {
        {.measure = 0,
         .offset = Fraction{1, 2},
         .parameter = UtilityParameter::kGain,
         .value = 3.0,
         .gradual = true},
        {.measure = 2,
         .offset = Fraction{1, 2},
         .parameter = UtilityParameter::kPhase,
         .value = 1.0,
         .gradual = false},
        {.measure = 1,
         .offset = Fraction{0, 1},
         .parameter = UtilityParameter::kGain,
         .value = -12.0,
         .gradual = false},
    };
    std::swap(util.changes[1], util.changes[2]);
    song.setEffects(ChainPlace::ofTrack(0), {util});
    const Sequence seq(song);
    const TimeWindow win{.start = 0.0, .pixelsPerSecond = 50.0, .width = 400.0};
    const double h = 100.0;
    const auto& gainSpec = effectParameters(EffectKind::Utility)[UtilityParameter::kGain];

    const MixLaneGeometry g =
        effectLaneGeometry(PlayedTime(seq, song, win), 0, 0, UtilityParameter::kGain, h);
    REQUIRE(g.points.size() == 2);
    CHECK(g.points[0].value == Approx(3.0));
    CHECK(g.points[0].gradual);
    CHECK(g.points[1].value == Approx(-12.0));
    REQUIRE(!g.line.empty());
    CHECK(g.line.front().y() == Approx(effectLaneY(gainSpec, -6.0, h)));

    const MixLaneDrag phaseDrag{.moving = true,
                                .fromMeasure = 2,
                                .fromOffset = Fraction{1, 2},
                                .toMeasure = 2,
                                .toOffset = Fraction{1, 2},
                                .value = 1.0,
                                .gradual = true};
    const MixLaneGeometry phaseGeom = effectLaneGeometry(PlayedTime(seq, song, win), 0, 0,
                                                         UtilityParameter::kPhase, h, &phaseDrag);
    REQUIRE(phaseGeom.points.size() == 1);
    CHECK_FALSE(phaseGeom.points[0].gradual);

    const MixLaneDrag drag{.moving = true,
                           .fromMeasure = 0,
                           .fromOffset = Fraction{1, 2},
                           .toMeasure = 0,
                           .toOffset = Fraction{3, 4},
                           .value = 12.0,
                           .gradual = true};
    const MixLaneGeometry dragged =
        effectLaneGeometry(PlayedTime(seq, song, win), 0, 0, UtilityParameter::kGain, h, &drag);
    REQUIRE(dragged.points.size() == 2);
    CHECK(dragged.points[0].offset == Fraction{3, 4});
    CHECK(dragged.points[0].value == Approx(12.0));
}

TEST_CASE("MixLaneView: effect lane paints, clicks, drags, nudges Up/Down, and enforces canGlide",
          "[app][lower]") {
    using ghostnote::core::ChainPlace;
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;

    SongToEdit base("new");
    Song custom = *base.score.song();
    custom.setEffects(ChainPlace::ofTrack(0), {Effect::of(EffectKind::Utility)});

    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("effect_lane.ghost"));
    ghostnote::io::saveNative(custom, std::filesystem::path(path.toStdWString()));

    ScoreDocument doc;
    doc.open(QUrl::fromLocalFile(path));
    const auto waitReady = [&doc] {
        QElapsedTimer clock;
        clock.start();
        while ((doc.status() != ScoreDocument::Status::Ready || doc.busy() ||
                doc.pageCount() == 0 || doc.sequence() == nullptr) &&
               clock.elapsed() < 30000) {
            QCoreApplication::processEvents();
        }
        return doc.status() == ScoreDocument::Status::Ready && !doc.busy() &&
               doc.song() != nullptr && doc.sequence() != nullptr;
    };
    REQUIRE(waitReady());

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
    view.setEffectId(1); // the first effect, numbered 1 by the song (ADR-0415)
    view.setParameter(QStringLiteral("gain"));
    view.setHue(QColor(0x2e, 0x86, 0xde));
    view.setSurface(QColor(Qt::white));
    view.setLineColour(QColor(Qt::gray));
    view.setInk(QColor(Qt::black));

    CHECK(view.canGlide());
    CHECK(view.minLabel() == QStringLiteral("-48.0 dB"));
    CHECK(view.maxLabel() == QStringLiteral("+24.0 dB"));

    QImage img(400, 100, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    {
        QPainter painter(&img);
        view.paint(&painter);
    }
    CHECK(hasInk(img, qRgba(255, 255, 255, 255)));

    // Click and drag creates an EffectChange point in 1 undo step.
    REQUIRE(sendMousePress(view, QPointF(100.0, 30.0), Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(150.0, 20.0), Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, QPointF(150.0, 20.0), Qt::LeftButton));
    REQUIRE(waitReady());
    const auto& fxAfterAdd = doc.song()->track(0).effects().at(0);
    REQUIRE(fxAfterAdd.changes.size() == 1);
    const double valAfterAdd = fxAfterAdd.changes.front().value;

    // Key_Down nudges the selected point downward cleanly.
    REQUIRE(sendKeyPress(view, Qt::Key_Down));
    REQUIRE(waitReady());
    REQUIRE(doc.song()->track(0).effects().at(0).changes.size() == 1);
    CHECK(doc.song()->track(0).effects().at(0).changes.front().value < valAfterAdd);

    // Switch to a discrete Switch parameter ("phase").
    view.setParameter(QStringLiteral("phase"));
    CHECK_FALSE(view.canGlide());
    CHECK(view.minLabel() == QStringLiteral("Off"));
    CHECK(view.maxLabel() == QStringLiteral("On"));

    REQUIRE(sendMousePress(view, QPointF(100.0, 80.0), Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, QPointF(100.0, 80.0), Qt::LeftButton));
    REQUIRE(waitReady());
    REQUIRE(doc.song()->track(0).effects().at(0).changes.size() == 2);
    REQUIRE(sendKeyPress(view, Qt::Key_Up));
    REQUIRE(waitReady());
    bool foundPhaseOn = false;
    for (const auto& c : doc.song()->track(0).effects().at(0).changes) {
        if (c.parameter == ghostnote::core::UtilityParameter::kPhase) {
            foundPhaseOn = (c.value == 1.0 && !c.gradual);
        }
    }
    CHECK(foundPhaseOn);

    // Key_G does NOT toggle gradual on a Switch parameter.
    REQUIRE(sendKeyPress(view, Qt::Key_G));
    for (const auto& c : doc.song()->track(0).effects().at(0).changes) {
        if (c.parameter == ghostnote::core::UtilityParameter::kPhase) {
            CHECK_FALSE(c.gradual);
        }
    }

    // Delete removes the selected point.
    REQUIRE(sendKeyPress(view, Qt::Key_Delete));
    REQUIRE(waitReady());
    CHECK(doc.song()->track(0).effects().at(0).changes.size() == 1);
}

TEST_CASE("MixLaneView: what changed while the lane was hidden shows when it does",
          "[app][lower]") {
    SongToEdit loaded("band.gp");
    ScoreDocument& doc = loaded.score;
    QQuickWindow window;
    window.resize(400, 100);
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.song());
    axis.setWidth(400.0);
    axis.showWholeSong();
    MixLaneView view(window.contentItem());
    view.setSize(QSizeF(400.0, 100.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setParameter(QStringLiteral("volume"));
    const auto painted = [](int before) {
        QElapsedTimer clock;
        clock.start();
        while (MixLaneView::paints() == before && clock.elapsed() < 5000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        return MixLaneView::paints() > before;
    };
    const int none = MixLaneView::paints();
    window.show();
    REQUIRE(painted(none));

    // The frames asked for as it was shown come first.
    const auto rest = [] {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 150) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    };
    view.setVisible(false);
    rest();
    const int hidden = MixLaneView::paints();
    doc.setMixPoint(0, QStringLiteral("volume"), 1, 0, 1, 0.25, false);
    REQUIRE(loaded.laidOut());
    rest();
    CHECK(MixLaneView::paints() == hidden);
    view.setVisible(true);
    CHECK(painted(hidden));
}
