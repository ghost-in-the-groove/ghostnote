// SPDX-License-Identifier: AGPL-3.0-or-later
// What the piano roll writes over the notes of a guitar (ADR-0487): sections,
// chords, the hand, the technique and the pick, as the song is played.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "lower_panel.hpp"
#include "roll_guide.hpp"
#include "roll_guide_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QMouseEvent>
#include <QObject>
#include <QPointF>
#include <QSizeF>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::RollGuide;
using ghostnote::app::rollGuide;
using ghostnote::app::rollNotesBetween;
using ghostnote::app::TechniqueRun;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::ChordSymbol;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::NoteValue;
using ghostnote::core::PickStroke;
using ghostnote::core::SharedOptional;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Strum;
using ghostnote::core::Track;
using ghostnote::core::Tuning;

/// A quarter with a note at each (string, fret).
Beat quarter(const Staff& staff, std::vector<std::pair<int, int>> places) {
    Beat beat{.duration = Duration(NoteValue::Quarter)};
    for (const auto& [string, fret] : places) {
        beat.notes.push_back(staff.frettedNote(string, fret));
    }
    return beat;
}

/// Two measures of 4/4 at 120: half a second a quarter.
Song guitarSong() {
    Song song;
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                        {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
    song.appendMeasures(2);
    const Staff staff = song.track(0).staff(0);
    song.track(0).staff(0).measure(0).voices[0].beats = {
        quarter(staff, {{6, 0}}), quarter(staff, {{5, 7}}), quarter(staff, {{4, 5}, {3, 7}}),
        quarter(staff, {{1, 0}})};
    song.track(0).staff(0).measure(1).voices[0].beats = {
        quarter(staff, {{1, 15}}), quarter(staff, {{2, 13}}), quarter(staff, {{2, 12}, {5, 19}}),
        Beat{.duration = Duration(NoteValue::Quarter)}};
    return song;
}

} // namespace

TEST_CASE("Roll guide: the hand stays while five frets are enough, open strings aside",
          "[app][lower]") {
    const Song song = guitarSong();
    const RollGuide guide = rollGuide(Sequence(song), song, 0, 0);

    REQUIRE(guide.hand.size() == 3);
    CHECK(guide.hand[0].low == 5);
    CHECK(guide.hand[0].high == 7);
    CHECK(guide.hand[0].jump == 0);
    CHECK_FALSE(guide.hand[0].wide);
    CHECK(guide.hand[0].start == Approx(0.0));
    CHECK(guide.hand[0].end == Approx(2.0));
    CHECK(guide.hand[1].low == 13);
    CHECK(guide.hand[1].high == 15);
    CHECK(guide.hand[1].jump == 8);
    CHECK(guide.hand[2].low == 12);
    CHECK(guide.hand[2].high == 19);
    CHECK(guide.hand[2].wide);
    CHECK(guide.hand[2].end == Approx(3.5)); // the rest is not the hand's

    // Tapped, the far fret is the other hand's.
    Song tapped = song;
    tapped.track(0).staff(0).measure(1).voices[0].beats[2].effects.bassTechnique =
        ghostnote::core::BassTechnique::Tap;
    CHECK_FALSE(rollGuide(Sequence(tapped), tapped, 0, 0).hand[2].wide);
}

TEST_CASE("Roll guide: palm mute and let ring run together while they are written",
          "[app][lower]") {
    Song song = guitarSong();
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats[0].notes[0].effects.palmMute = true;
    beats[1].notes[0].effects.palmMute = true;
    beats[2].notes[1].effects.letRing = true;
    beats[3].notes[0].effects.palmMute = true;
    const Sequence sequence(song);
    const RollGuide guide = rollGuide(sequence, song, 0, 0);

    REQUIRE(guide.runs.size() == 3);
    CHECK(guide.runs[0] ==
          TechniqueRun{.kind = TechniqueRun::Kind::PalmMute, .start = 0.0, .end = 1.0});
    CHECK(guide.runs[1] ==
          TechniqueRun{.kind = TechniqueRun::Kind::LetRing, .start = 1.0, .end = 1.5});
    CHECK(guide.runs[2].start == Approx(1.5));

    const auto muted = TechniqueRun::Kind::PalmMute;
    CHECK(rollNotesBetween(sequence, song, 0, 0, 0.0, 1.0, &muted).size() == 2);
    CHECK(rollNotesBetween(sequence, song, 0, 0, 0.0, 2.0).size() == 5);
}

TEST_CASE("Roll guide: strokes, chords and sections each time they are played", "[app][lower]") {
    Song song = guitarSong();
    song.measureHeader(0).section = "Verse";
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    song.measureHeader(1).section = "Solo";
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats[0].chord = SharedOptional(ChordSymbol{.name = "Em"});
    beats[1].effects.pickStroke = PickStroke::Up;
    beats[2].effects.strum = Strum::Down;
    beats[2].effects.strumTiming.ticks = 60;
    const RollGuide guide = rollGuide(Sequence(song), song, 0, 0);

    REQUIRE(guide.parts.size() == 3);
    CHECK(guide.parts[0].name == "Verse");
    CHECK(guide.parts[1].name == "Verse");
    CHECK(guide.parts[1].pass == 2);
    CHECK(guide.parts[1].of == 2);
    CHECK(guide.parts[1].start == Approx(2.0));
    CHECK(guide.parts[2].name == "Solo");
    CHECK(guide.parts[2].of == 1);

    REQUIRE(guide.chords.size() == 2);
    CHECK(guide.chords[1].name == "Em");
    CHECK(guide.chords[1].at == Approx(2.0));

    REQUIRE(guide.strokes.size() == 4);
    CHECK_FALSE(guide.strokes[0].down);
    CHECK_FALSE(guide.strokes[0].strum);
    CHECK(guide.strokes[1].down);
    CHECK(guide.strokes[1].strum);
    CHECK(guide.strokes[1].ticks == 60);
    CHECK(guide.strokes[1].note.beat == 2);
}

TEST_CASE("Roll guide: a staff without strings has no hand, and borrows the song's chords",
          "[app][lower]") {
    Song song = guitarSong();
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.track(0).staff(0).measure(0).voices[0].beats[0].chord =
        SharedOptional(ChordSymbol{.name = "Am"});
    const RollGuide guide = rollGuide(Sequence(song), song, 1, 0);

    CHECK(guide.hand.empty());
    CHECK(guide.runs.empty());
    CHECK(guide.parts.empty());
    REQUIRE(guide.chords.size() == 1);
    CHECK(guide.chords[0].name == "Am");
}

TEST_CASE("Roll guide: with the whole song in view its measures' numbers leave each other room",
          "[app][lower]") {
    Song song = guitarSong();
    song.appendMeasures(398);
    const auto shared = std::make_shared<const Song>(std::move(song));
    ghostnote::app::TimeAxis axis;
    axis.setWidth(960.0);
    ghostnote::app::RollGuideView guide;
    guide.setAxis(&axis);
    axis.setSequence(std::make_shared<const Sequence>(*shared), shared);
    while (axis.pixelsPerSecond() > ghostnote::app::TimeAxis::kMinPixelsPerSecond) {
        axis.zoomOut();
    }
    double last = -100.0;
    int numbers = 0;
    for (const ghostnote::app::TimeMark& mark : axis.marks()) {
        if (mark.numbered) {
            CHECK(static_cast<double>(mark.x) - last > 18.0); // three digits of 12 px
            last = static_cast<double>(mark.x);
            ++numbers;
        }
    }
    CHECK(numbers > 5);
}

TEST_CASE("Roll guide: a loop being drawn ends when another song is shown", "[app][lower]") {
    ghostnote::app::testing::SongToEdit loaded("new");
    ghostnote::app::testing::SongToEdit other("new");
    ghostnote::app::TimeAxis axis;
    axis.setSequence(loaded.score.sequence(), loaded.score.sequenceSong());
    axis.setWidth(600.0);
    axis.showWholeSong();
    ghostnote::app::RollGuideView view;
    view.setProperty("showSections", false);
    view.setSize(QSizeF(600.0, 80.0));
    view.setAxis(&axis);
    view.setDocument(&loaded.score);
    int loops = 0;
    QObject::connect(&view, &ghostnote::app::RollGuideView::loopRequested, [&loops] { ++loops; });
    const auto mouse = [&view](QEvent::Type type, double x) {
        const QPointF at(x, 10.0);
        const bool moved = type == QEvent::MouseMove;
        QMouseEvent event(type, at, at, moved ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(&view, &event);
    };
    const auto draw = [&](bool changing) {
        mouse(QEvent::MouseButtonPress, 100.0);
        mouse(QEvent::MouseMove, 400.0);
        if (changing) {
            view.setDocument(&other.score);
        }
        mouse(QEvent::MouseButtonRelease, 400.0);
        return loops;
    };
    REQUIRE(draw(false) == 1);
    CHECK(draw(true) == 1);
}
