// SPDX-License-Identifier: AGPL-3.0-or-later
// Per-track tablature rhythm control in the app layer (SE-21): ScoreDocument
// state, LayoutMemories caching, PDF export, track add/remove/undo tracking,
// and SongPane QML UI (Auto/Show/Hide, voice explanation, disabled state, and
// keyboard/accessible controls).
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "accessible_controls.hpp"
#include "layout_memories.hpp"
#include "score_document.hpp"
#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QIODevice>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using ghostnote::app::AccessibleControls;
using ghostnote::app::ScoreDocument;
using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::FretPosition;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::Tuplet;
using ghostnote::notation::BeamItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::LineItem;
using ghostnote::notation::Role;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextItem;
using TabRhythm = ScoreDocument::TabRhythm;
using View = ScoreDocument::View;

namespace {

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

QQuickItem* findItem(QQuickItem* root, const QString& objectName) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == objectName) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (auto* found = findItem(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

std::pair<double, double> tabStaffBand(const DisplayList& page, std::size_t staffIndex) {
    REQUIRE(staffIndex < page.staves.size());
    REQUIRE(page.staves[staffIndex].view == StaffView::Tablature);
    const double top = page.staves[staffIndex].y;
    const double bottom =
        (staffIndex + 1 < page.staves.size() && page.staves[staffIndex + 1].y > top)
            ? page.staves[staffIndex + 1].y
            : page.bottom + 1.0;
    return {top, bottom};
}

std::size_t countRoleOnTabStaff(const DisplayList& page, std::size_t staffIndex, Role role) {
    const auto [top, bottom] = tabStaffBand(page, staffIndex);
    const auto inBand = [top, bottom](double y) {
        return y >= top && y < bottom;
    };
    std::size_t count = 0;
    for (const LineItem& item : page.lines) {
        if (item.role == role && inBand(item.from.y) && inBand(item.to.y)) {
            ++count;
        }
    }
    if (role == Role::Beam) {
        for (const BeamItem& item : page.beams) {
            if (inBand(item.left.y) && inBand(item.right.y)) {
                ++count;
            }
        }
    }
    for (const GlyphItem& item : page.glyphs) {
        if (item.role == role && inBand(item.origin.y)) {
            ++count;
        }
    }
    for (const TextItem& item : page.texts) {
        if (item.role == role && inBand(item.origin.y)) {
            ++count;
        }
    }
    return count;
}

std::size_t countRoleOnPage(const DisplayList& page, Role role) {
    if (role == Role::Beam) {
        return page.beams.size();
    }
    std::size_t count = 0;
    for (const LineItem& item : page.lines) {
        if (item.role == role) {
            ++count;
        }
    }
    for (const GlyphItem& item : page.glyphs) {
        if (item.role == role) {
            ++count;
        }
    }
    for (const TextItem& item : page.texts) {
        if (item.role == role) {
            ++count;
        }
    }
    return count;
}

// Counts rhythm items (stems, beams, flags, dots, rests, tuplets) on a tablature staff.
std::size_t countRhythmItemsOnTabStaff(const DisplayList& page, std::size_t staffIndex) {
    return countRoleOnTabStaff(page, staffIndex, Role::Stem) +
           countRoleOnTabStaff(page, staffIndex, Role::Beam) +
           countRoleOnTabStaff(page, staffIndex, Role::Flag) +
           countRoleOnTabStaff(page, staffIndex, Role::Dot) +
           countRoleOnTabStaff(page, staffIndex, Role::Rest) +
           countRoleOnTabStaff(page, staffIndex, Role::Tuplet);
}

Note fretted(int string, int fret, const Tuning& tuning) {
    return Note{.pitch = Pitch::fromMidi(tuning.midiAt(string, fret)),
                .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                         .fret = static_cast<std::int8_t>(fret)}};
}

Beat play(int string, int fret, NoteValue value, int dots, Tuplet tuplet, const Tuning& tuning) {
    return Beat{.duration = Duration(value, dots, tuplet),
                .notes = {fretted(string, fret, tuning)}};
}

Beat rest(NoteValue value = NoteValue::Quarter) {
    return Beat{.duration = Duration(value)};
}

// Builds a rich two-track fretted song in `score` exercising stems, beams,
// flags, dots, rests, and tuplets on both tracks.
void populateTwoTrackRhythmSong(ScoreDocument& score) {
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&score] { return !score.busy() && score.pageCount() > 0; }));
    score.addTrack(QStringLiteral("electric-bass"));
    REQUIRE(settle([&score] { return !score.busy(); }));
    score.setMeasureCount(3);
    REQUIRE(settle([&score] { return !score.busy(); }));

    Song song = *score.song();
    const Tuplet triplet(3, 2);
    const Tuning g = song.track(0).staff(0).tuning().value_or(Tuning::standardGuitar());
    const Tuning b = song.track(1).staff(0).tuning().value_or(Tuning::standardBass());

    const auto setGuitar = [&](std::size_t m, std::vector<Beat> beats) {
        song.track(0).staff(0).measure(m).voices[0].beats = std::move(beats);
    };
    const auto setBass = [&](std::size_t m, std::vector<Beat> beats) {
        song.track(1).staff(0).measure(m).voices[0].beats = std::move(beats);
    };

    // Measure 0: dotted quarter + eighth flag + beamed eighths + eighth rest + quarter.
    setGuitar(0, {play(1, 3, NoteValue::Quarter, 1, {}, g), play(2, 5, NoteValue::Eighth, 0, {}, g),
                  play(3, 4, NoteValue::Eighth, 0, {}, g), rest(NoteValue::Eighth),
                  play(4, 2, NoteValue::Quarter, 0, {}, g)});
    // Measure 1: beamed eighth triplet + bracketed quarter triplet.
    setGuitar(1, {play(1, 0, NoteValue::Eighth, 0, triplet, g),
                  play(2, 1, NoteValue::Eighth, 0, triplet, g),
                  play(3, 2, NoteValue::Eighth, 0, triplet, g),
                  play(1, 3, NoteValue::Quarter, 0, triplet, g),
                  play(2, 3, NoteValue::Quarter, 0, triplet, g),
                  play(3, 2, NoteValue::Quarter, 0, triplet, g)});
    // Measure 2: whole-measure rest.
    setGuitar(2, {rest(NoteValue::Whole)});

    setBass(0, {play(4, 0, NoteValue::Quarter, 1, {}, b), play(3, 2, NoteValue::Eighth, 0, {}, b),
                play(2, 2, NoteValue::Eighth, 0, {}, b), rest(NoteValue::Eighth),
                play(1, 0, NoteValue::Quarter, 0, {}, b)});
    setBass(1, {play(4, 3, NoteValue::Eighth, 0, triplet, b),
                play(3, 0, NoteValue::Eighth, 0, triplet, b),
                play(2, 0, NoteValue::Eighth, 0, triplet, b),
                play(4, 5, NoteValue::Quarter, 0, triplet, b),
                play(3, 2, NoteValue::Quarter, 0, triplet, b),
                play(2, 2, NoteValue::Quarter, 0, triplet, b)});
    setBass(2, {rest(NoteValue::Whole)});

    REQUIRE(score.executeSongBatch(song, "Populate SE-21"));
    REQUIRE(settle([&score] { return !score.busy() && score.pageCount() > 0; }));
}

QByteArray exportedPdf(ScoreDocument& score, const QTemporaryDir& folder) {
    std::optional<bool> written;
    const auto connection =
        QObject::connect(&score, &ScoreDocument::exportFinished,
                         [&written](const QUrl& /*file*/, bool ok) { written = ok; });
    score.exportPdf(QUrl::fromLocalFile(folder.filePath(QStringLiteral("score"))));
    const bool finished = settle([&written] { return written.has_value(); });
    QObject::disconnect(connection);
    if (!finished || !*written) {
        return {};
    }
    QFile file(folder.filePath(QStringLiteral("score.pdf")));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

TEST_CASE("SE-21: ScoreDocument per-track TabRhythm controls Auto, Show, Hide and caching",
          "[app][se21]") {
    ScoreDocument score;
    populateTwoTrackRhythmSong(score);

    score.setTrack(ScoreDocument::kAllTracks);
    REQUIRE(settle([&score] { return score.pageCount() > 0 && !score.busy(); }));

    // Default per-track TabRhythm is Auto, and Both view suppresses tab rhythm.
    CHECK(score.trackView(0) == View::Both);
    CHECK(score.trackView(1) == View::Both);
    CHECK(score.trackTabRhythm(0) == TabRhythm::TabRhythmAuto);
    CHECK(score.trackTabRhythm(1) == TabRhythm::TabRhythmAuto);
    CHECK(score.tabRhythm() == TabRhythm::TabRhythmAuto);
    CHECK_FALSE(score.mixedTabRhythms());

    const auto bothAutoPage = score.page(0);
    REQUIRE(bothAutoPage);
    REQUIRE(bothAutoPage->staves.size() == 4);
    CHECK(bothAutoPage->staves[1].view == StaffView::Tablature);
    CHECK(bothAutoPage->staves[3].view == StaffView::Tablature);
    const double t0TabTop = bothAutoPage->staves[1].y;
    const double t0TabBottomLine = t0TabTop + bothAutoPage->staves[1].height;
    CHECK(
        std::ranges::none_of(bothAutoPage->glyphs, [t0TabTop, t0TabBottomLine](const GlyphItem& g) {
            return g.role == Role::Rest && g.origin.y >= t0TabTop && g.origin.y <= t0TabBottomLine;
        }));
    CHECK(std::ranges::none_of(bothAutoPage->lines, [t0TabBottomLine](const LineItem& line) {
        return line.role == Role::Stem && std::min(line.from.y, line.to.y) >= t0TabBottomLine &&
               std::min(line.from.y, line.to.y) <= t0TabBottomLine + 1.5;
    }));
    CHECK(countRhythmItemsOnTabStaff(*bothAutoPage, 3) == 0);

    // Show on track 0 in combined (Both) view shows stems, beams, flags, dots, rests, tuplets on
    // track 0's tab while track 1 (Auto) remains suppressed.
    int rhythmChanges = 0;
    QObject::connect(&score, &ScoreDocument::tabRhythmChanged,
                     [&rhythmChanges] { ++rhythmChanges; });
    score.setTrackTabRhythm(0, TabRhythm::TabRhythmShow);
    CHECK(rhythmChanges == 1);
    CHECK(score.mixedTabRhythms());
    REQUIRE(settle([&score, &bothAutoPage] {
        return !score.busy() && score.pageCount() > 0 &&
               score.page(0).get() != bothAutoPage.get() &&
               countRoleOnPage(*score.page(0), Role::Stem) >
                   countRoleOnPage(*bothAutoPage, Role::Stem);
    }));

    const auto mixedShowPage = score.page(0);
    REQUIRE(mixedShowPage);
    CHECK(mixedShowPage.get() != bothAutoPage.get());
    CHECK(countRoleOnPage(*mixedShowPage, Role::Stem) > countRoleOnPage(*bothAutoPage, Role::Stem));
    CHECK(countRoleOnPage(*mixedShowPage, Role::Beam) > countRoleOnPage(*bothAutoPage, Role::Beam));
    CHECK(countRoleOnPage(*mixedShowPage, Role::Flag) > countRoleOnPage(*bothAutoPage, Role::Flag));
    CHECK(countRoleOnPage(*mixedShowPage, Role::Dot) > countRoleOnPage(*bothAutoPage, Role::Dot));
    CHECK(countRoleOnPage(*mixedShowPage, Role::Rest) > countRoleOnPage(*bothAutoPage, Role::Rest));
    CHECK(countRoleOnPage(*mixedShowPage, Role::Tuplet) >
          countRoleOnPage(*bothAutoPage, Role::Tuplet));
    CHECK(countRhythmItemsOnTabStaff(*mixedShowPage, 3) == 0);
    CHECK(score.layoutIssueCount() == 0);

    // Track 1 as Tablature alone with Hide suppresses rhythm on track 1 while track 0 keeps Show.
    score.setTrackView(1, View::Tablature);
    score.setTrackTabRhythm(1, TabRhythm::TabRhythmHide);
    REQUIRE(settle([&score] {
        return !score.busy() && score.pageCount() > 0 && score.page(0)->staves.size() == 3;
    }));
    const auto track1HiddenPage = score.page(0);
    REQUIRE(track1HiddenPage);
    CHECK(track1HiddenPage->staves[2].view == StaffView::Tablature);
    CHECK(countRoleOnTabStaff(*track1HiddenPage, 1, Role::Stem) > 0);
    CHECK(countRoleOnTabStaff(*track1HiddenPage, 1, Role::Beam) > 0);
    CHECK(countRoleOnTabStaff(*track1HiddenPage, 1, Role::Flag) > 0);
    CHECK(countRoleOnTabStaff(*track1HiddenPage, 1, Role::Dot) > 0);
    CHECK(countRoleOnTabStaff(*track1HiddenPage, 1, Role::Rest) > 0);
    CHECK(countRoleOnTabStaff(*track1HiddenPage, 1, Role::Tuplet) > 0);
    CHECK(countRhythmItemsOnTabStaff(*track1HiddenPage, 2) == 0);
    CHECK(score.layoutIssueCount() == 0);

    // Switching track 1 to Auto in Tablature alone shows all rhythm items on track 1 too.
    score.setTrackTabRhythm(1, TabRhythm::TabRhythmAuto);
    REQUIRE(settle([&score] {
        return !score.busy() && score.pageCount() > 0 &&
               countRhythmItemsOnTabStaff(*score.page(0), 2) > 0;
    }));
    const auto track1AutoPage = score.page(0);
    REQUIRE(track1AutoPage);
    CHECK(countRoleOnTabStaff(*track1AutoPage, 2, Role::Stem) > 0);
    CHECK(countRoleOnTabStaff(*track1AutoPage, 2, Role::Beam) > 0);
    CHECK(countRoleOnTabStaff(*track1AutoPage, 2, Role::Flag) > 0);
    CHECK(countRoleOnTabStaff(*track1AutoPage, 2, Role::Dot) > 0);
    CHECK(countRoleOnTabStaff(*track1AutoPage, 2, Role::Rest) > 0);
    CHECK(countRoleOnTabStaff(*track1AutoPage, 2, Role::Tuplet) > 0);
    CHECK(score.layoutIssueCount() == 0);

    // LayoutMemories keeps distinct TabRhythm configurations cached.
    const int keptBefore = score.layoutsKept();
    score.setTrackTabRhythm(1, TabRhythm::TabRhythmHide);
    REQUIRE(settle([&score] { return !score.busy() && score.pageCount() > 0; }));
    CHECK(score.page(0).get() == track1HiddenPage.get());
    CHECK(score.layoutsKept() == keptBefore + 1);

    // Continuous view also respects TabRhythm.
    score.setContinuous(true);
    REQUIRE(settle([&score] { return !score.busy() && score.showsStrips(); }));
    CHECK(countRhythmItemsOnTabStaff(*score.page(0), 1) > 0);
    CHECK(countRhythmItemsOnTabStaff(*score.page(0), 2) == 0);

    // No-op and out-of-range setters emit no change.
    const int beforeInvalid = rhythmChanges;
    score.setTrackTabRhythm(1, TabRhythm::TabRhythmHide);
    score.setTrackTabRhythm(99, TabRhythm::TabRhythmShow);
    score.setTrackTabRhythm(-1, TabRhythm::TabRhythmShow);
    CHECK(rhythmChanges == beforeInvalid);
    CHECK(score.trackTabRhythm(99) == TabRhythm::TabRhythmAuto);
}

TEST_CASE("SE-21: track insertion, removal, and undo preserve per-track TabRhythm and TrackView",
          "[app][se21]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&score] { return !score.busy() && score.pageCount() > 0; }));
    score.addTrack(QStringLiteral("electric-bass"));
    REQUIRE(settle([&score] { return !score.busy(); }));
    score.addTrack(QStringLiteral("acoustic-guitar"));
    REQUIRE(settle([&score] { return !score.busy(); }));

    score.setTrackView(0, View::Both);
    score.setTrackTabRhythm(0, TabRhythm::TabRhythmShow);
    score.setTrackView(1, View::Tablature);
    score.setTrackTabRhythm(1, TabRhythm::TabRhythmHide);
    score.setTrackView(2, View::Standard);
    score.setTrackTabRhythm(2, TabRhythm::TabRhythmAuto);
    REQUIRE(settle([&score] { return !score.busy(); }));

    // Insert a track at index 0: tracks 0, 1, 2 shift to 1, 2, 3 with their choices intact.
    {
        Track inserted("Lead", {}, {Staff(Clef::Treble8vb, Tuning::standardGuitar())});
        REQUIRE(
            score.executeEdit(ghostnote::core::insertTrack(*score.song(), 0, std::move(inserted))));
        REQUIRE(settle([&score] { return !score.busy(); }));
        CHECK(score.trackView(0) == View::Both);
        CHECK(score.trackTabRhythm(0) == TabRhythm::TabRhythmAuto);
        CHECK(score.trackView(1) == View::Both);
        CHECK(score.trackTabRhythm(1) == TabRhythm::TabRhythmShow);
        CHECK(score.trackView(2) == View::Tablature);
        CHECK(score.trackTabRhythm(2) == TabRhythm::TabRhythmHide);
        CHECK(score.trackView(3) == View::Standard);
        CHECK(score.trackTabRhythm(3) == TabRhythm::TabRhythmAuto);
    }

    // Undo insertion: tracks shift back to 0, 1, 2 with their choices intact.
    score.undo();
    REQUIRE(settle([&score] { return !score.busy(); }));
    CHECK(score.trackView(0) == View::Both);
    CHECK(score.trackTabRhythm(0) == TabRhythm::TabRhythmShow);
    CHECK(score.trackView(1) == View::Tablature);
    CHECK(score.trackTabRhythm(1) == TabRhythm::TabRhythmHide);
    CHECK(score.trackView(2) == View::Standard);
    CHECK(score.trackTabRhythm(2) == TabRhythm::TabRhythmAuto);

    // Remove track 0: tracks 1, 2 shift to 0, 1.
    score.removeTrack(0);
    REQUIRE(settle([&score] { return !score.busy(); }));
    CHECK(score.trackView(0) == View::Tablature);
    CHECK(score.trackTabRhythm(0) == TabRhythm::TabRhythmHide);
    CHECK(score.trackView(1) == View::Standard);
    CHECK(score.trackTabRhythm(1) == TabRhythm::TabRhythmAuto);

    // Undo removal: tracks 1, 2 return to indices 1, 2.
    score.undo();
    REQUIRE(settle([&score] { return !score.busy(); }));
    CHECK(score.trackView(1) == View::Tablature);
    CHECK(score.trackTabRhythm(1) == TabRhythm::TabRhythmHide);
    CHECK(score.trackView(2) == View::Standard);
    CHECK(score.trackTabRhythm(2) == TabRhythm::TabRhythmAuto);
}

TEST_CASE("SE-21: exportPdf uses each track's selected TabRhythm", "[app][se21]") {
    ScoreDocument score;
    populateTwoTrackRhythmSong(score);
    score.setTrack(ScoreDocument::kAllTracks);
    score.setTrackView(0, View::Both);
    score.setTrackView(1, View::Tablature);
    REQUIRE(settle([&score] { return !score.busy(); }));

    QTemporaryDir folder;
    REQUIRE(folder.isValid());

    score.setTrackTabRhythm(0, TabRhythm::TabRhythmAuto);
    score.setTrackTabRhythm(1, TabRhythm::TabRhythmHide);
    REQUIRE(settle([&score] { return !score.busy(); }));
    const QByteArray pdfSuppressed = exportedPdf(score, folder);
    REQUIRE_FALSE(pdfSuppressed.isEmpty());

    score.setTrackTabRhythm(0, TabRhythm::TabRhythmShow);
    score.setTrackTabRhythm(1, TabRhythm::TabRhythmShow);
    REQUIRE(settle([&score] { return !score.busy(); }));
    const QByteArray pdfShown = exportedPdf(score, folder);
    REQUIRE_FALSE(pdfShown.isEmpty());

    CHECK(pdfShown != pdfSuppressed);
    CHECK(pdfShown.size() > pdfSuppressed.size());
}

TEST_CASE("SE-21: SongPane Track display exposes Auto/Show/Hide, voice note, disabled state, and "
          "accessible controls",
          "[app][se21][qml]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&score] { return !score.busy() && score.pageCount() > 0; }));
    score.addTrack(QStringLiteral("piano"));
    REQUIRE(settle([&score] { return !score.busy(); }));
    score.focusTrack(0);
    REQUIRE(settle([&score] { return !score.busy(); }));

    QQmlEngine engine;
    QList<QQmlError> warnings;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                     [&warnings](const QList<QQmlError>& list) { warnings.append(list); });

    QQuickWindow window;
    window.resize(400, 720);
    window.show();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));

    QQmlComponent songComp(&engine);
    songComp.loadFromModule("Ghostnote.App", "SongPane");
    INFO(songComp.errorString().toStdString());
    REQUIRE(songComp.isReady());

    std::unique_ptr<QObject> songObj(songComp.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("tab"), 1},
         {QStringLiteral("width"), 320.0},
         {QStringLiteral("height"), 700.0}}));
    auto* songPane = qobject_cast<QQuickItem*>(songObj.get());
    REQUIRE(songPane != nullptr);
    songPane->setParentItem(window.contentItem());
    QCoreApplication::processEvents();

    auto* control = findItem(songPane, QStringLiteral("trackTabRhythmControl"));
    auto* note = findItem(songPane, QStringLiteral("trackTabRhythmNote"));
    auto* tabButton = findItem(songPane, QStringLiteral("trackTablatureButton"));
    REQUIRE(control != nullptr);
    REQUIRE(note != nullptr);
    REQUIRE(tabButton != nullptr);

    // Track 0 is fretted and defaults to Both (tablature shown) + Auto.
    CHECK(control->isVisible());
    CHECK(control->isEnabled());
    CHECK(control->property("currentIndex").toInt() == 0);
    CHECK(note->property("text").toString().contains(QStringLiteral("first voice with notes")));

    // Activating Show and Hide through the QML control updates ScoreDocument.
    QMetaObject::invokeMethod(control, "activated", Q_ARG(int, 1));
    QCoreApplication::processEvents();
    CHECK(score.trackTabRhythm(0) == TabRhythm::TabRhythmShow);
    CHECK(control->property("currentIndex").toInt() == 1);

    QMetaObject::invokeMethod(control, "activated", Q_ARG(int, 2));
    QCoreApplication::processEvents();
    CHECK(score.trackTabRhythm(0) == TabRhythm::TabRhythmHide);
    CHECK(control->property("currentIndex").toInt() == 2);

    // Accessible controls check passes while enabled, and Tab stops select choices.
    AccessibleControls accessible;
    accessible.walk(songPane);
    CHECK(accessible.problems().isEmpty());
    const QList<QQuickItem*> stops = ghostnote::app::tabStops(control);
    REQUIRE(stops.size() == 3);
    QMetaObject::invokeMethod(stops.at(0), "choose");
    QCoreApplication::processEvents();
    CHECK(score.trackTabRhythm(0) == TabRhythm::TabRhythmAuto);
    QMetaObject::invokeMethod(stops.at(2), "choose");
    QCoreApplication::processEvents();
    CHECK(score.trackTabRhythm(0) == TabRhythm::TabRhythmHide);

    // Turning off tablature (Standard view) disables the choice and explains why.
    score.setTrackView(0, View::Standard);
    REQUIRE(settle([&score] { return !score.busy(); }));
    QCoreApplication::processEvents();
    CHECK(control->isVisible());
    CHECK_FALSE(control->isEnabled());
    CHECK(note->property("text").toString().contains(QStringLiteral("Show tablature")));
    CHECK(note->property("text").toString().contains(QStringLiteral("first voice with notes")));

    // Activating while disabled does not change ScoreDocument.
    QMetaObject::invokeMethod(control, "activated", Q_ARG(int, 0));
    QCoreApplication::processEvents();
    CHECK(score.trackTabRhythm(0) == TabRhythm::TabRhythmHide);

    // Re-enabling tablature restores the control and remembers the track's Hide choice.
    score.setTrackView(0, View::Tablature);
    REQUIRE(settle([&score] { return !score.busy(); }));
    QCoreApplication::processEvents();
    CHECK(control->isEnabled());
    CHECK(control->property("currentIndex").toInt() == 2);

    // Track 1 (piano, no tuning/tablature) hides Track display and disables the control.
    score.focusTrack(1);
    REQUIRE(settle([&score] { return !score.busy(); }));
    QCoreApplication::processEvents();
    CHECK_FALSE(control->isVisible());
    CHECK_FALSE(control->isEnabled());

    QStringList warningTexts;
    for (const QQmlError& warning : warnings) {
        if (!warning.toString().contains(
                QStringLiteral("The current style does not support customization"))) {
            warningTexts.append(warning.toString());
        }
    }
    INFO(warningTexts.join(QStringLiteral("\n")).toStdString());
    CHECK(warningTexts.isEmpty());
}
