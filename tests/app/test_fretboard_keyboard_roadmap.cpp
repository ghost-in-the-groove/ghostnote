// SPDX-License-Identifier: AGPL-3.0-or-later
// Milestone 6 roadmap verification tests for the fretboard and keyboard view
// in the lower panel (ADR-0377, ADR-0378).
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "audio_controller.hpp"
#include "caret_editor.hpp"
#include "instrument_view.hpp"
#include "instrument_view_item.hpp"
#include "lower_panel.hpp"
#include "meter_hub.hpp"
#include "panel_layout.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbols_on.hpp"
#include "window_state.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariant>
#include <QVariantList>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using ghostnote::app::CaretEditor;
using ghostnote::app::CaretPlace;
using ghostnote::app::InstrumentLabelMode;
using ghostnote::app::InstrumentOverlayMode;
using ghostnote::app::InstrumentSnapshot;
using ghostnote::app::instrumentSnapshot;
using ghostnote::app::InstrumentView;
using ghostnote::app::InstrumentViewKind;
using ghostnote::app::LowerLanes;
using ghostnote::app::MeterHub;
using ghostnote::app::PanelLayout;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::WindowState;
using ghostnote::app::testing::putSymbol;
using ghostnote::app::testing::SongToEdit;
using ghostnote::app::testing::takeSymbol;

QQuickItem* findItem(QQuickItem* item, const QString& name) {
    if (item == nullptr || item->objectName() == name) {
        return item;
    }
    for (QQuickItem* child : item->childItems()) {
        if (QQuickItem* found = findItem(child, name)) {
            return found;
        }
    }
    return nullptr;
}

QObject* findObject(QObject* root, const QString& name) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == name) {
        return root;
    }
    for (QObject* child : root->children()) {
        if (QObject* found = findObject(child, name)) {
            return found;
        }
    }
    return nullptr;
}

QObject* findMenuActionByText(QObject* menu, const QString& text) {
    if (menu == nullptr) {
        return nullptr;
    }
    QVariant countVar;
    if (QMetaObject::invokeMethod(menu, "itemAt", Qt::DirectConnection,
                                  Q_RETURN_ARG(QVariant, countVar), Q_ARG(int, 0))) {
        const int count = menu->property("count").toInt();
        for (int i = 0; i < count; ++i) {
            QVariant itemVar;
            if (QMetaObject::invokeMethod(menu, "itemAt", Qt::DirectConnection,
                                          Q_RETURN_ARG(QVariant, itemVar), Q_ARG(int, i))) {
                if (QObject* item = itemVar.value<QObject*>()) {
                    if (item->property("text").toString() == text) {
                        return item;
                    }
                    QVariant subMenuVar = item->property("subMenu");
                    if (QObject* subMenu = subMenuVar.value<QObject*>()) {
                        if (QObject* found = findMenuActionByText(subMenu, text)) {
                            return found;
                        }
                    }
                }
            }
        }
    }
    const QObjectList kids = menu->children();
    for (QObject* child : kids) {
        if (child->property("text").toString() == text) {
            return child;
        }
        if (QObject* found = findMenuActionByText(child, text)) {
            return found;
        }
    }
    return nullptr;
}

bool sendLeftPress(QQuickItem& item, const QPointF& pos) {
    QMouseEvent event(QEvent::MouseButtonPress, pos, pos, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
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

QImage renderView(InstrumentView& view, QColor bg = QColor(0xf3, 0xf2, 0xef)) {
    QImage img(static_cast<int>(view.width()), static_cast<int>(view.height()),
               QImage::Format_ARGB32_Premultiplied);
    img.fill(bg);
    QPainter painter(&img);
    view.paint(&painter);
    return img;
}

void configureLightPalette(InstrumentView& view) {
    view.setTrackHues(QVariantList{QColor(0x1f, 0x77, 0xb4), QColor(0xd9, 0x5f, 0x02)});
    view.setSurface(QColor(Qt::white));
    view.setBar(QColor(0xf3, 0xf2, 0xef));
    view.setLineColour(QColor(0xd0, 0xce, 0xc8));
    view.setInk(QColor(0x18, 0x17, 0x15));
    view.setInkSoft(QColor(0x66, 0x64, 0x60));
    view.setAccent(QColor(0x6c, 0x4c, 0xf5));
    view.setAccentInk(QColor(0x52, 0x38, 0xc8));
    view.setAccentWash(QColor(0x6c, 0x4c, 0xf5, 36));
}

QStringList filteredWarnings(const QList<QQmlError>& warnings) {
    QStringList out;
    for (const QQmlError& err : warnings) {
        const QString text = err.toString();
        if (!text.contains(QStringLiteral("The current style does not support customization"))) {
            out.append(text);
        }
    }
    return out;
}

} // namespace

TEST_CASE("Roadmap M6: LowerPanel hosts InstrumentView beside Piano roll, lazy-loads as one "
          "item, and skips per-frame repaints during playback",
          "[app][instrument_view][roadmap]") {
    PanelLayout layout;
    CHECK(layout.panel(QStringLiteral("instrument"))->place() == QStringLiteral("bottom"));
    CHECK(layout.panel(QStringLiteral("piano-roll"))->place() == QStringLiteral("bottom"));

    QQmlEngine engine;
    QList<QQmlError> qmlWarnings;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                     [&](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });

    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.typeDigit(3); // beat 0: [0.0, 0.5)
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(5); // beat 1: [0.5, 1.0)
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::PreviousBeat);

    doc.addTrack(QStringLiteral("piano"));
    REQUIRE(loaded.laidOut());
    doc.addTrack(QStringLiteral("drum-kit"));
    REQUIRE(loaded.laidOut());
    doc.setCaretTrack(0);
    REQUIRE(loaded.laidOut());

    LowerLanes lanes;
    lanes.syncWithDocument(&doc);
    MeterHub meters;

    QQuickWindow window;
    window.resize(900, 300);

    QQmlComponent lowerComp(&engine);
    lowerComp.loadFromModule("Ghostnote.App", "LowerPanel");
    INFO(lowerComp.errorString().toStdString());
    REQUIRE(lowerComp.isReady());

    std::unique_ptr<QObject> lowerObj(lowerComp.createWithInitialProperties(
        {{QStringLiteral("activeTab"), QStringLiteral("piano-roll")},
         {QStringLiteral("document"), QVariant::fromValue(&doc)},
         {QStringLiteral("lanes"), QVariant::fromValue(&lanes)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("width"), 900},
         {QStringLiteral("height"), 240}}));
    auto* lowerPanel = qobject_cast<QQuickItem*>(lowerObj.get());
    REQUIRE(lowerPanel != nullptr);
    lowerPanel->setParentItem(window.contentItem());
    window.show();
    QCoreApplication::processEvents();

    // Instrument tab pill sits immediately beside Piano roll in the lower panel tool row.
    auto* tabPianoRoll = findItem(lowerPanel, QStringLiteral("lowerTabPianoRoll"));
    auto* tabInstrument = findItem(lowerPanel, QStringLiteral("lowerTabInstrument"));
    REQUIRE(tabPianoRoll != nullptr);
    REQUIRE(tabInstrument != nullptr);
    CHECK(tabInstrument->x() > tabPianoRoll->x());
    CHECK(tabInstrument->property("text").toString() == QStringLiteral("Fretboard"));

    // Lazy Loader: InstrumentView is NOT created while Piano roll is active.
    auto* loader = findItem(lowerPanel, QStringLiteral("instrumentPaneLoader"));
    REQUIRE(loader != nullptr);
    CHECK_FALSE(loader->property("active").toBool());
    CHECK(findItem(lowerPanel, QStringLiteral("instrumentView")) == nullptr);

    // Switching to "instrument" instantiates a single InstrumentView item with no child items.
    lowerPanel->setProperty("activeTab", QStringLiteral("instrument"));
    REQUIRE(
        settle([&] { return findItem(lowerPanel, QStringLiteral("instrumentView")) != nullptr; }));
    auto* view =
        qobject_cast<InstrumentView*>(findItem(lowerPanel, QStringLiteral("instrumentView")));
    REQUIRE(view != nullptr);
    CHECK(view->childItems().isEmpty());
    CHECK(view->kind() == QStringLiteral("fretboard"));

    // Track switching updates tab text ("Fretboard" <-> "Keyboard") and view kind.
    doc.setCaretTrack(1);
    REQUIRE(settle([&] { return view->kind() == QStringLiteral("keyboard"); }));
    CHECK(tabInstrument->property("text").toString() == QStringLiteral("Keyboard"));

    doc.setCaretTrack(2);
    REQUIRE(settle([&] { return view->kind() == QStringLiteral("none"); }));

    doc.setCaretTrack(0);
    REQUIRE(settle([&] { return view->kind() == QStringLiteral("fretboard"); }));
    CHECK(tabInstrument->property("text").toString() == QStringLiteral("Fretboard"));

    // During playback through LowerPanel, advancing cursorSeconds within one held note does not
    // repaint; crossing into the next note repaints.
    lowerPanel->setProperty("playing", true);
    lowerPanel->setProperty("cursorSeconds", 0.05);
    REQUIRE(settle([&] {
        return view->snapshot().active.size() == 1 && view->snapshot().active[0].fret == 3;
    }));
    pump(60);
    const int paintsHeld = InstrumentView::paints();

    for (const double t : {0.12, 0.20, 0.30, 0.42}) {
        lowerPanel->setProperty("cursorSeconds", t);
        QCoreApplication::processEvents();
    }
    pump(60);
    CHECK(InstrumentView::paints() == paintsHeld);

    lowerPanel->setProperty("cursorSeconds", 0.55);
    REQUIRE(settle([&] {
        return InstrumentView::paints() > paintsHeld && !view->snapshot().active.empty() &&
               view->snapshot().active[0].fret == 5;
    }));

    INFO(filteredWarnings(qmlWarnings).join(QStringLiteral(" | ")).toStdString());
    CHECK(filteredWarnings(qmlWarnings).isEmpty());
}

TEST_CASE("Roadmap M6: PlayedNote::string fallback, keyboard playback/stopped lighting, finger "
          "numbers, tuning/capo/frets, and faint other-track hues",
          "[app][instrument_view][roadmap]") {
    using ghostnote::audio::Sequence;
    using ghostnote::core::Beat;
    using ghostnote::core::Clef;
    using ghostnote::core::Duration;
    using ghostnote::core::Finger;
    using ghostnote::core::Instrument;
    using ghostnote::core::InstrumentKind;
    using ghostnote::core::Note;
    using ghostnote::core::NoteValue;
    using ghostnote::core::Pitch;
    using ghostnote::core::Song;
    using ghostnote::core::Staff;
    using ghostnote::core::Track;
    using ghostnote::core::Tuning;

    // 1. PlayedNote::string resolves string and capo-relative fret even without written
    // FretPosition.
    {
        Song song;
        song.addTrack(Track("Guitar",
                            Instrument{.name = "Guitar",
                                       .kind = InstrumentKind::Fretted,
                                       .midiProgram = 27,
                                       .writtenOffset = 12},
                            {Staff(Clef::Treble8vb, Tuning::standardGuitar(), 2)}));
        song.appendMeasures(1);
        Staff& staff = song.track(0).staff(0);
        // String 2, relative fret 3 under capo 2 => B3(59) + 2 + 3 = 64.
        Note n = staff.frettedNoteAt(0, 2, 3);
        staff.measure(0).voices[0].beats = {
            Beat{.duration = Duration(NoteValue::Whole), .notes = {n}},
        };
        const Sequence seq(song);
        REQUIRE(seq.notes().size() == 1);
        REQUIRE(seq.notes()[0].string == 2);

        // Strip written FretPosition after sequencing; InstrumentSnapshot still reads
        // PlayedNote::string.
        staff.measure(0).voices[0].beats[0].notes[0].position.reset();
        const InstrumentSnapshot snap = instrumentSnapshot(
            song, &seq, CaretPlace{.track = 0}, 0.1, {}, ghostnote::app::maxNoteDuration(seq));
        REQUIRE(snap.active.size() == 1);
        CHECK(snap.active[0].string == 2);
        CHECK(snap.active[0].fret == 3);
        CHECK(snap.active[0].midi == 64);
    }

    // 2. Keyboard playback vs stopped lighting, finger numbers (fretted & keyboard), and
    //    other-tracks faint hues on both fretboard and keyboard.
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    CaretEditor& editor = loaded.editor;

    // Track 0 (guitar): beat 0 has string 6 fret 3 with Thumb ("T"), beat 1 has rest.
    doc.typeDigit(3);
    REQUIRE(loaded.laidOut());
    putSymbol(doc, "fingering", "T");
    REQUIRE(loaded.laidOut());

    // Track 1 (second guitar): beat 0 has string 1 fret 5 (A4 = 69).
    doc.addTrack(QStringLiteral("electric-guitar"));
    REQUIRE(loaded.laidOut());
    doc.setCaretTrack(1);
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::StringUp);
    doc.typeDigit(5);
    REQUIRE(loaded.laidOut());

    // Track 2 (piano): beat 0 = C4 (60) with finger Index (2), beat 1 = E4 (64) with finger Little
    // (5).
    doc.addTrack(QStringLiteral("piano"));
    REQUIRE(loaded.laidOut());
    doc.setCaretTrack(2);
    REQUIRE(loaded.laidOut());
    editor.toggleInstrumentNote(0, -1, 60);
    REQUIRE(loaded.laidOut());
    putSymbol(doc, "fingering", "2");
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    editor.toggleInstrumentNote(0, -1, 64);
    REQUIRE(loaded.laidOut());
    putSymbol(doc, "fingering", "5");
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::PreviousBeat);

    QQuickWindow window;
    window.resize(760, 220);
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });

    InstrumentView view(window.contentItem());
    view.setSize(QSizeF(760.0, 200.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setEditor(&editor);
    configureLightPalette(view);
    view.setTrackHues(
        QVariantList{QColor(0x1f, 0x77, 0xb4), QColor(0x2c, 0xa0, 0x2c), QColor(0xd9, 0x5f, 0x02)});

    // Finger number rendered on fretboard (Thumb = "T").
    doc.setCaretTrack(0);
    REQUIRE(settle([&] { return view.kind() == QStringLiteral("fretboard"); }));
    REQUIRE(view.snapshot().active.size() == 1);
    CHECK(view.snapshot().active[0].finger == Finger::Thumb);
    const QImage fretWithFinger = renderView(view);

    // Other tracks off by default; enabling "others=1" renders tracks 1 & 2 faintly in their hues.
    CHECK(view.snapshot().otherTracks.empty());
    view.setOptionsState(QStringLiteral("others=1"));
    REQUIRE(view.snapshot().otherTracks.size() == 2);
    CHECK(view.snapshot().otherTracks[0].track == 1);
    CHECK(view.snapshot().otherTracks[1].track == 2);
    const QImage fretWithOtherGreen = renderView(view);
    CHECK(fretWithOtherGreen != fretWithFinger);

    view.setTrackHues(
        QVariantList{QColor(0x1f, 0x77, 0xb4), QColor(0xe3, 0x1a, 0x1c), QColor(0xd9, 0x5f, 0x02)});
    const QImage fretWithOtherRed = renderView(view);
    CHECK(fretWithOtherRed != fretWithOtherGreen);

    // Removing finger changes rendered fretboard badge.
    view.setOptionsState(QString{});
    takeSymbol(doc, "fingering");
    REQUIRE(loaded.laidOut());
    CHECK(renderView(view) != fretWithFinger);

    // Keyboard: stopped shows caret's beat 0 (C4=60, finger Index); playing at 0.55s lights beat 1
    // (E4=64, finger Little).
    doc.setCaretTrack(2);
    REQUIRE(settle([&] { return view.kind() == QStringLiteral("keyboard"); }));
    REQUIRE(view.snapshot().active.size() == 1);
    CHECK(view.snapshot().active[0].midi == 60);
    CHECK(view.snapshot().active[0].finger == Finger::Index);
    const QImage keyStoppedWithFinger = renderView(view);

    // Other tracks on keyboard shows guitar tracks' notes faintly in their hues.
    view.setOptionsState(QStringLiteral("others=1"));
    CHECK(view.snapshot().otherTracks.size() == 2);
    const QImage keyWithOthers = renderView(view);
    CHECK(keyWithOthers != keyStoppedWithFinger);

    view.setOptionsState(QString{});
    view.setPlaying(true);
    axis.setPosition(0.55);
    REQUIRE(view.snapshot().active.size() == 1);
    CHECK(view.snapshot().active[0].midi == 64);
    CHECK(view.snapshot().active[0].finger == Finger::Little);
    CHECK(renderView(view) != keyStoppedWithFinger);

    // Removing finger on beat 0 changes rendered keyboard key badge.
    view.setPlaying(false);
    axis.setPosition(-1.0);
    takeSymbol(doc, "fingering");
    REQUIRE(loaded.laidOut());
    CHECK(renderView(view) != keyStoppedWithFinger);
}

TEST_CASE("Roadmap M6: keyboard and left-handed fretboard mouse clicks toggle notes in 1 undo "
          "step and forward audition through LowerPanel",
          "[app][instrument_view][roadmap]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    CaretEditor& editor = loaded.editor;

    // 1. Left-handed fretboard click adds & removes in 1 undo step.
    QQuickWindow window;
    window.resize(760, 220);
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });

    InstrumentView view(window.contentItem());
    view.setSize(QSizeF(760.0, 200.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setEditor(&editor);
    view.setOptionsState(QStringLiteral("left=1"));

    std::vector<int> auditioned;
    QObject::connect(&view, &InstrumentView::noteAuditionRequested,
                     [&auditioned](int midi) { auditioned.push_back(midi); });

    REQUIRE(view.fretboard().leftHanded);
    REQUIRE(view.fretboard().fretSlots.size() > 7);
    // String 1 (top), physical fret 7 on left-handed neck => E4(64) + 7 = 71.
    const QPointF leftFret7(view.fretboard().fretSlots[7].center(), view.fretboard().stringY[0]);
    REQUIRE(sendLeftPress(view, leftFret7));
    REQUIRE(loaded.laidOut());
    CHECK(auditioned == std::vector<int>{71});
    {
        const auto& notes = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 1);
        CHECK(notes[0].position->string == 1);
        CHECK(notes[0].position->fret == 7);
        CHECK(notes[0].pitch.midiNumber() == 71);
    }
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats.empty());

    // 2. Keyboard mousePressEvent: click black key C#4 (61) and white key E4 (64), toggle off,
    // undo.
    doc.addTrack(QStringLiteral("piano"));
    REQUIRE(loaded.laidOut());
    doc.setCaretTrack(1);
    REQUIRE(settle([&] { return view.kind() == QStringLiteral("keyboard"); }));
    auditioned.clear();

    const auto findKeyCenter = [&](int midi, bool black) {
        const auto& keys = black ? view.keyboard().blackKeys : view.keyboard().whiteKeys;
        const auto it = std::ranges::find(keys, midi, &ghostnote::app::KeyboardKey::midi);
        REQUIRE(it != keys.end());
        return it->rect.center();
    };
    const QPointF cs4Center = findKeyCenter(61, true);
    const QPointF e4Center = findKeyCenter(64, false);

    REQUIRE(sendLeftPress(view, cs4Center));
    REQUIRE(loaded.laidOut());
    REQUIRE(sendLeftPress(view, e4Center));
    REQUIRE(loaded.laidOut());
    CHECK(auditioned == std::vector<int>{61, 64});
    {
        const auto& notes = doc.song()->track(1).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 2);
        CHECK(notes[0].pitch.midiNumber() == 64);
        CHECK(notes[1].pitch.midiNumber() == 61);
    }

    // Click C#4 again -> removes it in 1 undo step ("Delete note").
    REQUIRE(sendLeftPress(view, cs4Center));
    REQUIRE(loaded.laidOut());
    CHECK(auditioned == std::vector<int>{61, 64, 61});
    CHECK(doc.undoName() == ScoreDocument::tr("Delete note"));
    {
        const auto& notes = doc.song()->track(1).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 1);
        CHECK(notes[0].pitch.midiNumber() == 64);
    }
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(1).staff(0).measure(0).voices[0].beats[0].notes.size() == 2);

    // 3. LowerPanel forwards noteAuditionRequested when its InstrumentView is clicked.
    QQmlEngine engine;
    LowerLanes lanes;
    lanes.syncWithDocument(&doc);
    MeterHub meters;
    QQmlComponent lowerComp(&engine);
    lowerComp.loadFromModule("Ghostnote.App", "LowerPanel");
    REQUIRE(lowerComp.isReady());
    std::unique_ptr<QObject> lowerObj(lowerComp.createWithInitialProperties(
        {{QStringLiteral("activeTab"), QStringLiteral("instrument")},
         {QStringLiteral("document"), QVariant::fromValue(&doc)},
         {QStringLiteral("lanes"), QVariant::fromValue(&lanes)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("width"), 800},
         {QStringLiteral("height"), 240}}));
    auto* lowerPanel = qobject_cast<QQuickItem*>(lowerObj.get());
    REQUIRE(lowerPanel != nullptr);
    lowerPanel->setParentItem(window.contentItem());
    window.show();
    REQUIRE(
        settle([&] { return findItem(lowerPanel, QStringLiteral("instrumentView")) != nullptr; }));

    QQmlComponent watcherComp(&engine);
    watcherComp.setData(
        "import QtQuick\n"
        "Connections {\n"
        "  property var midis: []\n"
        "  function onNoteAuditionRequested(midi) { midis = midis.concat([midi]); }\n"
        "}\n",
        QUrl());
    REQUIRE(watcherComp.isReady());
    std::unique_ptr<QObject> watcher(watcherComp.createWithInitialProperties(
        {{QStringLiteral("target"), QVariant::fromValue(lowerPanel)}}));
    REQUIRE(watcher != nullptr);

    auto* panelView =
        qobject_cast<InstrumentView*>(findItem(lowerPanel, QStringLiteral("instrumentView")));
    REQUIRE(panelView != nullptr);
    const QPointF g4Center = [&] {
        const auto it = std::ranges::find(panelView->keyboard().whiteKeys, 67,
                                          &ghostnote::app::KeyboardKey::midi);
        REQUIRE(it != panelView->keyboard().whiteKeys.end());
        return it->rect.center();
    }();
    REQUIRE(sendLeftPress(*panelView, g4Center));
    REQUIRE(loaded.laidOut());
    const QVariantList forwarded = watcher->property("midis").toList();
    REQUIRE(forwarded.size() == 1);
    CHECK(forwarded[0].toInt() == 67);
}

TEST_CASE("Roadmap M6: simple default, LowerPanel Show menu options, visual overlays/labels, "
          "and persistence across runs via WindowState",
          "[app][instrument_view][roadmap]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString iniPath = dir.filePath(QStringLiteral("instrument_prefs.ini"));

    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    CaretEditor& editor = loaded.editor;

    // Key of D major (2 sharps), beat 0 chord "Em7", beat 1 chord "A7" with note F#4.
    doc.setKeySignature(2, false);
    REQUIRE(loaded.laidOut());
    doc.typeDigit(0); // string 6 open E2
    REQUIRE(loaded.laidOut());
    editor.setChordSymbol(QStringLiteral("Em7"));
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.moveCaret(ScoreDocument::CaretMove::StringUp);
    doc.moveCaret(ScoreDocument::CaretMove::StringUp);
    doc.moveCaret(ScoreDocument::CaretMove::StringUp);
    doc.moveCaret(ScoreDocument::CaretMove::StringUp);
    doc.moveCaret(ScoreDocument::CaretMove::StringUp);
    doc.typeDigit(2); // string 1 fret 2 = F#4
    REQUIRE(loaded.laidOut());
    editor.setChordSymbol(QStringLiteral("A7"));
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::PreviousBeat);

    // Also add a piano track to verify "Left-handed neck" menu item disables on keyboard.
    doc.addTrack(QStringLiteral("piano"));
    REQUIRE(loaded.laidOut());
    doc.setCaretTrack(0);
    REQUIRE(loaded.laidOut());

    QString savedLanesState;
    {
        QQmlEngine engine;
        QList<QQmlError> qmlWarnings;
        QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                         [&](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });

        LowerLanes lanes;
        lanes.syncWithDocument(&doc);
        MeterHub meters;
        QQuickWindow window;
        window.resize(900, 300);

        QQmlComponent lowerComp(&engine);
        lowerComp.loadFromModule("Ghostnote.App", "LowerPanel");
        REQUIRE(lowerComp.isReady());
        std::unique_ptr<QObject> lowerObj(lowerComp.createWithInitialProperties(
            {{QStringLiteral("activeTab"), QStringLiteral("instrument")},
             {QStringLiteral("document"), QVariant::fromValue(&doc)},
             {QStringLiteral("lanes"), QVariant::fromValue(&lanes)},
             {QStringLiteral("meters"), QVariant::fromValue(&meters)},
             {QStringLiteral("width"), 900},
             {QStringLiteral("height"), 240}}));
        auto* lowerPanel = qobject_cast<QQuickItem*>(lowerObj.get());
        REQUIRE(lowerPanel != nullptr);
        lowerPanel->setParentItem(window.contentItem());
        window.show();
        REQUIRE(settle(
            [&] { return findItem(lowerPanel, QStringLiteral("instrumentView")) != nullptr; }));

        auto* view =
            qobject_cast<InstrumentView*>(findItem(lowerPanel, QStringLiteral("instrumentView")));
        REQUIRE(view != nullptr);

        // Simple: opens showing only the current notes.
        CHECK(lanes.instrumentOptions().isEmpty());
        CHECK(view->snapshot().upcoming.empty());
        CHECK(view->snapshot().otherTracks.empty());
        CHECK(view->snapshot().chordName.isEmpty());
        CHECK(std::ranges::none_of(view->snapshot().highlightedPitchClasses,
                                   [](bool on) { return on; }));
        CHECK_FALSE(view->fretboard().leftHanded);
        REQUIRE(view->snapshot().active.size() == 1);
        CHECK(view->snapshot().active[0].label.isEmpty());
        const QImage simpleImg = renderView(*view);

        auto* showBtn = findItem(lowerPanel, QStringLiteral("lowerInstrumentShowButton"));
        REQUIRE(showBtn != nullptr);
        CHECK(showBtn->isVisible());

        auto* showMenu = findObject(lowerPanel, QStringLiteral("lowerInstrumentShowMenu"));
        auto* nextItem = findObject(lowerPanel, QStringLiteral("lowerInstrumentShowNext"));
        auto* othersItem = findObject(lowerPanel, QStringLiteral("lowerInstrumentShowOthers"));
        auto* leftItem = findObject(lowerPanel, QStringLiteral("lowerInstrumentShowLeftHanded"));
        REQUIRE(showMenu != nullptr);
        REQUIRE(nextItem != nullptr);
        REQUIRE(othersItem != nullptr);
        REQUIRE(leftItem != nullptr);
        CHECK(leftItem->property("enabled").toBool());

        // Left-handed menu item disables on keyboard track, re-enables on guitar track.
        doc.setCaretTrack(1);
        REQUIRE(settle([&] { return !leftItem->property("enabled").toBool(); }));
        doc.setCaretTrack(0);
        REQUIRE(settle([&] { return leftItem->property("enabled").toBool(); }));

        // Toggle "Next notes" -> dashed upcoming note appears.
        REQUIRE(QMetaObject::invokeMethod(nextItem, "triggered"));
        REQUIRE(settle([&] { return view->snapshot().upcoming.size() == 1; }));
        CHECK(view->snapshot().upcoming[0].fret == 2);
        CHECK(renderView(*view) != simpleImg);

        // Toggle "Other tracks" and "Left-handed neck".
        REQUIRE(QMetaObject::invokeMethod(othersItem, "triggered"));
        REQUIRE(QMetaObject::invokeMethod(leftItem, "triggered"));
        REQUIRE(settle([&] { return view->fretboard().leftHanded; }));

        // The choice of labels in the header: No names -> Notes -> Degrees (ADR-0488).
        auto* labels = findItem(lowerPanel, QStringLiteral("lowerInstrumentLabels"));
        REQUIRE(labels != nullptr);
        CHECK(labels->property("currentIndex").toInt() == 0);

        REQUIRE(QMetaObject::invokeMethod(labels, "activated", Q_ARG(int, 1)));
        REQUIRE(settle([&] {
            return view->snapshot().active.size() == 1 &&
                   view->snapshot().active[0].label == QStringLiteral("E") &&
                   view->snapshot().upcoming.size() == 1 &&
                   view->snapshot().upcoming[0].label == QStringLiteral("F\u266F");
        }));

        CHECK(labels->property("currentIndex").toInt() == 1);

        REQUIRE(QMetaObject::invokeMethod(labels, "activated", Q_ARG(int, 2)));
        REQUIRE(settle([&] {
            return view->snapshot().active.size() == 1 &&
                   view->snapshot().active[0].label == QStringLiteral("2") &&
                   view->snapshot().upcoming.size() == 1 &&
                   view->snapshot().upcoming[0].label == QStringLiteral("3");
        }));

        // Overlay submenu: Key scale -> Chord tones.
        QObject* keyScaleItem = findMenuActionByText(showMenu, QStringLiteral("Key scale"));
        QObject* chordTonesItem = findMenuActionByText(showMenu, QStringLiteral("Chord tones"));
        REQUIRE(keyScaleItem != nullptr);
        REQUIRE(chordTonesItem != nullptr);

        REQUIRE(QMetaObject::invokeMethod(keyScaleItem, "triggered"));
        REQUIRE(settle([&] {
            return view->snapshot().chordName.isEmpty() &&
                   view->snapshot().highlightedPitchClasses[2] &&
                   view->snapshot().highlightedPitchClasses[6];
        }));
        const QImage scaleImg = renderView(*view);
        CHECK(scaleImg != simpleImg);

        REQUIRE(QMetaObject::invokeMethod(chordTonesItem, "triggered"));
        REQUIRE(settle([&] { return view->snapshot().chordName == QStringLiteral("Em7"); }));
        auto* chordLabel = findItem(lowerPanel, QStringLiteral("lowerChordName"));
        REQUIRE(chordLabel != nullptr);
        CHECK(chordLabel->property("text").toString() == QStringLiteral("Em7"));
        CHECK(renderView(*view) != scaleImg);

        // Moving to beat 1 updates the overlay and header together.
        doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
        REQUIRE(settle([&] { return view->snapshot().chordName == QStringLiteral("A7"); }));

        CHECK(chordLabel->property("text").toString() == QStringLiteral("A7"));
        CHECK(lanes.instrumentOptions() ==
              QStringLiteral("next=1;others=1;labels=degrees;overlay=chord;left=1"));

        // Persist through WindowState (the same path Main.qml binds to lowerLanes.state).
        WindowState state;
        state.setSettingsFile(iniPath);
        state.setRemember(true);
        state.setProperty("lowerLanes", lanes.state());
        savedLanesState = lanes.state();
        state.save();

        INFO(filteredWarnings(qmlWarnings).join(QStringLiteral(" | ")).toStdString());
        CHECK(filteredWarnings(qmlWarnings).isEmpty());
    }

    // Fresh run: restore WindowState from disk -> LowerLanes -> LowerPanel -> InstrumentView.
    WindowState restoredState;
    restoredState.setSettingsFile(iniPath);
    restoredState.setRemember(true);
    REQUIRE(restoredState.restored());
    CHECK(restoredState.lowerLanes() == savedLanesState);

    LowerLanes restoredLanes;
    restoredLanes.setState(restoredState.lowerLanes());
    CHECK(restoredLanes.instrumentOptions() ==
          QStringLiteral("next=1;others=1;labels=degrees;overlay=chord;left=1"));

    QQmlEngine engine;
    MeterHub meters;
    QQuickWindow window;
    window.resize(900, 300);
    QQmlComponent lowerComp(&engine);
    lowerComp.loadFromModule("Ghostnote.App", "LowerPanel");
    REQUIRE(lowerComp.isReady());
    std::unique_ptr<QObject> lowerObj(lowerComp.createWithInitialProperties(
        {{QStringLiteral("activeTab"), QStringLiteral("instrument")},
         {QStringLiteral("document"), QVariant::fromValue(&doc)},
         {QStringLiteral("lanes"), QVariant::fromValue(&restoredLanes)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("width"), 900},
         {QStringLiteral("height"), 240}}));
    auto* lowerPanel = qobject_cast<QQuickItem*>(lowerObj.get());
    REQUIRE(lowerPanel != nullptr);
    lowerPanel->setParentItem(window.contentItem());
    REQUIRE(
        settle([&] { return findItem(lowerPanel, QStringLiteral("instrumentView")) != nullptr; }));

    auto* view =
        qobject_cast<InstrumentView*>(findItem(lowerPanel, QStringLiteral("instrumentView")));
    REQUIRE(view != nullptr);
    CHECK(view->optionsState() ==
          QStringLiteral("next=1;others=1;labels=degrees;overlay=chord;left=1"));
    CHECK(view->fretboard().leftHanded);
    CHECK(view->snapshot().chordName == QStringLiteral("A7"));
    REQUIRE(view->snapshot().active.size() == 1);
    CHECK(view->snapshot().active[0].label == QStringLiteral("3"));
    CHECK(findObject(lowerPanel, QStringLiteral("lowerInstrumentShowNext"))
              ->property("chosen")
              .toBool());
    CHECK(findObject(lowerPanel, QStringLiteral("lowerInstrumentShowOthers"))
              ->property("chosen")
              .toBool());
    CHECK(findObject(lowerPanel, QStringLiteral("lowerInstrumentShowLeftHanded"))
              ->property("chosen")
              .toBool());
}

namespace {

class FakeAuditionDevice final : public ghostnote::audio::OutputDevice {
public:
    std::expected<void, std::string> open(const ghostnote::audio::OutputDeviceChoice&) override {
        open_.store(true);
        return {};
    }
    std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override {
        return open_.load() ? "Fake / Default" : std::string();
    }
    [[nodiscard]] double sampleRate() const override { return open_.load() ? 48000.0 : 0.0; }
    void setSource(ghostnote::audio::AudioSource*) override {}
    void playTone(double frequencyHz, double seconds) noexcept override {
        lastToneHz_.store(frequencyHz);
        lastToneSeconds_.store(seconds);
        ++tones_;
    }
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}

    [[nodiscard]] int tones() const { return tones_.load(); }
    [[nodiscard]] double lastToneHz() const { return lastToneHz_.load(); }
    [[nodiscard]] double lastToneSeconds() const { return lastToneSeconds_.load(); }

private:
    std::atomic<bool> open_{false};
    std::atomic<int> tones_{0};
    std::atomic<double> lastToneHz_{0.0};
    std::atomic<double> lastToneSeconds_{0.0};
};

double midiToHz(int midi) {
    return 440.0 * std::pow(2.0, (static_cast<double>(midi) - 69.0) / 12.0);
}

} // namespace

TEST_CASE("Roadmap M6: fretboard and keyboard clicks add/remove in 1 undo step, audition via "
          "AudioController, and handle open strings, capo, repeats, and playback safely",
          "[app][instrument_view][roadmap]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    CaretEditor& editor = loaded.editor;

    FakeAuditionDevice* rawDevice = nullptr;
    AudioController audio([&] {
        auto dev = std::make_unique<FakeAuditionDevice>();
        rawDevice = dev.get();
        return dev;
    });
    audio.setDocument(&doc);

    LowerLanes lanes;
    lanes.syncWithDocument(&doc);
    MeterHub meters;
    QQuickWindow window;
    window.resize(860, 260);
    QQmlEngine engine;
    QQmlComponent lowerComp(&engine);
    lowerComp.loadFromModule("Ghostnote.App", "LowerPanel");
    REQUIRE(lowerComp.isReady());

    std::unique_ptr<QObject> lowerObj(lowerComp.createWithInitialProperties(
        {{QStringLiteral("activeTab"), QStringLiteral("instrument")},
         {QStringLiteral("document"), QVariant::fromValue(&doc)},
         {QStringLiteral("lanes"), QVariant::fromValue(&lanes)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("width"), 860},
         {QStringLiteral("height"), 240}}));
    auto* lowerPanel = qobject_cast<QQuickItem*>(lowerObj.get());
    REQUIRE(lowerPanel != nullptr);
    lowerPanel->setParentItem(window.contentItem());
    window.show();
    REQUIRE(
        settle([&] { return findItem(lowerPanel, QStringLiteral("instrumentView")) != nullptr; }));

    // Wire LowerPanel::noteAuditionRequested to AudioController using the same rule as Main.qml.
    QObject::connect(lowerPanel, SIGNAL(noteAuditionRequested(int)), &audio,
                     SLOT(auditionMidi(int)));
    // Wait until AudioController has opened the fake device or let auditionMidi open it.
    auto* view =
        qobject_cast<InstrumentView*>(findItem(lowerPanel, QStringLiteral("instrumentView")));
    REQUIRE(view != nullptr);
    REQUIRE(view->kind() == QStringLiteral("fretboard"));
    REQUIRE(view->fretboard().fretSlots.size() > 7);
    REQUIRE(view->fretboard().stringY.size() == 6);

    // 1. Right-handed open string click (string 6 fret 0 => E2 = 40): adds note + auditions.
    const QPointF openString6(view->fretboard().fretSlots[0].center(),
                              view->fretboard().stringY[5]);
    REQUIRE(sendLeftPress(*view, openString6));
    REQUIRE(loaded.laidOut());
    REQUIRE(settle([&] { return rawDevice != nullptr && rawDevice->tones() == 1; }));
    CHECK(rawDevice->lastToneHz() == Catch::Approx(midiToHz(40)).margin(0.05));
    CHECK(rawDevice->lastToneSeconds() == Catch::Approx(0.18));
    CHECK_FALSE(audio.playing());
    {
        const auto& notes = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 1);
        CHECK(notes[0].position->string == 6);
        CHECK(notes[0].position->fret == 0);
        CHECK(notes[0].pitch.midiNumber() == 40);
    }

    // 2. Right-handed fretted click (string 2 fret 3 => D4 = 62): adds to chord in 1 undo step.
    const QPointF s2f3(view->fretboard().fretSlots[3].center(), view->fretboard().stringY[1]);
    REQUIRE(sendLeftPress(*view, s2f3));
    REQUIRE(loaded.laidOut());
    REQUIRE(settle([&] { return rawDevice->tones() == 2; }));
    CHECK(rawDevice->lastToneHz() == Catch::Approx(midiToHz(62)).margin(0.05));
    {
        const auto& notes = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 2);
        CHECK(notes[0].position->string == 2);
        CHECK(notes[0].position->fret == 3);
        CHECK(notes[1].position->string == 6);
        CHECK(notes[1].position->fret == 0);
    }

    // 3. Click another fret on same string (string 2 fret 5 => E4 = 64): replaces in 1 undo step.
    const QPointF s2f5(view->fretboard().fretSlots[5].center(), view->fretboard().stringY[1]);
    REQUIRE(sendLeftPress(*view, s2f5));
    REQUIRE(loaded.laidOut());
    REQUIRE(settle([&] { return rawDevice->tones() == 3; }));
    CHECK(rawDevice->lastToneHz() == Catch::Approx(midiToHz(64)).margin(0.05));
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].position->fret == 5);
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].position->fret == 3);

    // 4. Click open string 6 again -> removes E2 in 1 undo step and auditions E2.
    REQUIRE(sendLeftPress(*view, openString6));
    REQUIRE(loaded.laidOut());
    REQUIRE(settle([&] { return rawDevice->tones() == 4; }));
    CHECK(rawDevice->lastToneHz() == Catch::Approx(midiToHz(40)).margin(0.05));
    CHECK(doc.undoName() == ScoreDocument::tr("Delete note"));
    REQUIRE(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes.size() == 1);
    doc.undo();
    REQUIRE(loaded.laidOut());
    REQUIRE(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes.size() == 2);

    // 5. Capo = 2: behind capo ignored; clicking capo slot or nut adds/removes relative fret 0.
    const QString tuningNotes = doc.trackTuning(0).value(QStringLiteral("notes")).toString();
    doc.setTrackTuning(0, tuningNotes, 2, true);
    REQUIRE(loaded.laidOut());
    REQUIRE(settle([&] { return view->fretboard().capo == 2; }));

    const int tonesBeforeBehindCapo = rawDevice->tones();
    const QPointF behindCapo(view->fretboard().fretSlots[1].center(), view->fretboard().stringY[0]);
    sendLeftPress(*view, behindCapo);
    pump(30);
    CHECK(rawDevice->tones() == tonesBeforeBehindCapo);

    // Click at capo slot (physical fret 2) on string 1 => relative fret 0, E4(64)+2 = F#4(66).
    const QPointF atCapoS1(view->fretboard().fretSlots[2].center(), view->fretboard().stringY[0]);
    REQUIRE(sendLeftPress(*view, atCapoS1));
    REQUIRE(loaded.laidOut());
    REQUIRE(settle([&] { return rawDevice->tones() == tonesBeforeBehindCapo + 1; }));
    CHECK(rawDevice->lastToneHz() == Catch::Approx(midiToHz(66)).margin(0.05));
    {
        const auto& notes = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() >= 1);
        CHECK(notes[0].position->string == 1);
        CHECK(notes[0].position->fret == 0);
        CHECK(notes[0].pitch.midiNumber() == 66);
    }

    // Click nut zone (slot 0) on string 1 => toggles relative fret 0 off in 1 undo step.
    const QPointF nutS1(view->fretboard().fretSlots[0].center(), view->fretboard().stringY[0]);
    REQUIRE(sendLeftPress(*view, nutS1));
    REQUIRE(loaded.laidOut());
    REQUIRE(settle([&] { return rawDevice->tones() == tonesBeforeBehindCapo + 2; }));
    CHECK(rawDevice->lastToneHz() == Catch::Approx(midiToHz(66)).margin(0.05));
    CHECK(doc.undoName() == ScoreDocument::tr("Delete note"));

    // 6. Left-handed open string click (capo 2, string 6 => F#2 = 42).
    view->setOptionsState(QStringLiteral("left=1"));
    REQUIRE(settle([&] { return view->fretboard().leftHanded; }));
    const QPointF leftOpenS6(view->fretboard().fretSlots[0].center(), view->fretboard().stringY[5]);
    const int tonesBeforeLeftOpen = rawDevice->tones();
    REQUIRE(sendLeftPress(*view, leftOpenS6));
    REQUIRE(loaded.laidOut());
    REQUIRE(settle([&] { return rawDevice->tones() == tonesBeforeLeftOpen + 1; }));
    CHECK(rawDevice->lastToneHz() == Catch::Approx(midiToHz(42)).margin(0.05));

    // 7. Repeated measure: clicking fretboard safely leaves score and undo history unchanged.
    doc.insertMeasure(true);
    REQUIRE(loaded.laidOut());
    doc.caretToMeasure(1);
    editor.setMeasureRepeat(1);
    REQUIRE(loaded.laidOut());
    const QString undoBeforeRepeat = doc.undoName();
    const ghostnote::core::Song songBeforeRepeat = *doc.song();
    sendLeftPress(*view, leftOpenS6);
    pump(30);
    CHECK(*doc.song() == songBeforeRepeat);
    CHECK(doc.undoName() == undoBeforeRepeat);

    // 8. Keyboard track click auditions through AudioController::auditionMidi.
    doc.addTrack(QStringLiteral("piano"));
    REQUIRE(loaded.laidOut());
    doc.setCaretTrack(1);
    REQUIRE(settle([&] { return view->kind() == QStringLiteral("keyboard"); }));
    const QPointF c4Key = [&] {
        const auto it =
            std::ranges::find(view->keyboard().whiteKeys, 60, &ghostnote::app::KeyboardKey::midi);
        REQUIRE(it != view->keyboard().whiteKeys.end());
        return it->rect.center();
    }();
    const int tonesBeforeKey = rawDevice->tones();
    REQUIRE(sendLeftPress(*view, c4Key));
    REQUIRE(loaded.laidOut());
    REQUIRE(settle([&] { return rawDevice->tones() == tonesBeforeKey + 1; }));
    CHECK(rawDevice->lastToneHz() == Catch::Approx(midiToHz(60)).margin(0.05));

    // 9. Playing state: clicking does not sound an audition tone or crash.
    doc.setCaretTrack(0);
    doc.caretToMeasure(0);
    REQUIRE(settle([&] { return view->kind() == QStringLiteral("fretboard"); }));
    audio.togglePlayback();
    REQUIRE(settle([&] { return audio.playingSong(); }));
    lowerPanel->setProperty("playing", true);
    const int tonesWhilePlaying = rawDevice->tones();
    sendLeftPress(*view, leftOpenS6);
    pump(40);
    CHECK(rawDevice->tones() == tonesWhilePlaying);
    audio.stopPlayback();
    lowerPanel->setProperty("playing", false);
}
