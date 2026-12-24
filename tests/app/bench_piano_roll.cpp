// SPDX-License-Identifier: AGPL-3.0-or-later
// Piano roll benchmarks: hidden from CTest, run by
// `python scripts/ghostnote.py bench -- "[piano-roll]"`.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "../bench/bench_songs.hpp"
#include "dynamics_lane.hpp"
#include "dynamics_lane_item.hpp"
#include "lower_panel.hpp"
#include "notes_lane.hpp"
#include "notes_lane_item.hpp"
#include "roll_guide.hpp"
#include "score_document.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPainter>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantList>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

namespace {

namespace app = ghostnote::app;
namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

constexpr std::size_t kTargetMeasure = 250;
constexpr double kAxisWidth = 1080.0;
constexpr double kNotesHeight = 200.0;
constexpr double kDynamicsHeight = 64.0;
constexpr double kRowHeight = 14.0;

std::vector<core::RollNoteRef> measureNotes(std::size_t measure) {
    std::vector<core::RollNoteRef> refs;
    refs.reserve(8);
    for (std::size_t beat = 0; beat < 8; ++beat) {
        refs.push_back(core::RollNoteRef{
            .track = 0, .staff = 0, .measure = measure, .voice = 0, .beat = beat, .note = 0});
    }
    return refs;
}

void paintItem(QQuickPaintedItem& item, int width, int height) {
    QImage surface(width, height, QImage::Format_ARGB32_Premultiplied);
    surface.fill(Qt::white);
    QPainter painter(&surface);
    item.paint(&painter);
}

bool waitReady(app::ScoreDocument& score, int timeoutMs = 60000) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < timeoutMs) {
        if (score.status() == app::ScoreDocument::Status::Ready && !score.busy() &&
            score.pageCount() > 0 && score.song() != nullptr && score.sequence() != nullptr &&
            score.sequenceSong().get() == score.song().get()) {
            return true;
        }
        QCoreApplication::processEvents();
    }
    return false;
}

double medianOf(std::vector<double> values) {
    std::ranges::sort(values);
    return values[values.size() / 2];
}

void measureEditRoundTrip(app::ScoreDocument& score, app::NotesLaneView& notesView,
                          app::DynamicsLaneView& dynamicsView, const char* name,
                          const std::function<void()>& edit) {
    constexpr int kRuns = 15;
    std::vector<double> dispatchMs;
    std::vector<double> totalMs;
    dispatchMs.reserve(kRuns);
    totalMs.reserve(kRuns);
    int layoutCount = 0;
    const auto onLayout = QObject::connect(&score, &app::ScoreDocument::layoutChanged,
                                           [&layoutCount] { ++layoutCount; });
    int maxLayouts = 0;
    int minLayouts = kRuns * 10;

    for (int run = 0; run < kRuns; ++run) {
        REQUIRE(waitReady(score));
        const int layoutsBefore = layoutCount;
        QElapsedTimer clock;
        clock.start();
        edit();
        dispatchMs.push_back(static_cast<double>(clock.nsecsElapsed()) / 1e6);
        REQUIRE(waitReady(score));
        paintItem(notesView, static_cast<int>(kAxisWidth), static_cast<int>(kNotesHeight));
        paintItem(dynamicsView, static_cast<int>(kAxisWidth), static_cast<int>(kDynamicsHeight));
        totalMs.push_back(static_cast<double>(clock.nsecsElapsed()) / 1e6);
        const int delta = layoutCount - layoutsBefore;
        maxLayouts = std::max(maxLayouts, delta);
        minLayouts = std::min(minLayouts, delta);

        REQUIRE(score.canUndo());
        score.undo();
        REQUIRE(waitReady(score));
    }
    QObject::disconnect(onLayout);

    std::printf("piano-roll edit [%s] (n=%d): interface %.3f ms median (%.3f max), "
                "round-trip %.2f ms median (%.2f max), layouts %d..%d\n",
                name, kRuns, medianOf(dispatchMs), *std::ranges::max_element(dispatchMs),
                medianOf(totalMs), *std::ranges::max_element(totalMs), minLayouts, maxLayouts);
}

} // namespace

TEST_CASE("Piano roll core benchmarks", "[!benchmark][app][piano-roll][.]") {
    core::Document doc(ghostnote::bench::largeSong());
    const core::RollNoteRef target{
        .track = 0, .staff = 0, .measure = kTargetMeasure, .voice = 0, .beat = 0, .note = 0};
    const core::RollPlace addPlace{.track = 0,
                                   .staff = 0,
                                   .measure = kTargetMeasure,
                                   .voice = 1,
                                   .offset = core::Fraction(1, 4)};
    const std::vector<core::RollNoteRef> targets = measureNotes(kTargetMeasure);

    REQUIRE(core::addRollNote(doc.song(), addPlace, 60, core::Duration(core::NoteValue::Eighth))
                .command != nullptr);
    REQUIRE(core::moveRollNote(doc.song(), target, kTargetMeasure, core::Fraction(0), 42).command !=
            nullptr);
    REQUIRE(core::resizeRollNote(doc.song(), target, core::Duration(core::NoteValue::Sixteenth))
                .command != nullptr);
    REQUIRE(
        core::setRollNoteVelocity(
            doc.song(), target, core::NoteVelocity{.mode = core::VelocityMode::Value, .value = 96})
            .command != nullptr);
    REQUIRE(core::setRollNoteTiming(doc.song(), target,
                                    core::NoteTiming{.startOffset = -15, .playedLength = 220})
                .command != nullptr);
    REQUIRE(core::humanizeRollNotes(doc.song(), targets,
                                    core::HumanizeOptions{.amount = 0.5, .seed = 12345})
                .command != nullptr);

    BENCHMARK("core addRollNote + undo (large song, voice 1)") {
        core::Entry entry =
            core::addRollNote(doc.song(), addPlace, 60, core::Duration(core::NoteValue::Eighth));
        doc.execute(std::move(entry.command));
        doc.undo();
        return doc.undoCount();
    };

    BENCHMARK("core moveRollNote + undo (large song, pitch +2)") {
        core::Entry entry =
            core::moveRollNote(doc.song(), target, kTargetMeasure, core::Fraction(0), 42);
        doc.execute(std::move(entry.command));
        doc.undo();
        return doc.undoCount();
    };

    BENCHMARK("core resizeRollNote + undo (large song, eighth -> sixteenth)") {
        core::Entry entry =
            core::resizeRollNote(doc.song(), target, core::Duration(core::NoteValue::Sixteenth));
        doc.execute(std::move(entry.command));
        doc.undo();
        return doc.undoCount();
    };

    BENCHMARK("core setRollNoteVelocity + undo (large song)") {
        core::Entry entry = core::setRollNoteVelocity(
            doc.song(), target, core::NoteVelocity{.mode = core::VelocityMode::Value, .value = 96});
        doc.execute(std::move(entry.command));
        doc.undo();
        return doc.undoCount();
    };

    BENCHMARK("core setRollNoteTiming + undo (large song)") {
        core::Entry entry = core::setRollNoteTiming(
            doc.song(), target, core::NoteTiming{.startOffset = -15, .playedLength = 220});
        doc.execute(std::move(entry.command));
        doc.undo();
        return doc.undoCount();
    };

    BENCHMARK("core humanizeRollNotes 8 notes + undo (large song)") {
        core::Entry entry = core::humanizeRollNotes(
            doc.song(), targets, core::HumanizeOptions{.amount = 0.5, .seed = 12345});
        doc.execute(std::move(entry.command));
        doc.undo();
        return doc.undoCount();
    };

    {
        core::Document humanizedDoc(doc.song());
        core::Entry prep = core::humanizeRollNotes(
            humanizedDoc.song(), targets, core::HumanizeOptions{.amount = 0.5, .seed = 12345});
        REQUIRE(prep.command != nullptr);
        humanizedDoc.execute(std::move(prep.command));
        REQUIRE(core::quantizePlayedStarts(humanizedDoc.song(), targets).command != nullptr);

        BENCHMARK("core quantizePlayedStarts 8 notes + undo (large song)") {
            core::Entry entry = core::quantizePlayedStarts(humanizedDoc.song(), targets);
            humanizedDoc.execute(std::move(entry.command));
            humanizedDoc.undo();
            return humanizedDoc.undoCount();
        };
    }
}

TEST_CASE("Piano roll lane view benchmarks", "[!benchmark][app][piano-roll][.]") {
    const auto song = std::make_shared<const core::Song>(ghostnote::bench::largeSong());
    const auto sequence = std::make_shared<const audio::Sequence>(*song);

    app::TimeAxis axis;
    axis.setSequence(sequence, song);
    axis.setWidth(kAxisWidth);
    axis.setPositionSpeed(1.0);
    axis.showMeasure(static_cast<int>(kTargetMeasure));

    const std::optional<app::PlayedTime> played = axis.played(kAxisWidth);
    REQUIRE(played.has_value());
    const core::KeySignature key = song->measureHeader(kTargetMeasure).keySignature;
    const std::vector<app::PitchRow> rows = app::notesLaneRows(*sequence, *song, 0, key, false);
    const double maxDur = app::maxNoteDuration(*sequence);
    const core::Caret caret{.track = 0, .staff = 0, .measure = kTargetMeasure, .voice = 0};
    const double scrollY =
        app::notesLaneInitialScrollY(rows, kRowHeight, kNotesHeight, 40, *sequence, 0);

    const app::NotesLaneGeometry initialGeom = app::notesLaneGeometry(
        *played, 0, caret, std::nullopt, rows, kRowHeight, scrollY, kNotesHeight, maxDur);
    std::printf("piano-roll view (18 s window, 20 tracks): %zu rows, %zu bars, %zu marks\n",
                rows.size(), initialGeom.bars.size(), axis.marks().size());
    REQUIRE(!initialGeom.bars.empty());

    const app::NoteBar& sampleBar = initialGeom.bars.back();
    const app::NotesLaneDrag dragPreview{
        .kind = app::NotesLaneDragKind::Move,
        .anchor = sampleBar.ref(),
        .x = static_cast<double>(sampleBar.x) + 12.0,
        .width = static_cast<double>(sampleBar.width),
        .row = std::max(0, sampleBar.row - 2),
        .deltaX = 12.0,
        .deltaWidth = 0.0,
        .deltaRow = -2,
    };

    BENCHMARK("notesLaneRows unfolded (large song, 20 tracks)") {
        return app::notesLaneRows(*sequence, *song, 0, key, false).size();
    };
    BENCHMARK("notesLaneRows folded (large song, 20 tracks)") {
        return app::notesLaneRows(*sequence, *song, 0, key, true).size();
    };
    BENCHMARK("rollGuide (500 measures, 8,000 notes of a guitar)") {
        return app::rollGuide(*sequence, *song, 0, 0).hand.size();
    };
    BENCHMARK("timeMarks (18 s window at 60 px/s)") {
        return app::timeMarks(*played, app::TimeAxis::kBeatRoom, 24.0).size();
    };
    BENCHMARK("notesLaneGeometry (18 s window, 20 tracks = primary + 19 ghosts)") {
        return app::notesLaneGeometry(*played, 0, caret, std::nullopt, rows, kRowHeight, scrollY,
                                      kNotesHeight, maxDur)
            .bars.size();
    };
    BENCHMARK("notesLaneGeometry live drag preview step (no song copy)") {
        return app::notesLaneGeometry(*played, 0, caret, std::nullopt, rows, kRowHeight, scrollY,
                                      kNotesHeight, maxDur, {}, &dragPreview)
            .bars.size();
    };
    BENCHMARK("dynamicsLaneGeometry (18 s window)") {
        return app::dynamicsLaneGeometry(*played, 0, caret, std::nullopt).stalks.size();
    };

    // TimeAxis following playback: inside current page vs triggering page turn.
    axis.setFollowing(true);
    const double midPage = axis.start() + axis.span() * 0.4;
    double stepPos = midPage;
    BENCHMARK("TimeAxis::setPosition while following (within page)") {
        stepPos = (stepPos > midPage + 2.0) ? midPage : (stepPos + 0.016);
        axis.setPosition(stepPos);
        return axis.cursorX();
    };
    double turnAt = axis.span() + 1.0;
    BENCHMARK("TimeAxis::setPosition while following (triggers page turn)") {
        turnAt = (turnAt > 500.0) ? (axis.span() + 1.0) : (turnAt + axis.span());
        axis.setPosition(turnAt);
        return axis.turningTo().value_or(0.0);
    };

    // QQuickPaintedItem paint pass (including geometry ensure + QPainter rasterization).
    QQuickWindow window;
    app::ScoreDocument doc;
    app::NotesLaneView notesView(window.contentItem());
    notesView.setSize(QSizeF(kAxisWidth, kNotesHeight));
    notesView.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    notesView.setAxis(&axis);
    notesView.setVisible(true);

    app::DynamicsLaneView dynamicsView(window.contentItem());
    dynamicsView.setSize(QSizeF(kAxisWidth, kDynamicsHeight));
    dynamicsView.setAxis(&axis);
    dynamicsView.setVisible(true);

    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString source = folder.filePath(QStringLiteral("large.ghost"));
    ghostnote::io::saveNative(*song, std::filesystem::path(source.toStdU16String()));
    doc.open(QUrl::fromLocalFile(source));
    REQUIRE(waitReady(doc));

    QObject::connect(&doc, &app::ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.showMeasure(static_cast<int>(kTargetMeasure));
    notesView.setDocument(&doc);
    dynamicsView.setDocument(&doc);
    paintItem(notesView, static_cast<int>(kAxisWidth), static_cast<int>(kNotesHeight));
    paintItem(dynamicsView, static_cast<int>(kAxisWidth), static_cast<int>(kDynamicsHeight));

    BENCHMARK("NotesLaneView::paint (1080x200, 18 s window, 20 tracks)") {
        paintItem(notesView, static_cast<int>(kAxisWidth), static_cast<int>(kNotesHeight));
        return notesView.bars().size();
    };
    notesView.setProperty("guitar", true);
    BENCHMARK("NotesLaneView::paint with the strings, frets and joins (1080x200)") {
        paintItem(notesView, static_cast<int>(kAxisWidth), static_cast<int>(kNotesHeight));
        return notesView.bars().size();
    };
    notesView.setProperty("tablature", true);
    BENCHMARK("NotesLaneView::paint as a line of tablature (1080x200, 18 s window)") {
        paintItem(notesView, static_cast<int>(kAxisWidth), static_cast<int>(kNotesHeight));
        return notesView.bars().size();
    };
    BENCHMARK("DynamicsLaneView::paint (1080x64, 18 s window)") {
        paintItem(dynamicsView, static_cast<int>(kAxisWidth), static_cast<int>(kDynamicsHeight));
        return dynamicsView.geometry().stalks.size();
    };

    // As much of the song as the zoom takes in.
    while (axis.pixelsPerSecond() > app::TimeAxis::kMinPixelsPerSecond) {
        axis.zoomOut();
    }
    notesView.setProperty("tablature", false);
    BENCHMARK("NotesLaneView::paint zoomed out, with the strings (1080x200)") {
        paintItem(notesView, static_cast<int>(kAxisWidth), static_cast<int>(kNotesHeight));
        return notesView.bars().size();
    };
    notesView.setProperty("guitar", false);
    BENCHMARK("NotesLaneView::paint zoomed out (1080x200, 20 tracks)") {
        paintItem(notesView, static_cast<int>(kAxisWidth), static_cast<int>(kNotesHeight));
        return notesView.bars().size();
    };
    BENCHMARK("DynamicsLaneView::paint zoomed out (1080x64)") {
        paintItem(dynamicsView, static_cast<int>(kAxisWidth), static_cast<int>(kDynamicsHeight));
        return dynamicsView.geometry().stalks.size();
    };
    std::printf("zoomed out: %zu bars, %zu stalks\n", notesView.bars().size(),
                dynamicsView.geometry().stalks.size());
}

TEST_CASE("Piano roll app edit round-trip benchmarks", "[!benchmark][app][piano-roll][.]") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString source = folder.filePath(QStringLiteral("large.ghost"));
    ghostnote::io::saveNative(ghostnote::bench::largeSong(),
                              std::filesystem::path(source.toStdU16String()));

    app::ScoreDocument doc;
    doc.open(QUrl::fromLocalFile(source));
    REQUIRE(waitReady(doc));

    QQuickWindow window;
    app::TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(kAxisWidth);
    axis.showMeasure(static_cast<int>(kTargetMeasure));
    QObject::connect(&doc, &app::ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });

    app::NotesLaneView notesView(window.contentItem());
    notesView.setSize(QSizeF(kAxisWidth, kNotesHeight));
    notesView.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    notesView.setAxis(&axis);
    notesView.setDocument(&doc);
    notesView.setVisible(true);

    app::DynamicsLaneView dynamicsView(window.contentItem());
    dynamicsView.setSize(QSizeF(kAxisWidth, kDynamicsHeight));
    dynamicsView.setAxis(&axis);
    dynamicsView.setDocument(&doc);
    dynamicsView.setVisible(true);

    paintItem(notesView, static_cast<int>(kAxisWidth), static_cast<int>(kNotesHeight));
    paintItem(dynamicsView, static_cast<int>(kAxisWidth), static_cast<int>(kDynamicsHeight));

    measureEditRoundTrip(doc, notesView, dynamicsView, "moveRollNote", [&] {
        doc.moveRollNote(0, 0, static_cast<int>(kTargetMeasure), 0, 0, 0,
                         static_cast<int>(kTargetMeasure), 0, 1, 42);
    });
    measureEditRoundTrip(doc, notesView, dynamicsView, "resizeRollNote", [&] {
        doc.resizeRollNote(0, 0, static_cast<int>(kTargetMeasure), 0, 0, 0, 1, 16);
    });
    measureEditRoundTrip(doc, notesView, dynamicsView, "addRollNoteAt", [&] {
        doc.addRollNoteAt(0, 0, static_cast<int>(kTargetMeasure), 1, 1, 4, 60);
    });
    measureEditRoundTrip(doc, notesView, dynamicsView, "setRollNoteVelocity", [&] {
        doc.setRollNoteVelocity(0, 0, static_cast<int>(kTargetMeasure), 0, 0, 0, 96);
    });
    measureEditRoundTrip(doc, notesView, dynamicsView, "applyRollTimings", [&] {
        const std::array<std::pair<core::RollNoteRef, core::NoteTiming>, 1> single{
            std::pair{core::RollNoteRef{.track = 0,
                                        .staff = 0,
                                        .measure = kTargetMeasure,
                                        .voice = 0,
                                        .beat = 0,
                                        .note = 0},
                      core::NoteTiming{.startOffset = -15, .playedLength = 220}}};
        doc.applyRollTimings(single, QStringLiteral("Change note timing"));
    });
}
