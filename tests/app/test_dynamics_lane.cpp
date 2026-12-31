// SPDX-License-Identifier: AGPL-3.0-or-later
// Unit, geometry, hit-testing, ScoreDocument score-writing, and interactive
// DynamicsLaneView tests for the lower panel's dynamics lane (ADR-0301).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "dynamics_lane.hpp"
#include "dynamics_lane_item.hpp"
#include "lower_panel.hpp"
#include "score_document.hpp"
#include "settle.hpp"
#include "songs_to_edit.hpp"
#include "symbols_on.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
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

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::DynamicMark;
using ghostnote::app::DynamicsLaneGeometry;
using ghostnote::app::dynamicsLaneGeometry;
using ghostnote::app::DynamicsLaneView;
using ghostnote::app::dynamicsScaleYs;
using ghostnote::app::dynamicsStalkBottom;
using ghostnote::app::dynamicsStalkTop;
using ghostnote::app::dynamicsVelocityAtY;
using ghostnote::app::dynamicsVelocityY;
using ghostnote::app::HairpinWedge;
using ghostnote::app::hitHairpinWedge;
using ghostnote::app::hitVelocityStalk;
using ghostnote::app::kDynamicsMarkBand;
using ghostnote::app::lineAffectsStalk;
using ghostnote::app::lineVelocityAt;
using ghostnote::app::nearestDynamic;
using ghostnote::app::offsetVelocity;
using ghostnote::app::PlayedTime;
using ghostnote::app::scaledVelocity;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::TimeWindow;
using ghostnote::app::VelocityLineDraft;
using ghostnote::app::VelocityStalk;
using ghostnote::app::testing::putSymbol;
using ghostnote::app::testing::settle;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::Sequence;
using ghostnote::core::Accent;
using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::dynamicVelocity;
using ghostnote::core::Grace;
using ghostnote::core::Hairpin;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MeasureRepeat;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::NoteVelocity;
using ghostnote::core::Pitch;
using ghostnote::core::RollNoteRef;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::VelocityMode;

Note makeNote(int key, Dynamic dyn = Dynamic::MF, Accent accent = Accent::None, bool ghost = false,
              bool tied = false) {
    Note n{.pitch = Pitch::fromMidi(key)};
    n.effects.dynamic = dyn;
    n.effects.accent = accent;
    n.effects.ghost = ghost;
    n.effects.tiedFromPrevious = tied;
    return n;
}

Beat makeBeat(NoteValue val, std::vector<Note> notes = {}, Hairpin hairpin = Hairpin::None) {
    Beat b{.duration = Duration(val), .notes = std::move(notes)};
    b.effects.hairpin = hairpin;
    return b;
}

Song guitarSong(std::size_t measures) {
    Song song;
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                        {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
    song.appendMeasures(measures);
    return song;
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

bool sendHoverMove(QQuickItem& item, const QPointF& pos) {
    QHoverEvent event(QEvent::HoverMove, pos, pos, pos);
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

TEST_CASE("Dynamics lane math: nearestDynamic midpoints and velocity/Y round-trip",
          "[app][lower]") {
    CHECK(nearestDynamic(-10) == Dynamic::PPP);
    CHECK(nearestDynamic(1) == Dynamic::PPP);
    CHECK(nearestDynamic(16) == Dynamic::PPP);
    CHECK(nearestDynamic(24) == Dynamic::PPP);
    CHECK(nearestDynamic(25) == Dynamic::PP);
    CHECK(nearestDynamic(32) == Dynamic::PP);
    CHECK(nearestDynamic(40) == Dynamic::PP);
    CHECK(nearestDynamic(41) == Dynamic::P);
    CHECK(nearestDynamic(56) == Dynamic::P);
    CHECK(nearestDynamic(57) == Dynamic::MP);
    CHECK(nearestDynamic(72) == Dynamic::MP);
    CHECK(nearestDynamic(73) == Dynamic::MF);
    CHECK(nearestDynamic(88) == Dynamic::MF);
    CHECK(nearestDynamic(89) == Dynamic::F);
    CHECK(nearestDynamic(104) == Dynamic::F);
    CHECK(nearestDynamic(105) == Dynamic::FF);
    CHECK(nearestDynamic(119) == Dynamic::FF);
    CHECK(nearestDynamic(120) == Dynamic::FFF);
    CHECK(nearestDynamic(127) == Dynamic::FFF);
    CHECK(nearestDynamic(200) == Dynamic::FFF);

    constexpr double kTop = 24.0;
    constexpr double kBottom = 150.0; // span = 126 px -> exact integer steps
    CHECK(dynamicsVelocityY(127, kTop, kBottom) == Approx(kTop));
    CHECK(dynamicsVelocityY(1, kTop, kBottom) == Approx(kBottom));
    CHECK(dynamicsVelocityY(0, kTop, kBottom) == Approx(kBottom));
    CHECK(dynamicsVelocityY(200, kTop, kBottom) == Approx(kTop));
    CHECK(dynamicsVelocityY(64, kTop, kBottom) == Approx(0.5 * (kTop + kBottom)));

    CHECK(dynamicsVelocityAtY(kTop - 10.0, kTop, kBottom) == 127);
    CHECK(dynamicsVelocityAtY(kTop, kTop, kBottom) == 127);
    CHECK(dynamicsVelocityAtY(kBottom, kTop, kBottom) == 1);
    CHECK(dynamicsVelocityAtY(kBottom + 10.0, kTop, kBottom) == 1);

    for (int vel = 1; vel <= 127; ++vel) {
        CHECK(dynamicsVelocityAtY(dynamicsVelocityY(vel, kTop, kBottom), kTop, kBottom) == vel);
    }

    // Collapsed height avoids division by zero and stays clamped.
    CHECK(dynamicsVelocityY(80, 30.0, 30.0) == Approx(30.0));
    const int collapsed = dynamicsVelocityAtY(30.0, 30.0, 30.0);
    CHECK(collapsed >= 1);
    CHECK(collapsed <= 127);

    // Velocity transform helpers: scale, offset, line interpolation, and stalk matching.
    CHECK(scaledVelocity(80, 1.25) == 100);
    CHECK(scaledVelocity(81, 0.75) == 61);
    CHECK(scaledVelocity(127, 1.1) == 127);
    CHECK(scaledVelocity(1, 0.5) == 1);
    CHECK(scaledVelocity(80, 0.0) == 1);
    CHECK(scaledVelocity(80, std::numeric_limits<double>::quiet_NaN()) == 80);

    CHECK(offsetVelocity(80, 15) == 95);
    CHECK(offsetVelocity(80, -15) == 65);
    CHECK(offsetVelocity(120, 20) == 127);
    CHECK(offsetVelocity(10, -20) == 1);

    CHECK(lineVelocityAt(100.0, 100.0, 40, 200.0, 100) == 40);
    CHECK(lineVelocityAt(150.0, 100.0, 40, 200.0, 100) == 70);
    CHECK(lineVelocityAt(200.0, 100.0, 40, 200.0, 100) == 100);
    // Right-to-left line interpolates cleanly from (x0, v0) to (x1, v1).
    CHECK(lineVelocityAt(150.0, 200.0, 40, 100.0, 100) == 70);
    // Near-vertical line falls back to clamped v1 without dividing by zero.
    CHECK(lineVelocityAt(100.0, 100.0, 40, 100.0, 140) == 127);
    CHECK(lineVelocityAt(100.0, 100.0, 40, 100.0 + 1e-9, -5) == 1);

    const VelocityLineDraft draft{.x0 = 50.0, .v0 = 40, .x1 = 150.0, .v1 = 100};
    VelocityStalk regularStalk{.x = 100.0f, .grace = 0, .selected = false};
    VelocityStalk selectedStalk{.x = 100.0f, .grace = 0, .selected = true};
    VelocityStalk graceStalk{.x = 100.0f, .grace = 1, .selected = true};
    VelocityStalk outsideStalk{.x = 200.0f, .grace = 0, .selected = true};
    CHECK(lineAffectsStalk(regularStalk, draft, false));
    CHECK_FALSE(lineAffectsStalk(regularStalk, draft, true));
    CHECK(lineAffectsStalk(selectedStalk, draft, true));
    CHECK_FALSE(lineAffectsStalk(graceStalk, draft, false));
    CHECK_FALSE(lineAffectsStalk(outsideStalk, draft, false));
}

TEST_CASE("Dynamics lane geometry: stalks, dynamic marks, hairpins, repeats, and hit-testing",
          "[app][lower]") {
    SECTION("stalks carry played velocity, written effects, graces, caret, selection, and "
            "filtering") {
        Song song = guitarSong(3);
        const Staff& staff = song.track(0).staff(0);
        // Add a second track whose notes must be excluded from caretTrack 0 geometry.
        song.addTrack(Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard},
                            {Staff{}}));

        Note accented = staff.frettedNote(3, 5);
        accented.effects.dynamic = Dynamic::MF;
        accented.effects.accent = Accent::Accent;

        Note marcato = staff.frettedNote(3, 7);
        marcato.effects.dynamic = Dynamic::F;
        marcato.effects.accent = Accent::Marcato;

        Note ghost = staff.frettedNote(4, 5);
        ghost.effects.dynamic = Dynamic::MF;
        ghost.effects.ghost = true;

        Note graceParent = staff.frettedNote(2, 5);
        graceParent.effects.dynamic = Dynamic::P;
        Note graceNote = staff.frettedNote(2, 4);
        graceNote.effects.dynamic = Dynamic::PP;
        graceNote.effects.accent = Accent::Accent;

        Beat withGrace = makeBeat(NoteValue::Quarter, {graceParent});
        withGrace.graces.push_back(
            Grace{.duration = Duration(NoteValue::Eighth), .notes = {graceNote}, .onBeat = false});

        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {accented}),
            makeBeat(NoteValue::Quarter, {marcato}),
            makeBeat(NoteValue::Quarter, {ghost}),
            withGrace,
        };
        // Measure 1 is a 1-measure repeat of measure 0.
        song.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;
        // Measure 2 has a quiet note on track 0 and a loud note on track 1.
        Note m2Note = staff.frettedNote(3, 9);
        m2Note.effects.dynamic = Dynamic::FFF;
        song.track(0).staff(0).measure(2).voices[0].beats = {
            makeBeat(NoteValue::Whole, {m2Note}),
        };
        song.track(1).staff(0).measure(2).voices[0].beats = {
            makeBeat(NoteValue::Whole, {makeNote(60, Dynamic::PPP)}),
        };

        const Sequence seq(song);
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 700.0};
        const ghostnote::core::Caret caret{
            .track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 1, .string = 1};
        const std::pair<std::size_t, std::size_t> selection{2, 2};

        const DynamicsLaneGeometry geom =
            dynamicsLaneGeometry(PlayedTime(seq, song, win), 0, caret, selection);
        // m0 (5 notes incl. grace) + m1 repeat (5 notes incl. grace) + m2 (1 note) = 11 stalks.
        REQUIRE(geom.stalks.size() == 11);

        CHECK(geom.stalks[0].dynamic == Dynamic::MF);
        CHECK(geom.stalks[0].accent == Accent::Accent);
        CHECK(geom.stalks[0].velocity == 96); // 80 + 16
        CHECK_FALSE(geom.stalks[0].ghostNote);
        CHECK_FALSE(geom.stalks[0].atCaret);

        CHECK(geom.stalks[1].dynamic == Dynamic::F);
        CHECK(geom.stalks[1].accent == Accent::Marcato);
        CHECK(geom.stalks[1].velocity == 127); // 96 + 32 clamped to 127
        CHECK(geom.stalks[1].atCaret);

        CHECK(geom.stalks[2].ghostNote);
        CHECK(geom.stalks[2].velocity == 48); // 80 - 32

        // Grace note precedes its parent beat and reads its own written effects cleanly.
        CHECK(geom.stalks[3].dynamic == Dynamic::PP);
        CHECK(geom.stalks[3].accent == Accent::Accent);
        CHECK(geom.stalks[3].velocity == 48); // 32 + 16
        CHECK(geom.stalks[4].dynamic == Dynamic::P);
        CHECK(geom.stalks[4].velocity == 48);

        // Repeat measure 1 resolves written measure 0 via repeatSource().
        CHECK(geom.stalks[5].measure == 0);
        CHECK(geom.stalks[5].accent == Accent::Accent);

        // Measure 2 stalk is marked selected.
        CHECK(geom.stalks[10].measure == 2);
        CHECK(geom.stalks[10].dynamic == Dynamic::FFF);
        CHECK(geom.stalks[10].selected);

        // Hit-testing hits stalk head & vertical stem, misses in mark band or far horizontally.
        constexpr double kTop = 24.0;
        constexpr double kBottom = 80.0;
        const double s1y = dynamicsVelocityY(geom.stalks[1].velocity, kTop, kBottom);
        const auto headHit = hitVelocityStalk(geom.stalks, static_cast<double>(geom.stalks[1].x),
                                              s1y, kTop, kBottom);
        REQUIRE(headHit.has_value());
        CHECK(*headHit == 1);

        const auto stemHit = hitVelocityStalk(
            geom.stalks, static_cast<double>(geom.stalks[1].x) + 3.0, 70.0, kTop, kBottom);
        REQUIRE(stemHit.has_value());
        CHECK(*stemHit == 1);

        CHECK_FALSE(
            hitVelocityStalk(geom.stalks, static_cast<double>(geom.stalks[1].x), 5.0, kTop, kBottom)
                .has_value());
        CHECK_FALSE(hitVelocityStalk(geom.stalks, 650.0, 50.0, kTop, kBottom).has_value());
    }

    SECTION("dynamic marks track initial dynamic and viewport incoming transitions") {
        Song song = guitarSong(3); // 4/4 at 120 BPM => 2.0 s/measure
        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Half, {makeNote(60, Dynamic::MF)}),
            makeBeat(NoteValue::Half, {makeNote(62, Dynamic::F)}),
        };
        song.track(0).staff(0).measure(1).voices[0].beats = {
            makeBeat(NoteValue::Half, {makeNote(64, Dynamic::F)}), // stays f (no mark!)
            makeBeat(NoteValue::Half, {makeNote(65, Dynamic::P)}), // changes to p
        };
        song.track(0).staff(0).measure(2).voices[0].beats = {
            makeBeat(NoteValue::Whole, {makeNote(67, Dynamic::P)}), // stays p (no mark!)
        };
        const Sequence seq(song);

        const TimeWindow full{.start = 0.0, .pixelsPerSecond = 50.0, .width = 400.0};
        const DynamicsLaneGeometry fullGeom =
            dynamicsLaneGeometry(PlayedTime(seq, song, full), 0, {}, std::nullopt);
        REQUIRE(fullGeom.marks.size() == 3);
        CHECK(fullGeom.marks[0].dynamic == Dynamic::MF);
        CHECK(fullGeom.marks[0].x == Approx(0.0));
        CHECK(fullGeom.marks[1].dynamic == Dynamic::F);
        CHECK(fullGeom.marks[1].x == Approx(50.0)); // 1.0s * 50
        CHECK(fullGeom.marks[2].dynamic == Dynamic::P);
        CHECK(fullGeom.marks[2].x == Approx(150.0)); // 3.0s * 50

        // Scrolled to measure 1..2 [2.0s, 6.0s]: incoming scan finds `F` in force from m0 beat 1,
        // so m1 beat 0 (`F`) emits NO mark, and m1 beat 1 (`P`) emits one mark!
        const TimeWindow mid{.start = 2.0, .pixelsPerSecond = 50.0, .width = 200.0};
        const DynamicsLaneGeometry midGeom =
            dynamicsLaneGeometry(PlayedTime(seq, song, mid), 0, {}, std::nullopt);
        REQUIRE(midGeom.marks.size() == 1);
        CHECK(midGeom.marks[0].dynamic == Dynamic::P);
        CHECK(midGeom.marks[0].x == Approx(50.0)); // (3.0 - 2.0) * 50
    }

    SECTION("hairpin wedges merge across barlines, repeats, and viewport boundaries") {
        Song song = guitarSong(4); // measures 0..3 -> 0..8s
        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Half, {makeNote(60, Dynamic::P)}, Hairpin::None),
            makeBeat(NoteValue::Half, {makeNote(62, Dynamic::P)}, Hairpin::Crescendo),
        };
        song.track(0).staff(0).measure(1).voices[0].beats = {
            makeBeat(NoteValue::Whole, {makeNote(64, Dynamic::MP)}, Hairpin::Crescendo),
        };
        // Measure 2 repeats measure 1 (so Crescendo continues across barline & repeat!).
        song.track(0).staff(0).measure(2).repeat = MeasureRepeat::One;
        song.track(0).staff(0).measure(3).voices[0].beats = {
            makeBeat(NoteValue::Half, {makeNote(65, Dynamic::F)}, Hairpin::Crescendo),
            makeBeat(NoteValue::Half, {makeNote(67, Dynamic::F)}, Hairpin::Diminuendo),
        };
        const Sequence seq(song);

        const TimeWindow full{.start = 0.0, .pixelsPerSecond = 50.0, .width = 500.0};
        const DynamicsLaneGeometry geom =
            dynamicsLaneGeometry(PlayedTime(seq, song, full), 0, {}, std::nullopt);
        REQUIRE(geom.hairpins.size() == 2);
        CHECK(geom.hairpins[0].kind == Hairpin::Crescendo);
        CHECK(geom.hairpins[0].firstMeasure == 0);
        CHECK(geom.hairpins[0].firstBeat == 1);
        CHECK(geom.hairpins[0].lastMeasure == 3);
        CHECK(geom.hairpins[0].lastBeat == 0);
        CHECK(geom.hairpins[0].x0 == Approx(50.0));  // 1.0s * 50
        CHECK(geom.hairpins[0].x1 == Approx(350.0)); // 7.0s * 50

        CHECK(geom.hairpins[1].kind == Hairpin::Diminuendo);
        CHECK(geom.hairpins[1].firstMeasure == 3);
        CHECK(geom.hairpins[1].firstBeat == 1);
        CHECK(geom.hairpins[1].lastMeasure == 3);
        CHECK(geom.hairpins[1].lastBeat == 1);
        CHECK(geom.hairpins[1].x0 == Approx(350.0));
        CHECK(geom.hairpins[1].x1 == Approx(400.0));

        // Scrolled strictly into the middle of the crescendo (measure 1..2 -> [2.0s, 6.0s]):
        // boundary scan extends firstMeasure/firstBeat back to (0, 1) and lastMeasure/lastBeat
        // forward to (3, 0)!
        const TimeWindow clipped{.start = 2.0, .pixelsPerSecond = 50.0, .width = 200.0};
        const DynamicsLaneGeometry clipGeom =
            dynamicsLaneGeometry(PlayedTime(seq, song, clipped), 0, {}, std::nullopt);
        REQUIRE(clipGeom.hairpins.size() == 1);
        CHECK(clipGeom.hairpins[0].kind == Hairpin::Crescendo);
        CHECK(clipGeom.hairpins[0].firstMeasure == 0);
        CHECK(clipGeom.hairpins[0].firstBeat == 1);
        CHECK(clipGeom.hairpins[0].lastMeasure == 3);
        CHECK(clipGeom.hairpins[0].lastBeat == 0);
        CHECK(clipGeom.hairpins[0].x0 == Approx(-50.0)); // (1.0 - 2.0) * 50
        CHECK(clipGeom.hairpins[0].x1 == Approx(250.0)); // (7.0 - 2.0) * 50

        // Hit-testing wedges works inside [0, markBand] and misses outside.
        const auto hitW = hitHairpinWedge(geom.hairpins, 180.0, 9.0, kDynamicsMarkBand);
        REQUIRE(hitW.has_value());
        CHECK(*hitW == 0);
        CHECK_FALSE(
            hitHairpinWedge(geom.hairpins, 180.0, kDynamicsMarkBand + 4.0, kDynamicsMarkBand)
                .has_value());
        CHECK_FALSE(hitHairpinWedge(geom.hairpins, 20.0, 9.0, kDynamicsMarkBand).has_value());
    }

    SECTION("hairpin wedges on repeated section passes and empty/invalid guards") {
        Song song = guitarSong(2); // 4/4 at 120 BPM -> 2.0 s/measure
        song.measureHeader(0).repeatStart = true;
        song.measureHeader(1).repeatTimes = 2;
        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Whole, {makeNote(60, Dynamic::P)}, Hairpin::Crescendo),
        };
        song.track(0).staff(0).measure(1).voices[0].beats = {
            makeBeat(NoteValue::Whole, {makeNote(62, Dynamic::F)}, Hairpin::Crescendo),
        };
        const Sequence seq(song);

        const TimeWindow full{.start = 0.0, .pixelsPerSecond = 50.0, .width = 500.0};
        const DynamicsLaneGeometry geom =
            dynamicsLaneGeometry(PlayedTime(seq, song, full), 0, {}, std::nullopt);
        // Pass 1 ([0s, 4s)) and pass 2 ([4s, 8s)) produce two distinct wedges rather than merging
        // backwards across the repeat jump.
        REQUIRE(geom.hairpins.size() == 2);
        CHECK(geom.hairpins[0].x0 == Approx(0.0));
        CHECK(geom.hairpins[0].x1 == Approx(200.0));
        CHECK(geom.hairpins[1].x0 == Approx(200.0));
        CHECK(geom.hairpins[1].x1 == Approx(400.0));

        const TimeWindow emptyWidth{.start = 0.0, .pixelsPerSecond = 50.0, .width = 0.0};
        const DynamicsLaneGeometry emptyGeom =
            dynamicsLaneGeometry(PlayedTime(seq, song, emptyWidth), 0, {}, std::nullopt);
        CHECK(emptyGeom.stalks.empty());
        CHECK(emptyGeom.marks.empty());
        CHECK(emptyGeom.hairpins.empty());

        const TimeWindow pastEnd{.start = 20.0, .pixelsPerSecond = 50.0, .width = 200.0};
        const DynamicsLaneGeometry pastGeom =
            dynamicsLaneGeometry(PlayedTime(seq, song, pastEnd), 0, {}, std::nullopt);
        CHECK(pastGeom.stalks.empty());
        CHECK(pastGeom.marks.empty());
        CHECK(pastGeom.hairpins.empty());

        const DynamicsLaneGeometry badTrackGeom =
            dynamicsLaneGeometry(PlayedTime(seq, song, full), 9, {}, std::nullopt);
        CHECK(badTrackGeom.stalks.empty());
        CHECK(badTrackGeom.marks.empty());
        CHECK(badTrackGeom.hairpins.empty());
    }

    SECTION("stalks expose noteIndex, grace, custom velocityOverride, and rollSelection") {
        Song song = guitarSong(2);
        const Staff& staff = song.track(0).staff(0);

        Note chordLow = staff.frettedNote(4, 5);
        chordLow.effects.dynamic = Dynamic::MF;

        Note chordHigh = staff.frettedNote(3, 7);
        chordHigh.effects.dynamic = Dynamic::MF;
        chordHigh.effects.velocity = NoteVelocity{.mode = VelocityMode::Value, .value = 93};

        Note offsetNote = staff.frettedNote(2, 5);
        offsetNote.effects.dynamic = Dynamic::P;
        offsetNote.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = 15};

        Note graceParent = staff.frettedNote(1, 5);
        graceParent.effects.dynamic = Dynamic::MF;
        Note graceNote = staff.frettedNote(1, 3);
        graceNote.effects.dynamic = Dynamic::PP;
        graceNote.effects.velocity = NoteVelocity{.mode = VelocityMode::Value, .value = 41};

        Beat withGrace = makeBeat(NoteValue::Half, {graceParent});
        withGrace.graces.push_back(
            Grace{.duration = Duration(NoteValue::Eighth), .notes = {graceNote}, .onBeat = false});

        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {chordLow, chordHigh}),
            makeBeat(NoteValue::Quarter, {offsetNote}),
            withGrace,
        };
        song.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;

        const Sequence seq(song);
        const TimeWindow full{.start = 0.0, .pixelsPerSecond = 50.0, .width = 500.0};
        const std::array<RollNoteRef, 1> selected{
            RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .note = 1},
        };

        const DynamicsLaneGeometry geom =
            dynamicsLaneGeometry(PlayedTime(seq, song, full), 0, {}, std::nullopt, selected);
        // m0: 2 chord notes + 1 offset note + 1 grace note + 1 grace parent = 5; m1 repeat = 5.
        REQUIRE(geom.stalks.size() == 10);

        CHECK(geom.stalks[0].noteIndex == 0);
        CHECK(geom.stalks[0].grace == 0);
        CHECK_FALSE(geom.stalks[0].hasCustomVelocity());
        CHECK_FALSE(geom.stalks[0].selected);

        CHECK(geom.stalks[1].noteIndex == 1);
        CHECK(geom.stalks[1].grace == 0);
        CHECK(geom.stalks[1].velocity == 93);
        CHECK(geom.stalks[1].hasCustomVelocity());
        CHECK(geom.stalks[1].velocityOverride ==
              NoteVelocity{.mode = VelocityMode::Value, .value = 93});
        CHECK(geom.stalks[1].ref() == selected[0]);
        CHECK(geom.stalks[1].selected);

        CHECK(geom.stalks[2].noteIndex == 0);
        CHECK(geom.stalks[2].hasCustomVelocity());
        CHECK(geom.stalks[2].velocity == 63); // 48 + 15
        CHECK(geom.stalks[2].velocityOverride ==
              NoteVelocity{.mode = VelocityMode::Offset, .value = 15});
        CHECK_FALSE(geom.stalks[2].selected);

        // Grace note keeps grace > 0 and is NOT selected via RollNoteRef (regular notes only).
        CHECK(geom.stalks[3].grace == 1);
        CHECK(geom.stalks[3].hasCustomVelocity());
        CHECK_FALSE(geom.stalks[3].selected);

        // Repeated measure resolves written measure 0, so chordHigh repeat also reflects selection.
        CHECK(geom.stalks[6].measure == 0);
        CHECK(geom.stalks[6].noteIndex == 1);
        CHECK(geom.stalks[6].ref() == selected[0]);
        CHECK(geom.stalks[6].selected);
    }
}

TEST_CASE("ScoreDocument: setDynamicAt and setHairpinRange write to score as single undo steps",
          "[app][lower]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;

    // Enter 4 notes across measure 0 and 2 notes in measure 1.
    doc.typeDigit(5);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(7);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(9);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(2);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat); // m1 b0
    doc.typeDigit(5);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat); // m1 b1
    doc.typeDigit(7);
    REQUIRE(loaded.laidOut());

    // No-op when setting MF (already MF) or invalid indices.
    const auto songBefore = *doc.song();
    doc.setDynamicAt(0, 0, 0, 0, 0, static_cast<int>(Dynamic::MF));
    doc.setDynamicAt(-1, 0, 0, 0, 0, static_cast<int>(Dynamic::FF));
    doc.setDynamicAt(0, 0, 99, 0, 0, static_cast<int>(Dynamic::FF));
    doc.setDynamicAt(0, 0, 0, 0, 0, 99);
    CHECK(*doc.song() == songBefore);

    // setDynamicAt sets FF on passage starting at beat 0 as ONE undo step ("Change dynamic").
    doc.setDynamicAt(0, 0, 0, 0, 0, static_cast<int>(Dynamic::FF));
    REQUIRE(loaded.laidOut());
    CHECK(doc.undoName() == ScoreDocument::tr("Change dynamic"));
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.dynamic ==
          Dynamic::FF);
    CHECK(doc.song()->track(0).staff(0).measure(1).voices[0].beats[1].notes[0].effects.dynamic ==
          Dynamic::FF);
    REQUIRE(!doc.sequence()->notes().empty());
    CHECK(doc.sequence()->notes().front().velocity == dynamicVelocity(Dynamic::FF));

    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == songBefore);
    CHECK(doc.sequence()->notes().front().velocity == dynamicVelocity(Dynamic::MF));

    doc.redo();
    REQUIRE(loaded.laidOut());
    CHECK(doc.sequence()->notes().front().velocity == dynamicVelocity(Dynamic::FF));

    // setHairpinRange across measures 0..1 (inclusive) as ONE undo step ("Change beat effects").
    const auto beforeHairpin = *doc.song();
    doc.setHairpinRange(0, 0, 0, 0, 1, 1, 0, static_cast<int>(Hairpin::Crescendo));
    REQUIRE(loaded.laidOut());
    CHECK(doc.undoName() == ScoreDocument::tr("Change beat effects"));
    const auto& m0Beats = doc.song()->track(0).staff(0).measure(0).voices[0].beats;
    const auto& m1Beats = doc.song()->track(0).staff(0).measure(1).voices[0].beats;
    REQUIRE(m0Beats.size() >= 4);
    REQUIRE(m1Beats.size() >= 2);
    CHECK(m0Beats[0].effects.hairpin == Hairpin::None);
    CHECK(m0Beats[1].effects.hairpin == Hairpin::Crescendo);
    CHECK(m0Beats[2].effects.hairpin == Hairpin::Crescendo);
    CHECK(m0Beats[3].effects.hairpin == Hairpin::Crescendo);
    CHECK(m1Beats[0].effects.hairpin == Hairpin::Crescendo);
    CHECK(m1Beats[1].effects.hairpin == Hairpin::None);

    // Setting the exact same hairpin range again is a no-op (does not add an undo step).
    const auto afterHairpin = *doc.song();
    doc.setHairpinRange(0, 0, 0, 0, 1, 1, 0, static_cast<int>(Hairpin::Crescendo));
    doc.setHairpinRange(0, 0, 0, 1, 0, 0, 1, static_cast<int>(Hairpin::Diminuendo)); // inverted
    doc.setHairpinRange(0, 0, 0, 0, 0, 0, 99,
                        static_cast<int>(Hairpin::Diminuendo)); // out of range
    CHECK(*doc.song() == afterHairpin);

    // Single undo reverts all beats across both measures.
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == beforeHairpin);
}

TEST_CASE("DynamicsLaneView: paints, zero cursor repaints, drag, Escape, click, Up/Down, "
          "context menu",
          "[app][lower]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;

    // Populate measure 0 with 4 notes and measure 1 with 2 notes + crescendo + accent/ghost.
    doc.typeDigit(5);
    loaded.editor.toggleEffect(static_cast<int>(ghostnote::core::NoteEffect::Accent));
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(7);
    loaded.editor.toggleEffect(static_cast<int>(ghostnote::core::NoteEffect::Ghost));
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(9);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(2);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat); // m1 b0
    doc.typeDigit(5);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat); // m1 b1
    doc.typeDigit(7);
    REQUIRE(loaded.laidOut());

    doc.setHairpinRange(0, 0, 0, 0, 2, 1, 0, static_cast<int>(Hairpin::Crescendo));
    REQUIRE(loaded.laidOut());
    doc.caretToMeasure(0);

    QQuickWindow window;
    window.resize(600, 120);

    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(600.0);
    axis.showWholeSong();

    DynamicsLaneView view(window.contentItem());
    view.setSize(QSizeF(600.0, 100.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setHue(QColor(0x17, 0x8f, 0x86));
    view.setSurface(QColor(Qt::white));
    view.setLineColour(QColor(Qt::gray));
    view.setInk(QColor(Qt::black));
    view.setInkSoft(QColor(Qt::darkGray));
    view.setAccent(QColor(0x6c, 0x4c, 0xf5));

    // Paint onto offscreen image and check pixels + paint counter.
    const int paintsBefore = DynamicsLaneView::paints();
    QImage frame(600, 100, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::white);
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    CHECK(DynamicsLaneView::paints() == paintsBefore + 1);
    CHECK(hasInk(frame, QColor(Qt::white).rgb()));
    REQUIRE(view.geometry().stalks.size() == 6);
    REQUIRE(view.geometry().hairpins.size() == 1);
    REQUIRE(!view.geometry().marks.empty());

    // Zero repaints on playback cursor ticks when shown in a QQuickWindow.
    window.show();
    REQUIRE(settle([&] { return DynamicsLaneView::paints() > paintsBefore + 1; }));
    const int settledPaints = DynamicsLaneView::paints();
    for (int tick = 1; tick <= 5; ++tick) {
        axis.setPosition(0.2 * static_cast<double>(tick));
        QCoreApplication::processEvents();
    }
    QElapsedTimer waitTimer;
    waitTimer.start();
    while (waitTimer.elapsed() < 80) {
        QCoreApplication::processEvents();
    }
    CHECK(DynamicsLaneView::paints() == settledPaints);

    // Click stalk 2 (beat 2) without drag -> places caret at beat 2 and keeps focus.
    const double body = std::max(0.0, view.height() - kDynamicsMarkBand);
    const double top = kDynamicsMarkBand + std::min(6.0, std::max(1.5, body * 0.14));
    const double bottom =
        std::max(top + 1.0, view.height() - std::min(5.0, std::max(1.5, body * 0.12)));

    const VelocityStalk stalk2 = view.geometry().stalks[2];
    const QPointF stalk2Pos(static_cast<qreal>(stalk2.x),
                            dynamicsVelocityY(stalk2.velocity, top, bottom));
    REQUIRE(sendMousePress(view, stalk2Pos, Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    REQUIRE(sendMouseRelease(view, stalk2Pos, Qt::LeftButton));
    CHECK(doc.caret().beat == 2);
    CHECK(doc.caret().measure == 0);
    CHECK(view.hasFocus());

    // Up/Down on focused DynamicsLaneView steps dynamic by 1 core::Dynamic step (1 undo step).
    REQUIRE(sendKeyPress(view, Qt::Key_Up));
    REQUIRE(loaded.laidOut());
    CHECK(doc.undoName() == ScoreDocument::tr("Change dynamic"));
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.dynamic ==
          Dynamic::F);
    REQUIRE(sendKeyPress(view, Qt::Key_Down));
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.dynamic ==
          Dynamic::MF);

    // Undo Down + Up back to baseline.
    doc.undo();
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.dynamic ==
          Dynamic::MF);

    // Escape mid-drag cancels without touching the song.
    const auto beforeDragSong = *doc.song();
    REQUIRE(sendMousePress(view, stalk2Pos, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(stalk2Pos.x(), top), Qt::LeftButton));
    CHECK(view.dragging());
    CHECK(*doc.song() == beforeDragSong);
    REQUIRE(sendKeyPress(view, Qt::Key_Escape));
    CHECK_FALSE(view.dragging());
    CHECK(*doc.song() == beforeDragSong);

    // Vertical drag commits ONE undo step on release (zero undo steps during move).
    REQUIRE(sendMousePress(view, stalk2Pos, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(stalk2Pos.x(), top), Qt::LeftButton));
    CHECK(view.dragging());
    CHECK(*doc.song() == beforeDragSong);
    // Paint during drag to verify preview badge + line draw cleanly.
    QImage dragFrame(600, 100, QImage::Format_ARGB32_Premultiplied);
    dragFrame.fill(Qt::white);
    {
        QPainter painter(&dragFrame);
        view.paint(&painter);
    }
    CHECK(dragFrame != frame);

    REQUIRE(sendMouseRelease(view, QPointF(stalk2Pos.x(), top), Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.dynamic ==
          Dynamic::MF);
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(doc.hasCustomSelectedVelocity());
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == beforeDragSong);

    // Continuous vertical drag sets exact intermediate velocity (never snapping to 8 dynamic
    // bands), marks the stalk custom, paints distinct diamond markers, and resets via context menu.
    const double target93Y = dynamicsVelocityY(93, top, bottom);
    REQUIRE(sendMousePress(view, stalk2Pos, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(stalk2Pos.x(), target93Y), Qt::LeftButton));
    CHECK(view.dragging());
    REQUIRE(sendMouseRelease(view, QPointF(stalk2Pos.x(), target93Y), Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    REQUIRE(loaded.laidOut());
    CHECK(doc.undoName() == ScoreDocument::tr("Change note velocity"));
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.dynamic ==
          Dynamic::MF);
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 93});
    REQUIRE(settle([&] {
        return view.geometry().stalks.size() == 6 && view.geometry().stalks[2].hasCustomVelocity();
    }));
    CHECK(view.geometry().stalks[2].velocity == 93);

    // Custom velocity diamond marker paints differently from the baseline frame.
    QImage customFrame(600, 100, QImage::Format_ARGB32_Premultiplied);
    customFrame.fill(Qt::white);
    {
        QPainter painter(&customFrame);
        view.paint(&painter);
    }
    CHECK(customFrame != frame);

    // Right-click on stalk and on wedge emits contextMenuRequested & context slots write to score.
    struct MenuCall {
        double x = 0.0;
        double y = 0.0;
        bool hasTarget = false;
        int currentDynamic = 0;
        int currentHairpin = 0;
        bool onWedge = false;
        bool hasCustomVelocity = false;
    };
    std::vector<MenuCall> menuCalls;
    QObject::connect(&view, &DynamicsLaneView::contextMenuRequested, &view,
                     [&](qreal x, qreal y, bool hasTarget, int currentDynamic, int currentHairpin,
                         bool onWedge, bool hasCustomVelocity) {
                         menuCalls.push_back({x, y, hasTarget, currentDynamic, currentHairpin,
                                              onWedge, hasCustomVelocity});
                     });

    const QPointF stalk2CustomPos(static_cast<qreal>(view.geometry().stalks[2].x), target93Y);
    REQUIRE(sendMousePress(view, stalk2CustomPos, Qt::RightButton));
    REQUIRE(menuCalls.size() == 1);
    CHECK(menuCalls.back().hasTarget);
    CHECK(menuCalls.back().hasCustomVelocity);
    view.applyContextResetVelocity();
    REQUIRE(loaded.laidOut());
    CHECK_FALSE(doc.song()
                    ->track(0)
                    .staff(0)
                    .measure(0)
                    .voices[0]
                    .beats[2]
                    .notes[0]
                    .effects.velocity.isCustom());
    CHECK_FALSE(doc.hasCustomSelectedVelocity());

    menuCalls.clear();
    REQUIRE(sendMousePress(view, stalk2Pos, Qt::RightButton));
    REQUIRE(menuCalls.size() == 1);
    CHECK(menuCalls.back().hasTarget);
    CHECK(menuCalls.back().currentDynamic == static_cast<int>(Dynamic::MF));
    CHECK(menuCalls.back().currentHairpin == static_cast<int>(Hairpin::Crescendo));
    CHECK_FALSE(menuCalls.back().onWedge);
    CHECK_FALSE(menuCalls.back().hasCustomVelocity);

    // Undo reset + continuous drag back to clean baseline before remaining tests.
    doc.undo();
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == beforeDragSong);

    // Hover cursor: SizeVerCursor over regular stalk, PointingHandCursor over hairpin wedge.
    REQUIRE(sendHoverMove(view, stalk2Pos));
    CHECK(view.cursor().shape() == Qt::SizeVerCursor);
    const HairpinWedge hoverWedge = view.geometry().hairpins.front();
    REQUIRE(sendHoverMove(view, QPointF(0.5 * static_cast<double>(hoverWedge.x0 + hoverWedge.x1),
                                        kDynamicsMarkBand * 0.5)));
    CHECK(view.cursor().shape() == Qt::PointingHandCursor);

    // Multi-note roll selection (Ctrl+click) and vertical multi-note drag shifts all selected notes
    // in ONE undo step.
    const VelocityStalk s0Base = view.geometry().stalks[0]; // beat 0 accented: 96
    const QPointF s0Pos(static_cast<qreal>(s0Base.x),
                        dynamicsVelocityY(s0Base.velocity, top, bottom));
    REQUIRE(sendMousePress(view, s0Pos, Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, s0Pos, Qt::LeftButton));
    CHECK(doc.rollSelectionCount() == 1);
    REQUIRE(sendMousePress(view, stalk2Pos, Qt::LeftButton, Qt::ControlModifier));
    REQUIRE(sendMouseRelease(view, stalk2Pos, Qt::LeftButton, Qt::ControlModifier));
    REQUIRE(doc.rollSelectionCount() == 2);

    // Drag stalk 2 (80) up to 95 (+15) -> stalk 0 shifts from 96 to 111 in ONE undo step!
    const double target95Y = dynamicsVelocityY(95, top, bottom);
    const auto beforeMultiDrag = *doc.song();
    REQUIRE(sendMousePress(view, stalk2Pos, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(stalk2Pos.x(), target95Y), Qt::LeftButton));
    CHECK(view.dragging());
    CHECK(*doc.song() == beforeMultiDrag);
    REQUIRE(sendMouseRelease(view, QPointF(stalk2Pos.x(), target95Y), Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 95});
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 111});
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == beforeMultiDrag);

    // Click stalk 2 again so right-click below starts from expected baseline.
    menuCalls.clear();
    REQUIRE(sendMousePress(view, stalk2Pos, Qt::RightButton));
    REQUIRE(menuCalls.size() == 1);
    CHECK(menuCalls.back().hasTarget);
    CHECK(menuCalls.back().currentDynamic == static_cast<int>(Dynamic::MF));
    CHECK(menuCalls.back().currentHairpin == static_cast<int>(Hairpin::Crescendo));
    CHECK_FALSE(menuCalls.back().onWedge);

    view.applyContextDynamic(static_cast<int>(Dynamic::PP));
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.dynamic ==
          Dynamic::PP);

    // Right-click on the hairpin wedge in the top mark band -> onWedge=true, applyContextHairpin(0)
    // removes the entire wedge in one undo step.
    const HairpinWedge wedge = view.geometry().hairpins.front();
    const QPointF wedgePos(0.5 * static_cast<double>(wedge.x0 + wedge.x1), kDynamicsMarkBand * 0.5);
    menuCalls.clear();
    REQUIRE(sendMousePress(view, wedgePos, Qt::RightButton));
    REQUIRE(menuCalls.size() == 1);
    CHECK(menuCalls.back().hasTarget);
    CHECK(menuCalls.back().onWedge);
    CHECK(menuCalls.back().currentHairpin == static_cast<int>(Hairpin::Crescendo));
    // A click opens it too, and so it does on a mark, once it is let go.
    REQUIRE(sendHoverMove(view, wedgePos));
    CHECK(view.pointing() == "wedge");
    REQUIRE(sendMousePress(view, wedgePos, Qt::LeftButton));
    CHECK(menuCalls.size() == 1);
    REQUIRE(sendMouseRelease(view, wedgePos, Qt::LeftButton));
    REQUIRE(menuCalls.size() == 2);
    CHECK(menuCalls.back().onWedge);
    const QPointF markPos(static_cast<double>(view.geometry().marks.front().x), 4.0);
    REQUIRE(sendMousePress(view, markPos, Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, markPos, Qt::LeftButton));
    CHECK(menuCalls.size() == 3);
    CHECK_FALSE(menuCalls.back().onWedge);
    // Not when the press was taken away by a scroll.
    REQUIRE(sendMousePress(view, markPos, Qt::LeftButton));
    struct Reach : DynamicsLaneView {
        using DynamicsLaneView::mouseUngrabEvent;
    };
    (view.*&Reach::mouseUngrabEvent)();
    sendMouseRelease(view, markPos, Qt::LeftButton);
    CHECK(menuCalls.size() == 3);
    REQUIRE(sendMousePress(view, wedgePos, Qt::RightButton));

    view.applyContextHairpin(static_cast<int>(Hairpin::None));
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].effects.hairpin ==
          Hairpin::None);
    CHECK(doc.song()->track(0).staff(0).measure(1).voices[0].beats[0].effects.hairpin ==
          Hairpin::None);

    // Measure selection + right-click on stalk -> applyContextHairpin applies across selected
    // measures.
    doc.caretToMeasure(0);
    doc.extendSelection(1); // selects measures 0..1
    REQUIRE(doc.hasSelection());
    const VelocityStalk stalk0 = view.geometry().stalks[0];
    const QPointF stalk0Pos(static_cast<qreal>(stalk0.x),
                            dynamicsVelocityY(stalk0.velocity, top, bottom));
    REQUIRE(sendMousePress(view, stalk0Pos, Qt::RightButton));
    view.applyContextHairpin(static_cast<int>(Hairpin::Diminuendo));
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].effects.hairpin ==
          Hairpin::Diminuendo);
    CHECK(doc.song()->track(0).staff(0).measure(1).voices[0].beats[1].effects.hairpin ==
          Hairpin::Diminuendo);
}

TEST_CASE("DynamicsLaneView: empty-space and Shift-drag velocity line drawing", "[app][lower]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;

    // 4 notes in measure 0 and 2 notes in measure 1, plus a grace note on m0 beat 1.
    doc.typeDigit(5);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(7);
    putSymbol(doc, "grace", "before");
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(9);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(2);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat); // m1 b0
    doc.typeDigit(5);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat); // m1 b1
    doc.typeDigit(7);
    REQUIRE(loaded.laidOut());

    doc.clearSelection();
    doc.clearRollSelection();
    doc.caretToMeasure(0);

    QQuickWindow window;
    window.resize(600, 120);

    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(600.0);
    axis.showWholeSong();
    axis.zoomAround(3.0, 0.0);

    DynamicsLaneView view(window.contentItem());
    view.setSize(QSizeF(600.0, 100.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setHue(QColor(0x17, 0x8f, 0x86));
    view.setSurface(QColor(Qt::white));
    view.setLineColour(QColor(Qt::gray));
    view.setInk(QColor(Qt::black));
    view.setInkSoft(QColor(Qt::darkGray));
    view.setAccent(QColor(0x6c, 0x4c, 0xf5));

    QImage baselineFrame(600, 100, QImage::Format_ARGB32_Premultiplied);
    baselineFrame.fill(Qt::white);
    {
        QPainter painter(&baselineFrame);
        view.paint(&painter);
    }

    const double body = std::max(0.0, view.height() - kDynamicsMarkBand);
    const double top = kDynamicsMarkBand + std::min(6.0, std::max(1.5, body * 0.14));
    const double bottom =
        std::max(top + 1.0, view.height() - std::min(5.0, std::max(1.5, body * 0.12)));

    // Geometry has 7 stalks: 4 regular + 1 grace in measure 0, 2 regular in measure 1.
    REQUIRE(view.geometry().stalks.size() == 7);
    std::vector<VelocityStalk> m0Regular;
    std::optional<VelocityStalk> graceStalk;
    for (const VelocityStalk& s : view.geometry().stalks) {
        if (s.grace > 0) {
            graceStalk = s;
        } else if (s.measure == 0) {
            m0Regular.push_back(s);
        }
    }
    REQUIRE(m0Regular.size() == 4);
    REQUIRE(graceStalk.has_value());

    // 1. Click without drag on empty space is harmless (keeps focus, leaves song untouched).
    const double emptyX = 0.5 * static_cast<double>(m0Regular[2].x + m0Regular[3].x);
    const double emptyY = dynamicsVelocityY(64, top, bottom);
    const auto baselineSong = *doc.song();
    REQUIRE(sendMousePress(view, QPointF(emptyX, emptyY), Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    REQUIRE(sendMouseRelease(view, QPointF(emptyX, emptyY), Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    CHECK(*doc.song() == baselineSong);
    CHECK(view.hasFocus());

    // 2. Empty-space drag previews live without mutating Song, and Escape cancels cleanly.
    const double startX = static_cast<double>(m0Regular[3].x) + 20.0;
    const double endX = static_cast<double>(m0Regular[0].x);
    const double y40 = dynamicsVelocityY(40, top, bottom);
    const double y110 = dynamicsVelocityY(110, top, bottom);
    REQUIRE(sendMousePress(view, QPointF(startX, y40), Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(endX, y110), Qt::LeftButton));
    CHECK(view.dragging());
    REQUIRE(view.lineDraft().has_value());
    CHECK(view.lineDraft()->x0 == Approx(startX));
    CHECK(view.lineDraft()->v0 == dynamicsVelocityAtY(y40, top, bottom));
    CHECK(view.lineDraft()->x1 == Approx(endX));
    CHECK(view.lineDraft()->v1 == dynamicsVelocityAtY(y110, top, bottom));
    CHECK(*doc.song() == baselineSong);

    QImage linePreviewFrame(600, 100, QImage::Format_ARGB32_Premultiplied);
    linePreviewFrame.fill(Qt::white);
    {
        QPainter painter(&linePreviewFrame);
        view.paint(&painter);
    }
    CHECK(linePreviewFrame != baselineFrame);

    REQUIRE(sendKeyPress(view, Qt::Key_Escape));
    CHECK_FALSE(view.dragging());
    CHECK_FALSE(view.lineDraft().has_value());
    CHECK(*doc.song() == baselineSong);

    // 3. Empty-space drag across measure 0 commits all regular stalks in span in ONE undo step
    //    ("Draw velocity line"), ignoring the grace note and stalks outside span.
    REQUIRE(sendMousePress(view, QPointF(startX, y40), Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(endX, y110), Qt::LeftButton));
    REQUIRE(view.lineDraft().has_value());
    const VelocityLineDraft committedDraft = *view.lineDraft();
    REQUIRE(sendMouseRelease(view, QPointF(endX, y110), Qt::LeftButton));
    CHECK_FALSE(view.dragging());
    CHECK_FALSE(view.lineDraft().has_value());
    REQUIRE(loaded.laidOut());
    CHECK(doc.undoName() == ScoreDocument::tr("Draw velocity line"));

    for (std::size_t b = 0; b < m0Regular.size(); ++b) {
        const int expected =
            lineVelocityAt(static_cast<double>(m0Regular[b].x), committedDraft.x0,
                           committedDraft.v0, committedDraft.x1, committedDraft.v1);
        CHECK(
            doc.song()->track(0).staff(0).measure(0).voices[0].beats[b].notes[0].effects.velocity ==
            NoteVelocity{.mode = VelocityMode::Value, .value = static_cast<std::int8_t>(expected)});
    }
    // The score has the hairpin too, in the same step: drawn from right to
    // left, the line goes down in time.
    for (const auto& beat : doc.song()->track(0).staff(0).measure(0).voices[0].beats) {
        CHECK(beat.effects.hairpin == ghostnote::core::Hairpin::Diminuendo);
    }
    CHECK(doc.song()->track(0).staff(0).measure(1).voices[0].beats[0].effects.hairpin ==
          ghostnote::core::Hairpin::None);
    // Grace note and measure 1 notes were left untouched.
    CHECK_FALSE(doc.song()
                    ->track(0)
                    .staff(0)
                    .measure(0)
                    .voices[0]
                    .beats[1]
                    .graces[0]
                    .notes[0]
                    .effects.velocity.isCustom());
    CHECK_FALSE(doc.song()
                    ->track(0)
                    .staff(0)
                    .measure(1)
                    .voices[0]
                    .beats[0]
                    .notes[0]
                    .effects.velocity.isCustom());

    // Single undo reverts all 4 beats; redo restores them together.
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == baselineSong);
    doc.redo();
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()
              ->track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[3]
              .notes[0]
              .effects.velocity.isCustom());
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == baselineSong);

    // 4. With an active roll selection, Shift+left-drag starting directly on a stalk updates ONLY
    //    the selected stalks inside the line's horizontal span in ONE undo step.
    doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    doc.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    REQUIRE(doc.rollSelectionCount() == 2);
    REQUIRE(settle([&] {
        QImage tmp(600, 100, QImage::Format_ARGB32_Premultiplied);
        QPainter p(&tmp);
        view.paint(&p);
        return view.geometry().stalks.size() == 7 && view.geometry().stalks[0].selected;
    }));

    const double shiftStartX = static_cast<double>(m0Regular[0].x);
    const double shiftStartY = dynamicsVelocityY(50, top, bottom);
    const double shiftEndX = static_cast<double>(m0Regular[3].x) + 10.0;
    const double shiftEndY = dynamicsVelocityY(120, top, bottom);
    REQUIRE(
        sendMousePress(view, QPointF(shiftStartX, shiftStartY), Qt::LeftButton, Qt::ShiftModifier));
    REQUIRE(sendMouseMove(view, QPointF(shiftEndX, shiftEndY), Qt::LeftButton, Qt::ShiftModifier));
    CHECK(view.dragging());
    REQUIRE(view.lineDraft().has_value());
    const VelocityLineDraft shiftDraft = *view.lineDraft();
    REQUIRE(
        sendMouseRelease(view, QPointF(shiftEndX, shiftEndY), Qt::LeftButton, Qt::ShiftModifier));
    CHECK_FALSE(view.dragging());
    REQUIRE(loaded.laidOut());
    CHECK(doc.undoName() == ScoreDocument::tr("Draw velocity line"));

    const int expectedBeat0 = lineVelocityAt(static_cast<double>(m0Regular[0].x), shiftDraft.x0,
                                             shiftDraft.v0, shiftDraft.x1, shiftDraft.v1);
    const int expectedBeat2 = lineVelocityAt(static_cast<double>(m0Regular[2].x), shiftDraft.x0,
                                             shiftDraft.v0, shiftDraft.x1, shiftDraft.v1);
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value,
                       .value = static_cast<std::int8_t>(expectedBeat0)});
    CHECK_FALSE(doc.song()
                    ->track(0)
                    .staff(0)
                    .measure(0)
                    .voices[0]
                    .beats[1]
                    .notes[0]
                    .effects.velocity.isCustom());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value,
                       .value = static_cast<std::int8_t>(expectedBeat2)});
    CHECK_FALSE(doc.song()
                    ->track(0)
                    .staff(0)
                    .measure(0)
                    .voices[0]
                    .beats[3]
                    .notes[0]
                    .effects.velocity.isCustom());
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == baselineSong);

    // 5. Measure selection filters line drawing to stalks in the selected measures.
    doc.clearRollSelection();
    doc.caretToMeasure(1);
    doc.extendSelection(1); // measures 1..2 selected; measure 0 unselected
    REQUIRE(doc.hasSelection());
    REQUIRE(settle([&] {
        QImage tmp(600, 100, QImage::Format_ARGB32_Premultiplied);
        QPainter p(&tmp);
        view.paint(&p);
        return !view.geometry().stalks.empty() && !view.geometry().stalks[0].selected &&
               view.geometry().stalks.back().selected;
    }));
    const double m1EndX = static_cast<double>(view.geometry().stalks.back().x) + 10.0;
    REQUIRE(
        sendMousePress(view, QPointF(shiftStartX, shiftStartY), Qt::LeftButton, Qt::ShiftModifier));
    REQUIRE(sendMouseMove(view, QPointF(m1EndX, shiftEndY), Qt::LeftButton, Qt::ShiftModifier));
    REQUIRE(sendMouseRelease(view, QPointF(m1EndX, shiftEndY), Qt::LeftButton, Qt::ShiftModifier));
    REQUIRE(loaded.laidOut());
    // Measure 0 stays untouched; measure 1 notes were updated.
    CHECK_FALSE(doc.song()
                    ->track(0)
                    .staff(0)
                    .measure(0)
                    .voices[0]
                    .beats[0]
                    .notes[0]
                    .effects.velocity.isCustom());
    CHECK(doc.song()
              ->track(0)
              .staff(0)
              .measure(1)
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.velocity.isCustom());
    CHECK(doc.song()
              ->track(0)
              .staff(0)
              .measure(1)
              .voices[0]
              .beats[1]
              .notes[0]
              .effects.velocity.isCustom());
}

TEST_CASE("app.dynamics_lane: the scale's names stand where their dynamics are drawn",
          "[app][dynamics]") {
    constexpr double kHeight = 160.0;
    const double top = dynamicsStalkTop(kHeight);
    const double bottom = dynamicsStalkBottom(kHeight);
    const auto at = dynamicsScaleYs(kHeight);
    // fff is the highest velocity, at the top of the stalks' room.
    CHECK(at[0] == Approx(top));
    CHECK(top > kDynamicsMarkBand);
    CHECK(at[1] == Approx(dynamicsVelocityY(80, top, bottom)));
    CHECK(at[2] == Approx(dynamicsVelocityY(16, top, bottom)));
    CHECK(at[2] < bottom);
}

TEST_CASE("DynamicsLaneView: the hi-hats of a drum track stand as open as they are struck",
          "[app][lower]") {
    using ghostnote::app::hatOpeningFrom;
    using ghostnote::app::hatPedalFrom;
    for (int pedal = 0; pedal < 126; ++pedal) {
        CHECK(hatPedalFrom(hatOpeningFrom(pedal)) == pedal);
    }
    CHECK(hatPedalFrom(hatOpeningFrom(127)) == 127);

    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.newSong(QStringLiteral("drum-kit"));
    REQUIRE(loaded.laidOut());
    for (const auto& [key, at] : {std::pair{42, 0}, std::pair{38, 1}, std::pair{42, 2}}) {
        doc.addRollNoteAt(0, 0, 0, 0, at, 4, key, 4, 0, 0);
        REQUIRE(loaded.laidOut());
    }
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(600.0);
    axis.showWholeSong();
    QQuickWindow window;
    DynamicsLaneView view(window.contentItem());
    view.setProperty("hatOpenings", true);
    view.setSize(QSizeF(600.0, 100.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    const auto paint = [&view] {
        QImage frame(600, 100, QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::white);
        QPainter painter(&frame);
        view.paint(&painter);
    };
    paint();
    // The snare is not there; a plain closed hat stands where its sign puts it.
    REQUIRE(view.geometry().stalks.size() == 2);
    CHECK(view.geometry().stalks[0].velocity == hatOpeningFrom(96));
    CHECK_FALSE(view.geometry().stalks[0].hasCustomVelocity());
    CHECK(view.geometry().marks.empty());

    const double body = view.height() - kDynamicsMarkBand;
    const double top = kDynamicsMarkBand + std::min(6.0, std::max(1.5, body * 0.14));
    const double bottom = view.height() - std::min(5.0, std::max(1.5, body * 0.12));
    const auto drag = [&](std::size_t stalk, int pedal) {
        const auto x = static_cast<qreal>(view.geometry().stalks[stalk].x);
        const QPointF from(x,
                           dynamicsVelocityY(view.geometry().stalks[stalk].velocity, top, bottom));
        const QPointF to(x, dynamicsVelocityY(hatOpeningFrom(pedal), top, bottom));
        REQUIRE(sendMousePress(view, from, Qt::LeftButton));
        REQUIRE(sendMouseMove(view, to, Qt::LeftButton));
        paint();
        REQUIRE(sendMouseRelease(view, to, Qt::LeftButton));
        REQUIRE(loaded.laidOut());
        paint();
    };
    const auto hat = [&doc](std::size_t beat) {
        return doc.song()->track(0).staff(0).measure(0).voices[0].beats.at(beat).notes.at(0);
    };
    drag(0, 60);
    CHECK(hat(0).effects.hatPedal == ghostnote::core::HatPedal{60});
    CHECK(ghostnote::core::drumId(hat(0)) == 92);
    CHECK(doc.undoName() == ScoreDocument::tr("Change hi-hat opening"));
    CHECK(view.geometry().stalks[0].hasCustomVelocity());
    CHECK(hat(2) == ghostnote::core::drumNote(42));

    // Its menu has it close while it rings (ADR-0511), and a drag keeps that.
    REQUIRE(sendMousePress(view,
                           QPointF(static_cast<qreal>(view.geometry().stalks[0].x),
                                   dynamicsVelocityY(hatOpeningFrom(60), top, bottom)),
                           Qt::RightButton));
    CHECK(view.contextHatEnd() == -1);
    view.applyContextHatEnd(127);
    REQUIRE(loaded.laidOut());
    paint();
    CHECK(hat(0).effects.hatPedal == ghostnote::core::HatPedal{.value = 60, .to = 127});
    CHECK(view.contextHatEnd() == 127);
    CHECK(view.geometry().stalks[0].hatTo == 127);
    CHECK(view.geometry().stalks[0].end > view.geometry().stalks[0].x);
    view.applyContextHatEnd(-1);
    REQUIRE(loaded.laidOut());
    paint();
    CHECK(hat(0).effects.hatPedal == ghostnote::core::HatPedal{60});

    // The arrows open and shut the one at the caret, and a line all it crosses.
    REQUIRE(sendKeyPress(view, Qt::Key_Up));
    REQUIRE(loaded.laidOut());
    CHECK(hat(0).effects.hatPedal == ghostnote::core::HatPedal{50});
    doc.clearRollSelection();
    paint();
    const QPointF up(static_cast<qreal>(view.geometry().stalks[0].x) - 6.0, top);
    const QPointF end(static_cast<qreal>(view.geometry().stalks[1].x) + 6.0, top);
    REQUIRE(sendMousePress(view, up, Qt::LeftButton));
    REQUIRE(sendMouseMove(view, end, Qt::LeftButton));
    paint();
    REQUIRE(sendMouseRelease(view, end, Qt::LeftButton));
    REQUIRE(loaded.laidOut());
    CHECK(hat(0).effects.hatPedal == ghostnote::core::HatPedal{0});
    CHECK(ghostnote::core::drumId(hat(2)) == 46);
    CHECK(hat(1) == ghostnote::core::drumNote(38));
    // An open one has a line of its own, and the caret stays on it.
    CHECK(doc.caret().string == ghostnote::core::drumLane(hat(0)));

    // Its menu gives it back to its sign.
    paint();
    int told = -1;
    QObject::connect(&view, &DynamicsLaneView::contextMenuRequested, &view,
                     [&told](qreal, qreal, bool, int, int, bool, bool custom) { told = custom; });
    const QPointF first(static_cast<qreal>(view.geometry().stalks[0].x),
                        dynamicsVelocityY(view.geometry().stalks[0].velocity, top, bottom));
    REQUIRE(sendMousePress(view, first, Qt::RightButton));
    CHECK(told == 1);
    view.applyContextResetVelocity();
    REQUIRE(loaded.laidOut());
    CHECK(hat(0) == ghostnote::core::drumNote(46));
}
