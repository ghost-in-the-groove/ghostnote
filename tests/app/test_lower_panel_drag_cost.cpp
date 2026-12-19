// SPDX-License-Identifier: AGPL-3.0-or-later
// End-to-end drag-cost verification for the lower panel (ADR-0039, ADR-0111):
// dragging in NotesLaneView, DynamicsLaneView, and MixLaneView performs zero
// document edits, layouts, or sequence rebuilds while moving; MixLaneView
// updates live playback preview during the drag and restores it on cancel or
// no-op release; releasing commits exactly one undo step, with zero layout
// work for velocity, mix, and effect drags and at most one layout + one
// sequence build for note pitch/time drags.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "dynamics_lane.hpp"
#include "dynamics_lane_item.hpp"
#include "lower_panel.hpp"
#include "mix_lane.hpp"
#include "mix_lane_item.hpp"
#include "notes_lane.hpp"
#include "notes_lane_item.hpp"
#include "score_document.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHoverEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointF>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::DynamicsLaneView;
using ghostnote::app::dynamicsVelocityY;
using ghostnote::app::kDynamicsMarkBand;
using ghostnote::app::LaneWork;
using ghostnote::app::LowerLanes;
using ghostnote::app::MixLaneGeometry;
using ghostnote::app::mixLaneGeometry;
using ghostnote::app::MixLaneView;
using ghostnote::app::NoteBar;
using ghostnote::app::NotesLaneView;
using ghostnote::app::PlayedTime;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::TimeWindow;
using ghostnote::app::VelocityStalk;
using ghostnote::core::Beat;
using ghostnote::core::ChainPlace;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::UtilityParameter;

bool waitReady(ScoreDocument& doc) {
    QElapsedTimer clock;
    clock.start();
    while ((doc.status() != ScoreDocument::Status::Ready || doc.busy() || doc.pageCount() == 0 ||
            doc.sequence() == nullptr) &&
           clock.elapsed() < 30000) {
        QCoreApplication::processEvents();
    }
    return doc.status() == ScoreDocument::Status::Ready && !doc.busy() && doc.pageCount() > 0 &&
           doc.song() != nullptr && doc.sequence() != nullptr &&
           *doc.sequence() == ghostnote::audio::Sequence(*doc.song(), doc.practice());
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

bool sendKeyPress(QQuickItem& item, Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QKeyEvent event(QEvent::KeyPress, key, modifiers);
    return QCoreApplication::sendEvent(&item, &event);
}

void paintItem(QQuickPaintedItem& item, int width, int height) {
    QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    item.paint(&painter);
}

struct DocumentCounters {
    int history = 0;
    int layout = 0;
    int sequence = 0;
    int scoreEdited = 0;
    int mixPreview = 0;
    int effectPreview = 0;

    void reset() {
        history = 0;
        layout = 0;
        sequence = 0;
        scoreEdited = 0;
        mixPreview = 0;
        effectPreview = 0;
    }
};

struct DragFixture {
    QTemporaryDir dir;
    ScoreDocument doc;
    DocumentCounters counters;
    QQuickWindow window;
    TimeAxis axis;
    LowerLanes lanes;

    explicit DragFixture() {
        REQUIRE(dir.isValid());
        Song song;
        song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                            {Staff(ghostnote::core::Clef::Treble8vb, Tuning::preset("guitar"))}));
        song.appendMeasures(4);
        song.track(0).staff(0).measure(0).voices[0].beats = {
            Beat{.duration = Duration(NoteValue::Quarter),
                 .notes = {Note{.pitch = Pitch::fromMidi(64)}}},
            Beat{.duration = Duration(NoteValue::Quarter),
                 .notes = {Note{.pitch = Pitch::fromMidi(67)}}},
        };
        song.setEffects(ChainPlace::ofTrack(0), {Effect::of(EffectKind::Utility)});

        const QString path = dir.filePath(QStringLiteral("drag_cost.ghost"));
        ghostnote::io::saveNative(song, std::filesystem::path(path.toStdWString()));
        doc.open(QUrl::fromLocalFile(path));
        REQUIRE(waitReady(doc));

        axis.setSequence(doc.sequence(), doc.sequenceSong());
        QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                         [this] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
        axis.setWidth(700.0);
        axis.showWholeSong();

        lanes.show(QStringLiteral("notes"), true);
        lanes.show(QStringLiteral("dynamics"), true);
        lanes.show(QStringLiteral("volume"), true);
        lanes.show(QStringLiteral("pan"), true);

        QObject::connect(&doc, &ScoreDocument::historyChanged, [this] { ++counters.history; });
        QObject::connect(&doc, &ScoreDocument::layoutChanged, [this] { ++counters.layout; });
        QObject::connect(&doc, &ScoreDocument::sequenceChanged, [this] { ++counters.sequence; });
        QObject::connect(&doc, &ScoreDocument::scoreEdited, [this] { ++counters.scoreEdited; });
        QObject::connect(&doc, &ScoreDocument::mixPreviewed, [this] { ++counters.mixPreview; });
        QObject::connect(&doc, &ScoreDocument::effectPreviewed,
                         [this] { ++counters.effectPreview; });
    }
};

} // namespace

TEST_CASE("Lower panel drag cost: multi-move drags produce zero edits until release and one undo "
          "step on commit",
          "[app][lower]") {
    DragFixture f;
    ScoreDocument& doc = f.doc;
    REQUIRE_FALSE(doc.canUndo());

    SECTION("NotesLaneView pitch and time drag costs zero during moves and one edit on release") {
        REQUIRE(f.lanes.isShown(QStringLiteral("notes")));
        NotesLaneView notesView(f.window.contentItem());
        notesView.setSize(QSizeF(700.0, 220.0));
        notesView.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
        notesView.setAxis(&f.axis);
        notesView.setDocument(&doc);
        notesView.centreOnCaret();
        notesView.setVisible(true);
        paintItem(notesView, 700, 220);

        REQUIRE(notesView.bars().size() == 2);
        const NoteBar origBar = notesView.bars().front();
        const double origY = (origBar.row + 0.5) * notesView.rowHeight() - notesView.scrollY();
        const QPointF start(
            static_cast<double>(origBar.x) + static_cast<double>(origBar.width) * 0.4, origY);
        const QPointF mid1 = start + QPointF(30.0, -notesView.rowHeight());
        const QPointF mid2 = start + QPointF(60.0, -notesView.rowHeight() * 2.0);
        const QPointF dest = start + QPointF(90.0, -notesView.rowHeight());

        const Song beforeSong = *doc.song();
        const std::uint64_t revBefore = doc.editRevision();
        const LaneWork layoutsBefore = doc.layoutWork();
        const LaneWork sequencesBefore = doc.sequenceWork();
        f.counters.reset();

        REQUIRE(sendMousePress(notesView, start, Qt::LeftButton));
        REQUIRE(sendMouseMove(notesView, mid1, Qt::LeftButton));
        REQUIRE(sendMouseMove(notesView, mid2, Qt::LeftButton));
        REQUIRE(sendMouseMove(notesView, dest, Qt::LeftButton));
        QCoreApplication::processEvents();

        CHECK(f.counters.history == 0);
        CHECK(f.counters.layout == 0);
        CHECK(f.counters.sequence == 0);
        CHECK(f.counters.scoreEdited == 0);
        CHECK(doc.editRevision() == revBefore);
        CHECK_FALSE(doc.canUndo());
        CHECK(doc.layoutWork() == layoutsBefore);
        CHECK(doc.sequenceWork() == sequencesBefore);
        CHECK(*doc.song() == beforeSong);

        REQUIRE(sendMouseRelease(notesView, dest, Qt::LeftButton));
        REQUIRE(waitReady(doc));

        CHECK(f.counters.history == 1);
        CHECK(doc.editRevision() != revBefore);
        CHECK(doc.canUndo());
        CHECK(*doc.song() != beforeSong);
        CHECK(doc.layoutWork().asked <= layoutsBefore.asked + 1);
        CHECK(doc.layoutWork().run <= layoutsBefore.run + 1);
        CHECK(f.counters.layout <= 1);
        CHECK(doc.sequenceWork().asked == sequencesBefore.asked + 1);
        CHECK(f.counters.sequence == 1);

        doc.undo();
        REQUIRE(waitReady(doc));
        CHECK_FALSE(doc.canUndo());
        CHECK(doc.editRevision() == revBefore);
        CHECK(*doc.song() == beforeSong);
    }

    SECTION("DynamicsLaneView velocity stalk drag costs zero during moves and zero layouts on "
            "release") {
        REQUIRE(f.lanes.isShown(QStringLiteral("dynamics")));
        DynamicsLaneView dynView(f.window.contentItem());
        dynView.setSize(QSizeF(700.0, 100.0));
        dynView.setAxis(&f.axis);
        dynView.setDocument(&doc);
        dynView.setVisible(true);
        paintItem(dynView, 700, 100);

        REQUIRE(dynView.geometry().stalks.size() == 2);
        const VelocityStalk stalk = dynView.geometry().stalks.front();
        const double top = kDynamicsMarkBand + 4.0;
        const double bottom = dynView.height() - 6.0;
        const QPointF start(static_cast<double>(stalk.x),
                            dynamicsVelocityY(stalk.velocity, top, bottom));
        const QPointF mid1(static_cast<double>(stalk.x), dynamicsVelocityY(100, top, bottom));
        const QPointF mid2(static_cast<double>(stalk.x), dynamicsVelocityY(60, top, bottom));
        const QPointF dest(static_cast<double>(stalk.x), dynamicsVelocityY(118, top, bottom));

        const Song beforeSong = *doc.song();
        const std::uint64_t revBefore = doc.editRevision();
        const LaneWork layoutsBefore = doc.layoutWork();
        const LaneWork sequencesBefore = doc.sequenceWork();
        f.counters.reset();

        REQUIRE(sendMousePress(dynView, start, Qt::LeftButton));
        REQUIRE(sendMouseMove(dynView, mid1, Qt::LeftButton));
        CHECK(dynView.dragging());
        REQUIRE(sendMouseMove(dynView, mid2, Qt::LeftButton));
        REQUIRE(sendMouseMove(dynView, dest, Qt::LeftButton));
        QCoreApplication::processEvents();

        CHECK(f.counters.history == 0);
        CHECK(f.counters.layout == 0);
        CHECK(f.counters.sequence == 0);
        CHECK(f.counters.scoreEdited == 0);
        CHECK(doc.editRevision() == revBefore);
        CHECK_FALSE(doc.canUndo());
        CHECK(doc.layoutWork() == layoutsBefore);
        CHECK(doc.sequenceWork() == sequencesBefore);
        CHECK(*doc.song() == beforeSong);

        REQUIRE(sendMouseRelease(dynView, dest, Qt::LeftButton));
        CHECK_FALSE(dynView.dragging());
        REQUIRE(waitReady(doc));

        CHECK(f.counters.history == 1);
        CHECK(doc.editRevision() != revBefore);
        CHECK(doc.canUndo());
        CHECK(*doc.song() != beforeSong);
        CHECK(doc.layoutWork() == layoutsBefore);
        CHECK(f.counters.layout == 0);
        CHECK(f.counters.scoreEdited == 0);
        CHECK(doc.sequenceWork().asked == sequencesBefore.asked + 1);
        CHECK(f.counters.sequence == 1);

        doc.undo();
        REQUIRE(waitReady(doc));
        CHECK_FALSE(doc.canUndo());
        CHECK(doc.editRevision() == revBefore);
        CHECK(*doc.song() == beforeSong);
    }

    SECTION("MixLaneView volume and pan drags preview live, restore on cancel/no-op, and lay "
            "nothing out") {
        REQUIRE(f.lanes.isShown(QStringLiteral("volume")));
        REQUIRE(f.lanes.isShown(QStringLiteral("pan")));

        MixLaneView mixView(f.window.contentItem());
        mixView.setSize(QSizeF(700.0, 100.0));
        mixView.setAxis(&f.axis);
        mixView.setDocument(&doc);
        mixView.setParameter(QStringLiteral("volume"));
        mixView.setVisible(true);
        paintItem(mixView, 700, 100);

        const double baseVolume = doc.song()->track(0).mix().volume;
        const double basePan = doc.song()->track(0).mix().pan;
        const Song beforeSong = *doc.song();
        const std::uint64_t revBefore = doc.editRevision();
        const LaneWork layoutsBefore = doc.layoutWork();
        const LaneWork sequencesBefore = doc.sequenceWork();
        f.counters.reset();

        // 1. Place and drag a new volume point across multiple moves: live preview, zero edits.
        REQUIRE(sendMousePress(mixView, QPointF(100.0, 50.0), Qt::LeftButton));
        CHECK(mixView.dragging());
        CHECK(f.counters.mixPreview == 0);

        REQUIRE(sendMouseMove(mixView, QPointF(140.0, 35.0), Qt::LeftButton));
        CHECK(f.counters.mixPreview == 1);
        REQUIRE(doc.previewMixes().size() == doc.song()->trackCount());
        const double previewVol1 = doc.previewMixes().front().volume;
        CHECK(doc.previewMixes().front().pan == Approx(basePan));

        REQUIRE(sendMouseMove(mixView, QPointF(180.0, 20.0), Qt::LeftButton));
        CHECK(f.counters.mixPreview == 2);
        const double previewVol2 = doc.previewMixes().front().volume;
        CHECK(previewVol2 > previewVol1);
        CHECK(doc.previewMixes().front().pan == Approx(basePan));

        REQUIRE(sendMouseMove(mixView, QPointF(220.0, 75.0), Qt::LeftButton));
        CHECK(f.counters.mixPreview == 3);
        CHECK(doc.previewMixes().front().volume < previewVol2);
        QCoreApplication::processEvents();

        CHECK(f.counters.history == 0);
        CHECK(f.counters.layout == 0);
        CHECK(f.counters.sequence == 0);
        CHECK(f.counters.scoreEdited == 0);
        CHECK(doc.editRevision() == revBefore);
        CHECK_FALSE(doc.canUndo());
        CHECK(doc.layoutWork() == layoutsBefore);
        CHECK(doc.sequenceWork() == sequencesBefore);
        CHECK(*doc.song() == beforeSong);

        REQUIRE(sendMouseRelease(mixView, QPointF(220.0, 75.0), Qt::LeftButton));
        CHECK_FALSE(mixView.dragging());
        REQUIRE(waitReady(doc));

        CHECK(f.counters.history == 1);
        CHECK(doc.editRevision() != revBefore);
        CHECK(doc.canUndo());
        CHECK(doc.song()->track(0).mixChanges().size() == 1);
        CHECK(doc.layoutWork() == layoutsBefore);
        CHECK(f.counters.layout == 0);
        CHECK(f.counters.scoreEdited == 0);
        CHECK(doc.sequenceWork().asked == sequencesBefore.asked + 1);
        CHECK(f.counters.sequence == 1);

        // 2. Drag existing volume point and cancel with Escape: 0 edits, preview restored.
        const TimeWindow win{.start = f.axis.start(),
                             .pixelsPerSecond = f.axis.pixelsPerSecond(),
                             .width = mixView.width()};
        const MixLaneGeometry geom = mixLaneGeometry(PlayedTime(*doc.sequence(), *doc.song(), win),
                                                     0, MixParameter::Volume, mixView.height());
        REQUIRE(geom.points.size() == 1);
        const QPointF dotPos = geom.points.front().pos;
        const std::uint64_t revWithPoint = doc.editRevision();
        const Song songWithPoint = *doc.song();
        const LaneWork layoutsWithPoint = doc.layoutWork();
        const LaneWork sequencesWithPoint = doc.sequenceWork();
        f.counters.reset();

        REQUIRE(sendMousePress(mixView, dotPos, Qt::LeftButton));
        REQUIRE(sendMouseMove(mixView, QPointF(dotPos.x() + 40.0, 20.0), Qt::LeftButton));
        CHECK(f.counters.mixPreview == 1);
        CHECK(doc.previewMixes().front().volume != Approx(baseVolume));

        REQUIRE(sendKeyPress(mixView, Qt::Key_Escape));
        CHECK_FALSE(mixView.dragging());
        CHECK(f.counters.mixPreview == 2);
        CHECK(doc.previewMixes().front().volume == Approx(baseVolume));
        CHECK(doc.previewMixes().front().pan == Approx(basePan));
        CHECK(f.counters.history == 0);
        CHECK(doc.editRevision() == revWithPoint);
        CHECK(doc.layoutWork() == layoutsWithPoint);
        CHECK(doc.sequenceWork() == sequencesWithPoint);
        CHECK(*doc.song() == songWithPoint);

        // 3. Drag existing volume point away and back to its exact origin before release:
        // zero undo steps, preview restored.
        f.counters.reset();
        REQUIRE(sendMousePress(mixView, dotPos, Qt::LeftButton));
        REQUIRE(sendMouseMove(mixView, QPointF(dotPos.x() + 40.0, 20.0), Qt::LeftButton));
        CHECK(f.counters.mixPreview == 1);
        REQUIRE(sendMouseMove(mixView, dotPos, Qt::LeftButton));
        CHECK(f.counters.mixPreview == 2);
        REQUIRE(sendMouseRelease(mixView, dotPos, Qt::LeftButton));
        CHECK_FALSE(mixView.dragging());

        CHECK(f.counters.mixPreview == 3);
        CHECK(doc.previewMixes().front().volume == Approx(baseVolume));
        CHECK(doc.previewMixes().front().pan == Approx(basePan));
        CHECK(f.counters.history == 0);
        CHECK(doc.editRevision() == revWithPoint);
        CHECK(doc.layoutWork() == layoutsWithPoint);
        CHECK(doc.sequenceWork() == sequencesWithPoint);
        CHECK(*doc.song() == songWithPoint);

        // One undo removes the added volume point cleanly.
        doc.undo();
        REQUIRE(waitReady(doc));
        CHECK_FALSE(doc.canUndo());
        CHECK(doc.editRevision() == revBefore);
        CHECK(*doc.song() == beforeSong);

        // 4. Pan lane drag previews pan while keeping song volume.
        mixView.setParameter(QStringLiteral("pan"));
        paintItem(mixView, 700, 100);
        const LaneWork layoutsBeforePan = doc.layoutWork();
        const LaneWork sequencesBeforePan = doc.sequenceWork();
        f.counters.reset();

        REQUIRE(sendMousePress(mixView, QPointF(120.0, 50.0), Qt::LeftButton));
        REQUIRE(sendMouseMove(mixView, QPointF(160.0, 20.0), Qt::LeftButton));
        CHECK(f.counters.mixPreview == 1);
        CHECK(doc.previewMixes().front().volume == Approx(baseVolume));
        CHECK(doc.previewMixes().front().pan < 0.0);
        CHECK(f.counters.history == 0);
        CHECK(doc.editRevision() == revBefore);

        REQUIRE(sendMouseRelease(mixView, QPointF(160.0, 20.0), Qt::LeftButton));
        REQUIRE(waitReady(doc));
        CHECK(f.counters.history == 1);
        CHECK(doc.layoutWork() == layoutsBeforePan);
        CHECK(f.counters.layout == 0);
        CHECK(doc.sequenceWork().asked == sequencesBeforePan.asked + 1);

        doc.undo();
        REQUIRE(waitReady(doc));
        CHECK_FALSE(doc.canUndo());
        CHECK(*doc.song() == beforeSong);
    }

    SECTION("MixLaneView effect parameter drag previews live, restores on Escape, and lays "
            "nothing out") {
        MixLaneView fxView(f.window.contentItem());
        fxView.setSize(QSizeF(700.0, 100.0));
        fxView.setAxis(&f.axis);
        fxView.setDocument(&doc);
        fxView.setEffectId(1);
        fxView.setParameter(QStringLiteral("gain"));
        fxView.setVisible(true);
        paintItem(fxView, 700, 100);

        const double baseGain =
            doc.song()->track(0).effects().at(0).values.at(UtilityParameter::kGain);
        const Song beforeSong = *doc.song();
        const std::uint64_t revBefore = doc.editRevision();
        const LaneWork layoutsBefore = doc.layoutWork();
        const LaneWork sequencesBefore = doc.sequenceWork();
        f.counters.reset();

        REQUIRE(sendMousePress(fxView, QPointF(100.0, 50.0), Qt::LeftButton));
        REQUIRE(sendMouseMove(fxView, QPointF(140.0, 30.0), Qt::LeftButton));
        CHECK(f.counters.effectPreview == 1);
        CHECK(doc.effectPreview().place == ChainPlace::ofTrack(0));
        CHECK(doc.effectPreview().id == 1);
        CHECK(doc.effectPreview().parameter == UtilityParameter::kGain);
        const double preview1 = doc.effectPreview().value;

        REQUIRE(sendMouseMove(fxView, QPointF(180.0, 20.0), Qt::LeftButton));
        CHECK(f.counters.effectPreview == 2);
        CHECK(doc.effectPreview().value > preview1);
        QCoreApplication::processEvents();

        CHECK(f.counters.history == 0);
        CHECK(f.counters.layout == 0);
        CHECK(f.counters.sequence == 0);
        CHECK(f.counters.scoreEdited == 0);
        CHECK(doc.editRevision() == revBefore);
        CHECK_FALSE(doc.canUndo());
        CHECK(doc.layoutWork() == layoutsBefore);
        CHECK(doc.sequenceWork() == sequencesBefore);
        CHECK(*doc.song() == beforeSong);

        // Escape cancels and restores the effect preview to the song's value.
        REQUIRE(sendKeyPress(fxView, Qt::Key_Escape));
        CHECK_FALSE(fxView.dragging());
        CHECK(f.counters.effectPreview == 3);
        CHECK(doc.effectPreview().id == 1);
        CHECK(doc.effectPreview().parameter == UtilityParameter::kGain);
        CHECK(doc.effectPreview().value == Approx(baseGain));
        CHECK(f.counters.history == 0);
        CHECK(doc.editRevision() == revBefore);

        // Drag and release commits 1 undo step, 1 sequence build, and 0 layouts.
        f.counters.reset();
        REQUIRE(sendMousePress(fxView, QPointF(100.0, 50.0), Qt::LeftButton));
        REQUIRE(sendMouseMove(fxView, QPointF(140.0, 30.0), Qt::LeftButton));
        REQUIRE(sendMouseMove(fxView, QPointF(180.0, 20.0), Qt::LeftButton));
        CHECK(f.counters.effectPreview == 2);
        CHECK(f.counters.history == 0);

        REQUIRE(sendMouseRelease(fxView, QPointF(180.0, 20.0), Qt::LeftButton));
        REQUIRE(waitReady(doc));

        CHECK(f.counters.history == 1);
        CHECK(doc.editRevision() != revBefore);
        CHECK(doc.canUndo());
        CHECK(doc.song()->track(0).effects().at(0).changes.size() == 1);
        CHECK(doc.layoutWork() == layoutsBefore);
        CHECK(f.counters.layout == 0);
        CHECK(f.counters.scoreEdited == 0);
        CHECK(doc.sequenceWork().asked == sequencesBefore.asked + 1);
        CHECK(f.counters.sequence == 1);

        doc.undo();
        REQUIRE(waitReady(doc));
        CHECK_FALSE(doc.canUndo());
        CHECK(doc.editRevision() == revBefore);
        CHECK(*doc.song() == beforeSong);
    }
}
