// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel (ADR-0265): the marks of its ruler and grid, worked out from
// the sequence playback holds; its time axis, which moves the view, follows
// playback and puts the cursor on those marks; and its lanes, kept as they
// were.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "effect_chain_editor.hpp"
#include "meter_hub.hpp"
#include "notes_in_view.hpp"
#include "rig_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJSValue>
#include <QKeyEvent>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QWheelEvent>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <lower_panel.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using ghostnote::app::LowerLanes;
using ghostnote::app::PlayedTime;
using ghostnote::app::TimeAxis;
using ghostnote::app::TimeMark;
using ghostnote::app::timeMarks;
using ghostnote::app::TimeWindow;
using ghostnote::audio::Sequence;
using ghostnote::audio::SequenceOptions;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;

namespace {

// Four measures of 4/4 at quarter = 120, two seconds each; the first two
// repeated, so that they play 1 2 1 2 3 4; "Intro" at the first, "Verse" at
// the third.
Song repeatedSong() {
    Song song;
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(4);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).repeatTimes = 2;
    song.measureHeader(0).section = "Intro";
    song.measureHeader(2).section = "Verse";
    return song;
}

// The marks as text: "m1" for the start of written measure 1 (numbered "M1"),
// "b" for a beat, "|Intro" after a section's start.
std::string marks(const std::vector<TimeMark>& found, const Song& song) {
    std::string out;
    for (const TimeMark& mark : found) {
        out += out.empty() ? "" : " ";
        if (mark.beat != 0) {
            out += "b";
            continue;
        }
        out += (mark.numbered ? "M" : "m") + std::to_string(mark.measure + 1);
        if (mark.section) {
            out += "|" + song.measureHeader(mark.measure).section;
        }
    }
    return out;
}

std::vector<float> xs(const std::vector<TimeMark>& found) {
    std::vector<float> out;
    for (const TimeMark& mark : found) {
        out.push_back(mark.x);
    }
    return out;
}

} // namespace

TEST_CASE("Lower panel: the ruler marks the measures as they play, their beats and sections",
          "[app][lower]") {
    const Song song = repeatedSong();
    const Sequence sequence(song);
    REQUIRE(sequence.measures().size() == 6);

    // 20 pixels a second: a measure 40 pixels, a beat 10.
    const TimeWindow window{.start = 0.0, .pixelsPerSecond = 20.0, .width = 1000.0};
    SECTION("every measure numbered, the beats while they stand 8 pixels apart") {
        const auto found = timeMarks(PlayedTime(sequence, song, window), 8.0, 30.0);
        CHECK(marks(found, song) ==
              "M1|Intro b b b M2 b b b M1|Intro b b b M2 b b b M3|Verse b b b "
              "M4 b b b");
        CHECK(found.front().x == 0.0f);
        CHECK(found[4].x == 40.0f);
        CHECK(found[5].x == 50.0f);
    }
    SECTION("numbers every two measures, from the first, and no beats when they crowd") {
        const auto found = timeMarks(PlayedTime(sequence, song, window), 12.0, 50.0);
        CHECK(marks(found, song) == "M1|Intro m2 M1|Intro m2 M3|Verse m4");
    }
    SECTION("only what the window shows, a measure begun before it by its beats") {
        // 3 to 8 seconds: the second half of measure 2, measures 1 and 2 again.
        const TimeWindow part{.start = 3.0, .pixelsPerSecond = 20.0, .width = 100.0};
        const auto found = timeMarks(PlayedTime(sequence, song, part), 8.0, 30.0);
        CHECK(marks(found, song) == "b b M1|Intro b b b M2 b b b");
        CHECK(xs(found) == std::vector<float>{0.0f, 10.0f, 20.0f, 30.0f, 40.0f, 50.0f, 60.0f, 70.0f,
                                              80.0f, 90.0f});
    }
    SECTION("the practice speed does not stretch it: times are at the written tempo") {
        const Sequence slower(song, SequenceOptions{.speed = 0.5});
        CHECK(timeMarks(PlayedTime(slower, song, window), 8.0, 30.0) ==
              timeMarks(PlayedTime(sequence, song, window), 8.0, 30.0));
    }
    SECTION("a compound meter's beats are its pulses") {
        Song compound = repeatedSong();
        for (std::size_t measure = 0; measure < compound.measureCount(); ++measure) {
            compound.measureHeader(measure).timeSignature = TimeSignature(6, 8);
        }
        const Sequence played(compound);
        const TimeWindow first{.start = 0.0, .pixelsPerSecond = 20.0, .width = 31.0};
        // A measure of 6/8 at quarter = 120 is 1.5 seconds, two pulses.
        CHECK(marks(timeMarks(PlayedTime(played, compound, first), 8.0, 30.0), compound) ==
              "M1|Intro b M2");
    }
    SECTION("nothing before a song plays or in an empty window") {
        const Song empty;
        CHECK(timeMarks(PlayedTime(Sequence(empty), empty, window), 8.0, 30.0).empty());
        CHECK(
            timeMarks(PlayedTime(sequence, song, TimeWindow{.start = 0.0, .pixelsPerSecond = 20.0}),
                      8.0, 30.0)
                .empty());
    }
}

TEST_CASE("Lower panel: a time window turns seconds into pixels and back", "[app][lower]") {
    const TimeWindow window{.start = 2.0, .pixelsPerSecond = 50.0, .width = 400.0};
    CHECK(window.x(3.0) == 50.0);
    CHECK(window.seconds(100.0) == 4.0);
    CHECK(window.end() == 10.0);
}

namespace {

// An axis on the repeated song as `sequence` plays it, `width` pixels wide.
struct Axis {
    std::shared_ptr<const Song> song = std::make_shared<const Song>(repeatedSong());
    std::shared_ptr<const Sequence> sequence = std::make_shared<const Sequence>(*song);
    TimeAxis axis;
    std::int64_t now = 10'000; // the clock, in milliseconds

    explicit Axis(double width) {
        axis.setSequence(sequence, song);
        axis.setWidth(width);
        axis.setClock([this] { return now; });
    }
    // Where the measure played after `played` others starts, as the axis
    // marks it.
    [[nodiscard]] float measureMark(std::size_t played) const {
        std::size_t count = 0;
        for (const TimeMark& mark : axis.marks()) {
            if (mark.beat == 0 && count++ == played) {
                return mark.x;
            }
        }
        return -1.0f;
    }
};

} // namespace

TEST_CASE("Lower panel: the axis marks once what the ruler and the grid draw", "[app][lower]") {
    Axis at(1000.0);
    at.axis.setNumberRoom(30.0);
    // 60 pixels a second at first: a measure of two seconds is 120 pixels.
    CHECK(at.axis.pixelsPerSecond() == TimeAxis::kFirstPixelsPerSecond);
    CHECK(at.axis.duration() == Approx(12.0));
    const TimeWindow window{.start = 0.0, .pixelsPerSecond = 60.0, .width = 1000.0};
    CHECK(at.axis.marks() ==
          timeMarks(PlayedTime(*at.sequence, *at.song, window), TimeAxis::kBeatRoom, 30.0));
    CHECK(at.measureMark(2) == 240.0f);
    CHECK(marks(at.axis.marks(), *at.song).starts_with("M1|Intro b b b M2"));
}

TEST_CASE("Lower panel: the cursor stands on its measure's mark whatever speed plays",
          "[app][lower]") {
    Axis at(1000.0);
    // The third measure played (measure 1 again) starts 4 seconds in at the
    // written tempo, 8 seconds into a sequence played at half speed.
    const float third = at.measureMark(2);
    at.axis.setPosition(4.0);
    CHECK(at.axis.cursorX() == Approx(third));
    at.axis.setPositionSpeed(0.5);
    at.axis.setPosition(8.0);
    CHECK(at.axis.cursorX() == Approx(third));
    CHECK(at.axis.cursorShown());

    // Another speed was asked for: the panel marks the sequence made at it
    // while playback still plays, and counts, in the one before, or the
    // reverse. Either way the cursor stands on the same mark, each counting
    // at its own speed. Counted at the speed asked for (half), the cursor 4
    // seconds into the full-speed sequence would stand at 2 seconds, a
    // measure early.
    at.axis.setPositionSpeed(1.0);
    at.axis.setPosition(4.0);
    at.axis.setSequence(std::make_shared<const Sequence>(*at.song, SequenceOptions{.speed = 0.5}),
                        at.song);
    CHECK(at.measureMark(2) == third);
    CHECK(at.axis.cursorX() == Approx(third));
    CHECK(at.axis.duration() == Approx(12.0));

    at.axis.setPosition(-1.0);
    CHECK_FALSE(at.axis.cursorShown());
}

TEST_CASE("Lower panel: the axis hands the lanes its sequence with the song it was built from",
          "[app][lower]") {
    Axis at(300.0); // five seconds show
    REQUIRE_FALSE(TimeAxis().played(300.0));

    // A newer song beside, as after an edit whose sequence is still being
    // made: the lanes are handed the pair the axis holds, never the newer one.
    const std::shared_ptr<const Song> older = at.song;
    const auto half = std::make_shared<const Sequence>(*older, SequenceOptions{.speed = 0.5});
    at.axis.setSequence(half, older);
    at.axis.scrollTo(3.0);
    const std::optional<PlayedTime> played = at.axis.played(150.0);
    REQUIRE(played);
    CHECK(&played->song() == older.get());
    CHECK(&played->sequence() == half.get());
    CHECK(played->width() == 150.0);

    // Every conversion in the sequence's own seconds: 3 seconds at the
    // written tempo are 6 of the half-speed sequence.
    CHECK(played->from() == Approx(6.0));
    CHECK(played->x(6.0) == Approx(0.0));
    CHECK(played->x(8.0) == Approx(60.0));
    CHECK(played->seconds(60.0) == Approx(8.0));
    CHECK(played->pixelsPerSecond() == Approx(30.0));
    // 3 to 5.5 seconds in view: the second and third measures played (each
    // two seconds at the written tempo, from 2 and 4).
    REQUIRE(played->measuresInView().size() == 2);
    CHECK(played->firstInView() == 1);
    CHECK(played->measuresInView().front().start == Approx(4.0));

    // The cursor in the sequence's own seconds, whatever speed the sequence
    // that plays counts its position at.
    CHECK(at.axis.cursorSeconds() < 0.0);
    at.axis.setPosition(4.0); // 4 seconds into a full-speed sequence
    CHECK(at.axis.cursorSeconds() == Approx(8.0));
    at.axis.setPositionSpeed(0.5);
    at.axis.setPosition(8.0);
    CHECK(at.axis.cursorSeconds() == Approx(8.0));
}

TEST_CASE("Lower panel: the view follows playback out of view, unless a scroll by hand holds it",
          "[app][lower]") {
    Axis at(300.0); // five seconds show
    at.axis.setFollowing(true);
    at.axis.setPosition(1.0);
    CHECK_FALSE(at.axis.turningTo()); // in view: nothing moves

    // Near the right edge, the view turns to show the cursor a third in.
    at.axis.setPosition(4.9);
    REQUIRE(at.axis.turningTo());
    CHECK(*at.axis.turningTo() == Approx(4.9 - 5.0 / 3.0));

    // A scroll by hand stops the turn and holds the view a moment.
    at.axis.scrollTo(0.0);
    CHECK_FALSE(at.axis.turningTo());
    CHECK(at.axis.start() == 0.0);
    at.now += TimeAxis::kHandHoldMs - 100;
    at.axis.setPosition(6.0);
    CHECK_FALSE(at.axis.turningTo());
    at.now += 200;
    at.axis.setPosition(6.1);
    REQUIRE(at.axis.turningTo());
    CHECK(*at.axis.turningTo() == Approx(6.1 - 5.0 / 3.0));

    // Paused, or the panel hidden, it does not follow.
    at.axis.scrollTo(0.0);
    at.now += 2 * TimeAxis::kHandHoldMs;
    at.axis.setFollowing(false);
    at.axis.setPosition(9.0);
    CHECK_FALSE(at.axis.turningTo());
    CHECK(at.axis.start() == 0.0);
}

TEST_CASE("Lower panel: an edit, a new sequence or another speed leave the view where it was",
          "[app][lower]") {
    Axis at(300.0);
    at.axis.scrollTo(4.0);
    REQUIRE(at.axis.start() == 4.0);
    const double pixels = at.axis.pixelsPerSecond();

    Song edited = *at.song;
    edited.appendMeasures(2);
    const auto longer = std::make_shared<const Song>(edited);
    at.axis.setSequence(std::make_shared<const Sequence>(edited), longer);
    CHECK(at.axis.start() == 4.0);
    CHECK(at.axis.duration() == Approx(16.0));
    at.axis.setSequence(std::make_shared<const Sequence>(edited, SequenceOptions{.speed = 0.5}),
                        longer);
    CHECK(at.axis.start() == 4.0);
    CHECK(at.axis.pixelsPerSecond() == pixels);
    CHECK(at.axis.duration() == Approx(16.0));

    // Nor where a wider pane leaves it further on than a scroll could.
    at.axis.scrollTo(100.0);
    const double end = at.axis.start();
    at.axis.setWidth(600.0);
    at.axis.setSequence(std::make_shared<const Sequence>(edited), longer);
    CHECK(at.axis.start() == end);
}

TEST_CASE("Lower panel: a shorter song shown keeps the view within it", "[app][lower]") {
    Axis at(300.0); // five seconds show, of twelve
    at.axis.scrollTo(9.0);
    REQUIRE(at.axis.start() == 9.0);

    Song edited = *at.song;
    edited.removeMeasures(2, 2);
    const auto shorter = std::make_shared<const Song>(edited);
    at.axis.setSequence(std::make_shared<const Sequence>(edited), shorter);
    // Eight seconds of it: its end comes no further left than the middle.
    REQUIRE(at.axis.duration() == Approx(8.0));
    CHECK(at.axis.start() == Approx(5.5));
}

TEST_CASE("Lower panel: a shorter song shown ends a turn of the view towards past its end",
          "[app][lower]") {
    Axis at(300.0);
    at.axis.setFollowing(true);
    at.axis.setPosition(11.0);
    REQUIRE(at.axis.turningTo());

    Song edited = *at.song;
    edited.removeMeasures(2, 2);
    const auto shorter = std::make_shared<const Song>(edited);
    at.axis.setSequence(std::make_shared<const Sequence>(edited), shorter);
    CHECK_FALSE(at.axis.turningTo());
}

TEST_CASE("Lower panel: a zoom keeps the time under the pointer, and a click seeks where it points",
          "[app][lower]") {
    Axis at(600.0); // ten seconds show
    at.axis.scrollTo(1.0);
    // The time 120 pixels in, 3 seconds, stays there.
    at.axis.zoomAround(2.0, 120.0);
    CHECK(at.axis.pixelsPerSecond() == 120.0);
    CHECK(at.axis.start() + 120.0 / at.axis.pixelsPerSecond() == Approx(3.0));

    // Zoom in keeps the cursor where it stands while it shows.
    at.axis.setPosition(4.0);
    REQUIRE(at.axis.cursorShown());
    const double cursor = at.axis.cursorX();
    at.axis.zoomIn();
    CHECK(at.axis.pixelsPerSecond() == Approx(120.0 * TimeAxis::kZoomStep));
    CHECK(at.axis.cursorX() == Approx(cursor));
    for (int step = 0; step < 20; ++step) {
        at.axis.zoomIn();
    }
    CHECK(at.axis.pixelsPerSecond() == TimeAxis::kMaxPixelsPerSecond);
    CHECK_FALSE(at.axis.canZoomIn());

    // The whole song across the width; the caret's measure a third in.
    at.axis.showWholeSong();
    CHECK(at.axis.start() == 0.0);
    CHECK(at.axis.pixelsPerSecond() == Approx(50.0));
    at.axis.showMeasure(2); // first played at 8 seconds
    CHECK(at.axis.start() == Approx(8.0 - 12.0 / 3.0));
    at.axis.showWholeSong();

    // A click 120 pixels in, 2.4 seconds at the written tempo, seeks to 4.8
    // seconds of a sequence played at half speed; past the song, to its end.
    at.axis.setPositionSpeed(0.5);
    CHECK(at.axis.seekAt(120.0) == Approx(4.8));
    CHECK(at.axis.seekAt(10'000.0) == Approx(24.0));
    CHECK(at.axis.seekAt(-50.0) == 0.0);
}

TEST_CASE("Lower panel: the lanes, named, shown or hidden and resized, come back as they were",
          "[app][lower]") {
    LowerLanes lanes;
    REQUIRE(lanes.rowCount() == 6);
    // In their order, the notes and the dynamics shown at first.
    CHECK(lanes.lanes() == QStringList{QStringLiteral("notes"), QStringLiteral("dynamics"),
                                       QStringLiteral("volume"), QStringLiteral("pan"),
                                       QStringLiteral("recording"), QStringLiteral("hihat")});
    CHECK(lanes.isShown(QStringLiteral("notes")));
    CHECK(lanes.isShown(QStringLiteral("dynamics")));
    CHECK(lanes.isShown(QStringLiteral("volume")));
    CHECK_FALSE(lanes.isShown(QStringLiteral("pan")));
    CHECK_FALSE(lanes.isShown(QStringLiteral("recording")));
    CHECK_FALSE(lanes.isShown(QStringLiteral("hihat")));
    CHECK(lanes.height(QStringLiteral("recording")) == LowerLanes::kLaneHeight);
    CHECK(lanes.shownHeight() == LowerLanes::kNotesHeight + 2 * LowerLanes::kLaneHeight);
    const QString first = lanes.state();

    int changed = 0;
    QObject::connect(&lanes, &LowerLanes::changed, [&changed] { ++changed; });
    lanes.show(QStringLiteral("volume"), true);
    lanes.show(QStringLiteral("dynamics"), false);
    lanes.resize(QStringLiteral("volume"), 90);
    lanes.resize(QStringLiteral("notes"), 10);  // no shorter than a notes lane can be
    lanes.resize(QStringLiteral("pan"), 5000);  // no taller than a lane can be
    lanes.resize(QStringLiteral("tempo"), 90);  // a lane there is not
    lanes.show(QStringLiteral("volume"), true); // as it is: nothing changes
    CHECK(changed == 5);
    CHECK(lanes.height(QStringLiteral("volume")) == 90);
    CHECK(lanes.height(QStringLiteral("notes")) == LowerLanes::kSmallestNotes);
    CHECK(lanes.height(QStringLiteral("pan")) == LowerLanes::kTallest);
    CHECK(lanes.shownHeight() == LowerLanes::kSmallestNotes + 90);
    CHECK(lanes.shownLanes() == QStringList{QStringLiteral("notes"), QStringLiteral("volume")});
    CHECK(lanes.data(lanes.index(2), LowerLanes::ShownRole).toBool());
    CHECK(lanes.data(lanes.index(2), LowerLanes::SizeRole).toInt() == 90);
    CHECK(lanes.data(lanes.index(2), LowerLanes::NameRole).toString() == LowerLanes::tr("Volume"));
    CHECK(lanes.data(lanes.index(4), LowerLanes::NameRole).toString() ==
          LowerLanes::tr("Recording"));
    CHECK(lanes.data(lanes.index(0), LowerLanes::CommandSuffixRole).toString() ==
          QStringLiteral("Notes"));
    CHECK(lanes.data(lanes.index(1), LowerLanes::CommandSuffixRole).toString() ==
          QStringLiteral("Dynamics"));
    CHECK(lanes.data(lanes.index(2), LowerLanes::CommandSuffixRole).toString() ==
          QStringLiteral("Volume"));
    CHECK(lanes.data(lanes.index(3), LowerLanes::CommandSuffixRole).toString() ==
          QStringLiteral("Pan"));
    CHECK(lanes.data(lanes.index(4), LowerLanes::CommandSuffixRole).toString() ==
          QStringLiteral("Recording"));
    CHECK(lanes.data(lanes.index(0), LowerLanes::KindRole).toString() == QStringLiteral("notes"));
    CHECK(lanes.data(lanes.index(1), LowerLanes::KindRole).toString() ==
          QStringLiteral("dynamics"));
    CHECK(lanes.data(lanes.index(2), LowerLanes::KindRole).toString() == QStringLiteral("mix"));
    CHECK(lanes.data(lanes.index(3), LowerLanes::KindRole).toString() == QStringLiteral("mix"));
    CHECK(lanes.data(lanes.index(4), LowerLanes::KindRole).toString() ==
          QStringLiteral("recording"));

    // Kept as one text, read back as it was.
    LowerLanes next;
    next.setState(lanes.state());
    CHECK(next.state() == lanes.state());
    CHECK(next.isShown(QStringLiteral("volume")));
    CHECK_FALSE(next.isShown(QStringLiteral("dynamics")));
    CHECK_FALSE(next.isShown(QStringLiteral("recording")));
    CHECK(next.height(QStringLiteral("volume")) == 90);

    // Backward-compatible 4-lane state string keeps recording hidden at its default height;
    // 5-lane state string restores recording shown state and height.
    LowerLanes legacy;
    legacy.setState(QStringLiteral("notes 1 200,dynamics 1 64,volume 1 64,pan 0 64"));
    CHECK_FALSE(legacy.isShown(QStringLiteral("recording")));
    CHECK(legacy.height(QStringLiteral("recording")) == LowerLanes::kLaneHeight);
    CHECK(legacy.state() == first);

    legacy.show(QStringLiteral("recording"), true);
    legacy.resize(QStringLiteral("recording"), 80);
    CHECK(legacy.isShown(QStringLiteral("recording")));
    CHECK(legacy.height(QStringLiteral("recording")) == 80);
    CHECK(legacy.shownHeight() == LowerLanes::kNotesHeight + 2 * LowerLanes::kLaneHeight + 80);
    LowerLanes fiveLanes;
    fiveLanes.setState(legacy.state());
    CHECK(fiveLanes.isShown(QStringLiteral("recording")));
    CHECK(fiveLanes.height(QStringLiteral("recording")) == 80);
    CHECK(fiveLanes.state() == legacy.state());

    // What it cannot read leaves a lane as it first is; a lane it does not
    // know is left out, the heights kept within bounds.
    LowerLanes read;
    read.setState(QStringLiteral("pan 1 70,ghost 1 50,volume x 2,notes 0 9999"));
    CHECK(read.isShown(QStringLiteral("pan")));
    CHECK(read.height(QStringLiteral("pan")) == 70);
    CHECK(read.isShown(QStringLiteral("volume")));
    CHECK(read.height(QStringLiteral("volume")) == LowerLanes::kLaneHeight);
    CHECK_FALSE(read.isShown(QStringLiteral("notes")));
    CHECK(read.height(QStringLiteral("notes")) == LowerLanes::kTallest);
    CHECK(read.isShown(QStringLiteral("dynamics"))); // not in the text: as at first
    read.setState(QString());
    CHECK(read.state() == first);

    // Role-specific dataChanged and batched changed() on setState.
    LowerLanes signaled;
    int signaledChanged = 0;
    QList<int> lastRoles;
    QObject::connect(&signaled, &LowerLanes::changed, [&signaledChanged] { ++signaledChanged; });
    QObject::connect(&signaled, &LowerLanes::dataChanged,
                     [&lastRoles](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
                         lastRoles = roles;
                     });
    signaled.show(QStringLiteral("volume"), false);
    CHECK(lastRoles == QList<int>{LowerLanes::ShownRole});
    signaled.resize(QStringLiteral("volume"), 96);
    CHECK(lastRoles == QList<int>{LowerLanes::SizeRole});
    signaledChanged = 0;
    signaled.setState(QStringLiteral("notes 0 80,dynamics 0 40,volume 0 64,pan 1 72"));
    CHECK(signaledChanged == 1);

    // Written/Played edit mode persists in state() only when playedMode is true,
    // leaving default state() unchanged.
    LowerLanes modeLanes;
    CHECK_FALSE(modeLanes.playedMode());
    CHECK(modeLanes.state() == first);
    int modeChangedSignals = 0;
    int modeStateSignals = 0;
    QObject::connect(&modeLanes, &LowerLanes::playedModeChanged,
                     [&modeChangedSignals] { ++modeChangedSignals; });
    QObject::connect(&modeLanes, &LowerLanes::changed, [&modeStateSignals] { ++modeStateSignals; });
    modeLanes.setPlayedMode(false); // no-op
    CHECK(modeChangedSignals == 0);
    CHECK(modeStateSignals == 0);

    modeLanes.setPlayedMode(true);
    CHECK(modeLanes.playedMode());
    CHECK(modeChangedSignals == 1);
    CHECK(modeStateSignals == 1);
    CHECK(modeLanes.state() == first + QStringLiteral(";mode=played"));

    LowerLanes restoredMode;
    restoredMode.setState(modeLanes.state());
    CHECK(restoredMode.playedMode());
    CHECK(restoredMode.state() == modeLanes.state());

    restoredMode.setState(QStringLiteral("notes 1 200,dynamics 1 64;mode=written"));
    CHECK_FALSE(restoredMode.playedMode());
    CHECK(restoredMode.state() == first);

    restoredMode.setState(QStringLiteral("notes 1 200;mode=played;unknown=42"));
    CHECK(restoredMode.playedMode());
    restoredMode.setState(QStringLiteral("notes 1 200")); // omitting mode resets to Written
    CHECK_FALSE(restoredMode.playedMode());
}

TEST_CASE("Lower panel: quantize and humanize settings persist and reject malformed input",
          "[app][lower]") {
    LowerLanes lanes;
    const QString defaultState = lanes.state();
    CHECK(lanes.quantizeStrength() == Approx(1.0));
    CHECK(lanes.quantizeSwing() == Approx(0.0));
    CHECK(lanes.quantizeGridDen() == 16);
    CHECK(lanes.humanizeAmount() == Approx(0.35));

    int strengthSignals = 0;
    int swingSignals = 0;
    int gridSignals = 0;
    int humanizeSignals = 0;
    int stateSignals = 0;
    QObject::connect(&lanes, &LowerLanes::quantizeStrengthChanged,
                     [&strengthSignals] { ++strengthSignals; });
    QObject::connect(&lanes, &LowerLanes::quantizeSwingChanged,
                     [&swingSignals] { ++swingSignals; });
    QObject::connect(&lanes, &LowerLanes::quantizeGridDenChanged,
                     [&gridSignals] { ++gridSignals; });
    QObject::connect(&lanes, &LowerLanes::humanizeAmountChanged,
                     [&humanizeSignals] { ++humanizeSignals; });
    QObject::connect(&lanes, &LowerLanes::changed, [&stateSignals] { ++stateSignals; });

    // Non-finite, unchanged, and invalid grid denominators are ignored.
    lanes.setQuantizeStrength(1.0);
    lanes.setQuantizeStrength(std::numeric_limits<double>::quiet_NaN());
    lanes.setQuantizeSwing(0.0);
    lanes.setQuantizeSwing(std::numeric_limits<double>::infinity());
    lanes.setQuantizeGridDen(16);
    lanes.setQuantizeGridDen(7);
    lanes.setQuantizeGridDen(0);
    lanes.setQuantizeGridDen(-4);
    lanes.setHumanizeAmount(0.35);
    lanes.setHumanizeAmount(std::numeric_limits<double>::quiet_NaN());
    CHECK(strengthSignals == 0);
    CHECK(swingSignals == 0);
    CHECK(gridSignals == 0);
    CHECK(humanizeSignals == 0);
    CHECK(stateSignals == 0);
    CHECK(lanes.state() == defaultState);

    // Clamping and valid updates emit both specific and changed() signals.
    lanes.setQuantizeStrength(-0.5);
    CHECK(lanes.quantizeStrength() == Approx(0.0));
    lanes.setQuantizeStrength(1.5);
    CHECK(lanes.quantizeStrength() == Approx(1.0));
    lanes.setQuantizeStrength(0.75);
    CHECK(lanes.quantizeStrength() == Approx(0.75));
    CHECK(strengthSignals == 3);

    lanes.setQuantizeSwing(1.2);
    CHECK(lanes.quantizeSwing() == Approx(1.0));
    lanes.setQuantizeSwing(0.4);
    CHECK(lanes.quantizeSwing() == Approx(0.4));
    CHECK(swingSignals == 2);

    for (const int den : {4, 8, 12, 24, 32}) {
        lanes.setQuantizeGridDen(den);
        CHECK(lanes.quantizeGridDen() == den);
    }
    CHECK(gridSignals == 5);

    lanes.setHumanizeAmount(-0.2);
    CHECK(lanes.humanizeAmount() == Approx(0.0));
    lanes.setHumanizeAmount(2.0);
    CHECK(lanes.humanizeAmount() == Approx(1.0));
    lanes.setHumanizeAmount(0.6);
    CHECK(lanes.humanizeAmount() == Approx(0.6));
    CHECK(humanizeSignals == 3);
    CHECK(stateSignals == 13);

    // Non-default serialization and full round-trip.
    lanes.setPlayedMode(true);
    lanes.setQuantizeGridDen(24);
    const QString saved = lanes.state();
    CHECK(saved ==
          defaultState + QStringLiteral(";mode=played;qstrength=75;qswing=40;qgrid=24;hamount=60"));

    LowerLanes restored;
    restored.setState(saved);
    CHECK(restored.playedMode());
    CHECK(restored.quantizeStrength() == Approx(0.75));
    CHECK(restored.quantizeSwing() == Approx(0.4));
    CHECK(restored.quantizeGridDen() == 24);
    CHECK(restored.humanizeAmount() == Approx(0.6));
    CHECK(restored.state() == saved);

    // Values rounding to their defaults are omitted from state().
    restored.setPlayedMode(false);
    restored.setQuantizeStrength(0.996);
    restored.setQuantizeSwing(0.004);
    restored.setQuantizeGridDen(16);
    restored.setHumanizeAmount(0.354);
    CHECK(restored.state() == defaultState);

    // Malformed values are ignored gracefully; omitted keys reset to defaults.
    LowerLanes malformed;
    malformed.setState(
        QStringLiteral("notes 1 200;qstrength=abc;qswing=nope;qgrid=13;hamount=bad"));
    CHECK(malformed.quantizeStrength() == Approx(1.0));
    CHECK(malformed.quantizeSwing() == Approx(0.0));
    CHECK(malformed.quantizeGridDen() == 16);
    CHECK(malformed.humanizeAmount() == Approx(0.35));

    malformed.setState(QStringLiteral("notes 1 200;qstrength=250;qswing=-15;qgrid=12;hamount=180"));
    CHECK(malformed.quantizeStrength() == Approx(1.0));
    CHECK(malformed.quantizeSwing() == Approx(0.0));
    CHECK(malformed.quantizeGridDen() == 12);
    CHECK(malformed.humanizeAmount() == Approx(1.0));

    malformed.setState(QStringLiteral("notes 1 200"));
    CHECK(malformed.quantizeStrength() == Approx(1.0));
    CHECK(malformed.quantizeSwing() == Approx(0.0));
    CHECK(malformed.quantizeGridDen() == 16);
    CHECK(malformed.humanizeAmount() == Approx(0.35));
}

TEST_CASE("Lower panel: dynamic effect lanes sync, persist, and mark folded lanes with points",
          "[app][lower]") {
    using ghostnote::core::ChainPlace;
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;
    using ghostnote::core::EqParameter;
    using ghostnote::core::Fraction;
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;

    ghostnote::app::testing::SongToEdit base("new");
    Song song = *base.score.song();
    song.addTrack(
        Track("Bass", Instrument{.name = "Bass", .kind = InstrumentKind::Fretted}, {Staff{}}));

    // Folded volume with points triggers folded indicator.
    song.setMixChanges(0, {{.measure = 0,
                            .offset = Fraction{0, 1},
                            .parameter = MixParameter::Volume,
                            .value = 0.7,
                            .gradual = false}});

    Effect eq = Effect::of(EffectKind::Equalizer);
    eq.changes = {{.measure = 1,
                   .offset = Fraction{0, 1},
                   .parameter = EqParameter::of(0, EqParameter::kFrequency),
                   .value = 440.0,
                   .gradual = false}};
    song.setEffects(ChainPlace::ofTrack(0), {Effect::of(EffectKind::Utility), eq});

    LowerLanes lanes;
    CHECK_FALSE(lanes.hasHiddenWithPoints());
    CHECK(lanes.hasHiddenLanes());
    CHECK(lanes.foldedLanesWithPoints().isEmpty());

    lanes.syncWithSong(&song, 0);
    REQUIRE(lanes.rowCount() == 7);
    CHECK(lanes.isShown(QStringLiteral("volume")));
    CHECK(lanes.isShown(QStringLiteral("effect:2:band0-frequency")));
    CHECK_FALSE(lanes.hasHiddenWithPoints());
    CHECK(lanes.foldedLanesWithPoints().isEmpty());
    CHECK(lanes.data(lanes.index(6), LowerLanes::EffectIndexRole).toInt() == 1);
    CHECK(lanes.data(lanes.index(6), LowerLanes::EffectIdRole).toInt() == 2);
    CHECK(lanes.data(lanes.index(6), LowerLanes::EffectParamRole).toString() ==
          QStringLiteral("band0-frequency"));
    CHECK(lanes.data(lanes.index(6), LowerLanes::RemovableRole).toBool());
    CHECK(lanes.data(lanes.index(6), LowerLanes::HasPointsRole).toBool());

    // Folding automated lanes by hand surfaces them in foldedLanesWithPoints().
    lanes.show(QStringLiteral("volume"), false);
    lanes.show(QStringLiteral("effect:2:band0-frequency"), false);
    CHECK(lanes.hasHiddenWithPoints());
    const QVariantList folded = lanes.foldedLanesWithPoints();
    REQUIRE(folded.size() == 2);
    CHECK(folded[0].toMap().value(QStringLiteral("lane")).toString() == QStringLiteral("volume"));
    CHECK(folded[1].toMap().value(QStringLiteral("lane")).toString() ==
          QStringLiteral("effect:2:band0-frequency"));

    // Reopening volume clears its folded point entry; EQ band remains.
    lanes.show(QStringLiteral("volume"), true);
    CHECK(lanes.foldedLanesWithPoints().size() == 1);
    lanes.show(QStringLiteral("effect:2:band0-frequency"), true);
    CHECK_FALSE(lanes.hasHiddenWithPoints());

    // Toggling and resizing a track effect lane persists through state().
    lanes.toggleEffectLane(1, QStringLiteral("gain"));
    REQUIRE(lanes.rowCount() == 8);
    CHECK(lanes.isShown(QStringLiteral("effect:1:gain")));
    lanes.resize(QStringLiteral("effect:1:gain"), 96);
    CHECK(lanes.height(QStringLiteral("effect:1:gain")) == 96);
    lanes.toggleEffectLane(1, QStringLiteral("gain"));
    CHECK_FALSE(lanes.isShown(QStringLiteral("effect:1:gain")));

    const QString saved = lanes.state();
    CHECK(saved.contains(QStringLiteral("effect:1:gain 0 96")));

    // Invalid tokens are still ignored when restoring.
    LowerLanes restored;
    restored.setState(saved + QStringLiteral(",ghost 1 50,effect:0:bad 1 64,fx:-1:bad 1 64"));
    restored.syncWithSong(&song, 0);
    CHECK(restored.rowCount() == 8);
    CHECK(restored.height(QStringLiteral("effect:1:gain")) == 96);
    CHECK_FALSE(restored.isShown(QStringLiteral("effect:1:gain")));
    CHECK(restored.isShown(QStringLiteral("effect:2:band0-frequency")));
    CHECK_FALSE(restored.state().contains(QStringLiteral("ghost")));

    // Switching to track 1 hides track 0's effect lanes while keeping saved state intact.
    restored.syncWithSong(&song, 1);
    CHECK(restored.rowCount() == 6);
    CHECK_FALSE(restored.hasHiddenWithPoints());
    CHECK(restored.state().contains(QStringLiteral("effect:1:gain 0 96")));

    // Switching back to track 0 restores them; removeEffectLane clears effect:1:gain.
    restored.syncWithSong(&song, 0);
    CHECK(restored.rowCount() == 8);
    restored.removeEffectLane(QStringLiteral("effect:1:gain"));
    CHECK(restored.rowCount() == 7);
    CHECK_FALSE(restored.state().contains(QStringLiteral("effect:1:gain")));

    // syncWithDocument bridges cleanly via ScoreDocument*.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("doc_lanes.ghost"));
    ghostnote::io::saveNative(song, std::filesystem::path(path.toStdWString()));
    ghostnote::app::ScoreDocument doc;
    doc.open(QUrl::fromLocalFile(path));
    QElapsedTimer clock;
    clock.start();
    while ((doc.status() != ghostnote::app::ScoreDocument::Status::Ready || doc.busy() ||
            doc.pageCount() == 0) &&
           clock.elapsed() < 30000) {
        QCoreApplication::processEvents();
    }
    REQUIRE(doc.song() != nullptr);
    LowerLanes docLanes;
    docLanes.syncWithDocument(&doc);
    CHECK(docLanes.rowCount() == 7);
    CHECK(docLanes.isShown(QStringLiteral("volume")));
    CHECK(docLanes.isShown(QStringLiteral("effect:2:band0-frequency")));
    docLanes.show(QStringLiteral("volume"), false);
    CHECK(docLanes.hasHiddenWithPoints());
}

TEST_CASE("Lower panel: what the piano roll shows is kept with the lanes", "[app][lower]") {
    LowerLanes lanes;
    const QString first = lanes.state();
    CHECK(lanes.rollOptions().isEmpty());
    int told = 0;
    QObject::connect(&lanes, &LowerLanes::rollOptionsChanged, [&told] { ++told; });
    lanes.setRollOptions(QStringLiteral("view=strings slim=map+volume"));
    CHECK(told == 1);
    lanes.setRollOptions(QStringLiteral("view=strings slim=map+volume"));
    CHECK(told == 1);

    LowerLanes again;
    again.setState(lanes.state());
    CHECK(again.rollOptions() == QStringLiteral("view=strings slim=map+volume"));
    CHECK(again.state() == lanes.state());
    again.setState(first);
    CHECK(again.rollOptions().isEmpty());

    // What would end it in the kept text is left out.
    lanes.setRollOptions(QStringLiteral("view=str;ings,"));
    LowerLanes plain;
    plain.setState(lanes.state());
    CHECK(plain.rollOptions() == lanes.rollOptions());
    CHECK(plain.isShown(QStringLiteral("notes")));
}

TEST_CASE("Lower panel: a hidden lane asked for says so, once it shows", "[app][lower]") {
    LowerLanes lanes;
    QStringList opened;
    QObject::connect(&lanes, &LowerLanes::laneOpened,
                     [&opened](const QString& lane) { opened.append(lane); });
    lanes.show(QStringLiteral("pan"), true);
    lanes.show(QStringLiteral("pan"), true);
    lanes.show(QStringLiteral("pan"), false);
    CHECK(opened == QStringList{QStringLiteral("pan")});
}

TEST_CASE("Lower panel: instrumentOptions persists through state() and ignores invalid tokens",
          "[app][lower]") {
    LowerLanes lanes;
    const QString defaultState = lanes.state();
    CHECK(lanes.instrumentOptions().isEmpty());

    int optSignals = 0;
    int changedSignals = 0;
    QObject::connect(&lanes, &LowerLanes::instrumentOptionsChanged,
                     [&optSignals] { ++optSignals; });
    QObject::connect(&lanes, &LowerLanes::changed, [&changedSignals] { ++changedSignals; });

    // What is no "key=value" stays out and emits nothing.
    lanes.setInstrumentOptions(QStringLiteral(";labels;=none"));
    CHECK(lanes.instrumentOptions().isEmpty());
    CHECK(lanes.state() == defaultState);
    CHECK(optSignals == 0);
    CHECK(changedSignals == 0);

    lanes.setInstrumentOptions(
        QStringLiteral("next=1;others=1;labels=degrees;overlay=chord;left=1"));
    CHECK(lanes.instrumentOptions() ==
          QStringLiteral("next=1;others=1;labels=degrees;overlay=chord;left=1"));
    CHECK(optSignals == 1);
    CHECK(changedSignals == 1);
    const QString saved = lanes.state();
    CHECK(saved == defaultState +
                       QStringLiteral(";inst=next=1;others=1;labels=degrees;overlay=chord;left=1"));

    LowerLanes restored;
    restored.setState(saved);
    CHECK(restored.instrumentOptions() == lanes.instrumentOptions());
    CHECK(restored.state() == saved);

    // Omitting `;inst=` in setState resets back to empty defaults and emits signals.
    int restoredOptSignals = 0;
    QObject::connect(&restored, &LowerLanes::instrumentOptionsChanged,
                     [&restoredOptSignals] { ++restoredOptSignals; });
    restored.setState(defaultState);
    CHECK(restored.instrumentOptions().isEmpty());
    CHECK(restoredOptSignals == 1);
    CHECK(restored.state() == defaultState);
}

TEST_CASE("Lower panel: an effect's lane follows it when moved, when one before it goes, and "
          "on undo",
          "[app][lower][effects]") {
    using ghostnote::app::EffectChainEditor;
    using ghostnote::core::ChainPlace;
    using ghostnote::core::EffectKind;

    ghostnote::app::testing::SongToEdit edited("new");
    ghostnote::app::ScoreDocument& score = edited.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    REQUIRE(chain.add(QStringLiteral("compressor")));
    REQUIRE(chain.add(QStringLiteral("eq")));
    const int track = score.caretTrack();
    const auto effects = [&] {
        return score.song()->effects(ChainPlace::ofTrack(static_cast<std::size_t>(track)));
    };

    LowerLanes lanes;
    lanes.syncWithDocument(&score);
    // The compressor's threshold lane (the compressor is effect 2), shown and
    // made taller.
    lanes.toggleEffectLane(2, QStringLiteral("threshold"));
    const QString lane = QStringLiteral("effect:2:threshold");
    REQUIRE(lanes.isShown(lane));
    lanes.resize(lane, 120);
    const auto row = [&lanes, &lane] {
        for (int r = 0; r < lanes.rowCount(); ++r) {
            if (lanes.data(lanes.index(r), LowerLanes::LaneRole).toString() == lane) {
                return r;
            }
        }
        return -1;
    };
    const auto placeOf = [&] {
        const int r = row();
        return r < 0 ? -1 : lanes.data(lanes.index(r), LowerLanes::EffectIndexRole).toInt();
    };
    const auto nameOf = [&] {
        const int r = row();
        return r < 0 ? QString() : lanes.data(lanes.index(r), LowerLanes::NameRole).toString();
    };
    REQUIRE(row() >= 0);
    CHECK(placeOf() == 1);
    CHECK(nameOf().startsWith(QStringLiteral("Compressor")));

    // The utility before it removed: the lane stays on the compressor.
    chain.remove(0);
    lanes.syncWithDocument(&score);
    REQUIRE(effects()[0].kind == EffectKind::Compressor);
    CHECK(placeOf() == 0);
    CHECK(lanes.isShown(lane));
    CHECK(lanes.height(lane) == 120);
    CHECK(nameOf().startsWith(QStringLiteral("Compressor")));

    // The compressor moved after the eq: the lane goes with it, and a point
    // drawn on it lands on the compressor.
    chain.move(0, 1);
    lanes.syncWithDocument(&score);
    REQUIRE(effects()[1].kind == EffectKind::Compressor);
    CHECK(placeOf() == 1);
    score.setEffectPoint(track, 2, QStringLiteral("threshold"), 0, 0, 1, -30.0, false);
    REQUIRE(effects()[1].changes.size() == 1);
    CHECK(effects()[0].changes.empty());
    lanes.syncWithDocument(&score);
    CHECK(lanes.data(lanes.index(row()), LowerLanes::HasPointsRole).toBool());

    // Undone step by step, the lane is back on the compressor at each place.
    score.undo();
    score.undo();
    lanes.syncWithDocument(&score);
    CHECK(placeOf() == 0);
    score.undo();
    lanes.syncWithDocument(&score);
    REQUIRE(effects().size() == 3);
    CHECK(placeOf() == 1);
    CHECK(lanes.height(lane) == 120);
    CHECK(nameOf().startsWith(QStringLiteral("Compressor")));
}

TEST_CASE("Lower panel: the names of a chain's parameters are listed once while its effects stay",
          "[app][lower][effects]") {
    using ghostnote::app::EffectChainEditor;
    using ghostnote::app::ScoreDocument;

    ghostnote::app::testing::SongToEdit edited("new");
    ScoreDocument& score = edited.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("eq")));
    REQUIRE(chain.add(QStringLiteral("compressor")));
    const int track = score.caretTrack();

    LowerLanes lanes;
    lanes.syncWithDocument(&score);
    REQUIRE(lanes.effectNameBuilds() == 1);

    // Notes, caret moves and a parameter's value leave the names as they are.
    score.typeDigit(5);
    lanes.syncWithDocument(&score);
    score.moveCaret(ScoreDocument::CaretMove::NextBeat);
    lanes.syncWithDocument(&score);
    CHECK(lanes.effectNameBuilds() == 1);

    // A point drawn on one opens its lane all the same, and undo folds it.
    const QString lane = QStringLiteral("effect:2:threshold");
    CHECK_FALSE(lanes.isShown(lane));
    score.setEffectPoint(track, 2, QStringLiteral("threshold"), 0, 0, 1, -30.0, false);
    lanes.syncWithDocument(&score);
    CHECK(lanes.isShown(lane));
    score.undo();
    lanes.syncWithDocument(&score);
    CHECK_FALSE(lanes.isShown(lane));
    CHECK(lanes.effectNameBuilds() == 1);

    // Another chain has names of its own: a second compressor numbers both.
    REQUIRE(chain.add(QStringLiteral("compressor")));
    lanes.syncWithDocument(&score);
    CHECK(lanes.effectNameBuilds() == 2);
    lanes.toggleEffectLane(2, QStringLiteral("threshold"));
    CHECK(lanes.data(lanes.index(static_cast<int>(LowerLanes::kLaneCount)), LowerLanes::NameRole)
              .toString()
              .startsWith(QStringLiteral("Compressor 1")));
}

TEST_CASE("Lower panel: the effects of the lanes menu are listed as it opens, not at each edit",
          "[app][lower][effects]") {
    using ghostnote::app::EffectChainEditor;
    using ghostnote::app::ScoreDocument;

    ghostnote::app::testing::SongToEdit edited("new");
    ScoreDocument& score = edited.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("eq")));
    LowerLanes lanes;
    lanes.syncWithDocument(&score);
    ghostnote::app::MeterHub meters;

    QQmlEngine engine;
    QQuickWindow window;
    window.resize(900, 400);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "LowerPanel");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{QStringLiteral("activeTab"), QStringLiteral("piano-roll")},
         {QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("lanes"), QVariant::fromValue(&lanes)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("width"), 900},
         {QStringLiteral("height"), 300}}));
    auto* panel = qobject_cast<QQuickItem*>(made.get());
    REQUIRE(panel != nullptr);
    panel->setParentItem(window.contentItem());
    window.show();
    QCoreApplication::processEvents();

    score.typeDigit(5);
    REQUIRE(edited.laidOut());
    score.moveCaret(ScoreDocument::CaretMove::NextBeat);
    QCoreApplication::processEvents();
    CHECK(score.effectListBuilds() == 0);

    // It opens from the menu of what the piano roll shows, which is made as it
    // first opens.
    CHECK(panel->findChild<QObject*>(QStringLiteral("rollShowMenu")) == nullptr);
    auto* button = panel->findChild<QQuickItem*>(QStringLiteral("rollShowButton"));
    REQUIRE(button != nullptr);
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    auto* menu = panel->findChild<QObject*>(QStringLiteral("lowerLanesMenu"));
    auto* shows = panel->findChild<QObject*>(QStringLiteral("rollShowMenu"));
    REQUIRE((menu != nullptr && shows != nullptr));
    CHECK(score.effectListBuilds() == 0);
    REQUIRE(QMetaObject::invokeMethod(menu, "open"));
    CHECK(score.effectListBuilds() == 1);
    CHECK(menu->property("trackEffects").toList().size() == 1);
    REQUIRE(QMetaObject::invokeMethod(menu, "close"));
    REQUIRE(QMetaObject::invokeMethod(shows, "close"));

    // Opened again, it lists the chain of now.
    REQUIRE(chain.add(QStringLiteral("compressor")));
    QCoreApplication::processEvents();
    CHECK(score.effectListBuilds() == 1);
    REQUIRE(QMetaObject::invokeMethod(shows, "open"));
    REQUIRE(QMetaObject::invokeMethod(menu, "open"));
    CHECK(score.effectListBuilds() == 2);
    CHECK(menu->property("trackEffects").toList().size() == 2);
    REQUIRE(QMetaObject::invokeMethod(menu, "close"));
    REQUIRE(QMetaObject::invokeMethod(shows, "close"));
}

namespace {

/// A lower panel of its own in a window, over a new song.
struct PanelAlone {
    ghostnote::app::testing::SongToEdit edited{"new"};
    ghostnote::app::EffectChainEditor chain;
    ghostnote::app::RigEditor rig;
    LowerLanes lanes;
    ghostnote::app::MeterHub meters;
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QObject> made;
    QQuickItem* panel = nullptr;

    PanelAlone() {
        chain.setDocument(&edited.score);
        rig.setDocument(&edited.score);
        lanes.syncWithDocument(&edited.score);
        window.resize(1700, 400);
        QQmlComponent component(&engine);
        component.setData(R"(import Ghostnote.App
LowerPanel {
    property var heightsAsked: []
    property var foldsAsked: []
    onHeightChosen: height => heightsAsked.push(height)
    onFoldRequested: on => foldsAsked.push(on)
})",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        made.reset(component.createWithInitialProperties(
            {{QStringLiteral("activeTab"), QStringLiteral("piano-roll")},
             {QStringLiteral("document"), QVariant::fromValue(&edited.score)},
             {QStringLiteral("lanes"), QVariant::fromValue(&lanes)},
             {QStringLiteral("effects"), QVariant::fromValue(&chain)},
             {QStringLiteral("rig"), QVariant::fromValue(&rig)},
             {QStringLiteral("meters"), QVariant::fromValue(&meters)},
             {QStringLiteral("width"), 1200},
             {QStringLiteral("height"), 300}}));
        panel = qobject_cast<QQuickItem*>(made.get());
        REQUIRE(panel != nullptr);
        panel->setParentItem(window.contentItem());
        window.show();
        QCoreApplication::processEvents();
    }
    /// Also what a Repeater made, which findChild() does not reach.
    [[nodiscard]] QQuickItem* item(const char* name) const {
        QList<QQuickItem*> left{panel};
        while (!left.isEmpty()) {
            QQuickItem* next = left.takeFirst();
            if (next->objectName() == QLatin1String(name)) {
                return next;
            }
            left += next->childItems();
        }
        FAIL("the panel has no " << name);
        return nullptr;
    }
    [[nodiscard]] QVariantList asked(const char* list) const {
        return panel->property(list).value<QJSValue>().toVariant().toList();
    }
    /// Has the rows place what they hold, which waits for a frame otherwise. A
    /// row around another is right once the inner one has its size: twice.
    void arrange() const {
        for (int pass = 0; pass < 2; ++pass) {
            QList<QQuickItem*> left{panel};
            while (!left.isEmpty()) {
                QQuickItem* next = left.takeFirst();
                next->ensurePolished();
                left += next->childItems();
            }
        }
    }
};

/// Where `item` is on the panel, as its header lays it out.
QRectF placeOn(const QQuickItem* panel, const QQuickItem* item) {
    return item->mapRectToItem(panel, QRectF(0, 0, item->width(), item->height()));
}

} // namespace

TEST_CASE("Lower panel: at any width the header shows its tabs, its tools and its buttons whole",
          "[app][lower]") {
    const PanelAlone alone;
    const QQuickItem* head = alone.item("lowerHead");
    const QQuickItem* tabs = alone.item("lowerTabs");
    const QQuickItem* tools = alone.item("lowerTools");
    const QQuickItem* buttons = alone.item("lowerPanelButtons");
    REQUIRE((head != nullptr && tabs != nullptr && tools != nullptr && buttons != nullptr));
    for (const char* tab : {"tracks", "piano-roll", "instrument", "rig", "effects"}) {
        alone.panel->setProperty("activeTab", QString::fromLatin1(tab));
        for (const char* look : {"folder", "pill", "line"}) {
            alone.panel->setProperty("tabLook", QString::fromLatin1(look));
            for (int width = 320; width <= 1640; width += 60) {
                alone.panel->setWidth(width);
                QCoreApplication::processEvents();
                alone.arrange();
                INFO(tab << ", " << look << ", " << width << " px, level "
                         << head->property("level").toInt());
                const QRectF strip = placeOn(alone.panel, tabs);
                const QRectF tool = placeOn(alone.panel, tools);
                const QRectF own = placeOn(alone.panel, buttons);
                CHECK(strip.right() <= own.left());
                CHECK(own.right() <= width);
                CHECK(tool.left() >= 0.0);
                CHECK(tool.right() <= width);
                CHECK(tool.bottom() <= head->height());
                // In one row, the tabs, the track and the tools do not overlap.
                if (head->property("level").toInt() < 5) {
                    CHECK(strip.right() <= tool.left());
                    CHECK(tool.right() <= own.left());
                }
            }
        }
    }
    // With room, everything has its name; without the system's fonts, as here,
    // the words are wide.
    alone.panel->setWidth(3000);
    CHECK(head->property("level").toInt() == 0);
}

TEST_CASE("Lower panel: the instrument's tab is as wide for every instrument", "[app][lower]") {
    PanelAlone alone;
    auto& score = alone.edited.score;
    for (const char* preset : {"voice", "drum-kit", "piano", "trumpet"}) {
        score.addTrack(QString::fromLatin1(preset));
        REQUIRE(alone.edited.laidOut());
    }
    const QQuickItem* tab = alone.item("lowerTabInstrument");
    REQUIRE(tab != nullptr);
    QStringList names;
    std::set<double> widths;
    for (int track = 0; track < 5; ++track) {
        score.focusTrack(track);
        QCoreApplication::processEvents();
        names.append(tab->property("text").toString());
        widths.insert(tab->property("wide").toDouble());
    }
    INFO(names.join(QLatin1Char(' ')).toStdString());
    names.removeDuplicates();
    CHECK(names.size() == 5);
    CHECK(widths.size() == 1);
}

TEST_CASE("Lower panel: what is as wide as its names is measured again in another size",
          "[app][lower]") {
    PanelAlone alone;
    auto* theme = alone.engine.singletonInstance<QObject*>("Ghostnote.App", "Theme");
    REQUIRE(theme != nullptr);
    theme->setProperty("interfaceScale", 150);
    QCoreApplication::processEvents();
    QQuickItem* chip = alone.item("lowerTrack");
    while (chip != nullptr && !chip->property("nameRoom").isValid()) {
        chip = chip->parentItem();
    }
    REQUIRE(chip != nullptr);
    const std::pair<QQuickItem*, const char*> measured[] = {
        {alone.item("lowerTabInstrument"), "texts"}, {chip, "names"}};
    for (const auto& [item, names] : measured) {
        INFO(names);
        const double wide = item->property("wide").toDouble();
        // The same names with an empty one, to have it work its width out again.
        QVariantList again = item->property(names).value<QJSValue>().toVariant().toList();
        again.append(QString());
        item->setProperty(names, again);
        CHECK(item->property("wide").toDouble() == wide);
    }
}

TEST_CASE("Lower panel: the instrument's keys are let go with the song they edit", "[app][lower]") {
    ghostnote::app::testing::SongToEdit other{"new"};
    const PanelAlone alone;
    alone.panel->setProperty("activeTab", QStringLiteral("instrument"));
    auto* pane = alone.panel->property("instrumentPane").value<QQuickItem*>();
    REQUIRE(pane != nullptr);
    pane->setProperty("editing", true);
    alone.panel->setProperty("document", QVariant::fromValue(&other.score));
    CHECK_FALSE(pane->property("editing").toBool());
}

TEST_CASE("Lower panel: over the ruler the wheel scrolls the time whichever way it turns",
          "[app][lower]") {
    PanelAlone alone;
    auto* axis = alone.made->findChild<TimeAxis*>(QStringLiteral("lowerAxis"));
    REQUIRE(axis != nullptr);
    axis->zoomAround(4.0, 0.0); // room to scroll
    alone.arrange();
    const QQuickItem* ruler = alone.item("lowerRuler");
    REQUIRE(ruler->height() > 0);
    const QPointF at = ruler->mapToScene(QPointF(ruler->width() / 2.0, ruler->height() / 2.0));
    const auto scrolled = [&](QPoint turn, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        axis->scrollBy(-axis->duration());
        QWheelEvent wheel(at, at, QPoint(), turn, Qt::NoButton, keys, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&alone.window, &wheel);
        return axis->start();
    };
    const double notch = scrolled({0, -120});
    CHECK(notch > 0.0);
    CHECK(scrolled({-120, 0}) == notch);
    CHECK(scrolled({0, -120}, Qt::ShiftModifier) == notch);
    // A touchpad's swipe is seldom straight.
    CHECK(scrolled({-8, -120}) == notch);
}

TEST_CASE("Lower panel: a hand folds it to its tabs and brings it back", "[app][lower]") {
    const PanelAlone alone;
    const auto heights = [&] {
        return alone.asked("heightsAsked");
    };
    const auto folds = [&] {
        return alone.asked("foldsAsked");
    };
    const auto pull = [&](double wanted) {
        return QMetaObject::invokeMethod(alone.panel, "pull", Q_ARG(double, wanted),
                                         Q_ARG(double, 300.0));
    };
    // Up and down it follows the hand.
    REQUIRE(pull(420.0));
    REQUIRE(heights().size() == 1);
    CHECK(heights()[0].toInt() == 420);
    CHECK(folds().isEmpty());
    // Too low for anything to show, it folds and keeps the height it had.
    REQUIRE(pull(60.0));
    REQUIRE(folds().size() == 1);
    CHECK(folds()[0].toBool());
    REQUIRE(heights().size() == 2);
    CHECK(heights()[1].toInt() == 300);

    // Folded, only its tabs show, and the open one unfolds it.
    alone.panel->setProperty("folded", true);
    alone.panel->setHeight(alone.item("lowerTabs")->height());
    QCoreApplication::processEvents();
    CHECK_FALSE(alone.item("lowerTools")->isVisible());
    CHECK(alone.item("lowerTabPianoRoll")->isVisible());
    REQUIRE(QMetaObject::invokeMethod(alone.item("lowerTabPianoRoll"), "clicked"));
    REQUIRE(folds().size() == 2);
    CHECK_FALSE(folds()[1].toBool());

    // Without buttons for it, the edge and the open tab still do.
    alone.panel->setProperty("foldLook", QStringLiteral("none"));
    CHECK_FALSE(alone.item("lowerFold")->isVisible());
    CHECK(alone.item("lowerPanelMenuButton")->isVisible());
}

TEST_CASE("Lower panel: a lane folded for want of room opens at the first click", "[app][lower]") {
    PanelAlone alone;
    alone.panel->setProperty("activeTab", QStringLiteral("piano-roll"));
    // Asked for one after the other: neither is folded by hand.
    for (const auto& lane : {QStringLiteral("volume"), QStringLiteral("pan")}) {
        alone.lanes.show(lane, false);
        alone.lanes.show(lane, true);
    }
    QCoreApplication::processEvents();
    auto* const volume = alone.item("lowerFoldLane_volume");
    // As tall as gives room to one, which pan, touched last, has.
    const auto* const pan = alone.item("lowerFoldLane_pan");
    for (int height = 200; pan->property("folded").toBool() && height < 800; height += 10) {
        alone.panel->setHeight(height);
        QCoreApplication::processEvents();
    }
    REQUIRE_FALSE(pan->property("folded").toBool());
    REQUIRE(volume->property("folded").toBool());
    CHECK_FALSE(alone.lanes.rollOptions().contains(QStringLiteral("volume")));

    REQUIRE(QMetaObject::invokeMethod(volume, "clicked"));
    QCoreApplication::processEvents();
    CHECK_FALSE(volume->property("folded").toBool());
    CHECK_FALSE(alone.lanes.rollOptions().contains(QStringLiteral("volume")));
    // The next one folds it by hand.
    REQUIRE(QMetaObject::invokeMethod(volume, "clicked"));
    QCoreApplication::processEvents();
    CHECK(volume->property("folded").toBool());
    CHECK(alone.lanes.rollOptions().contains(QStringLiteral("volume")));
}

TEST_CASE("Lower panel: a row of drawn choices is one control, which the arrows go through",
          "[app][lower]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(import QtQuick
import QtQuick.Controls
import Ghostnote.App
ApplicationWindow {
    property int choice: -1
    readonly property string said: row.Accessible.name
    width: 600
    height: 400
    visible: true
    AppMenu {
        objectName: "menu"
        MenuTiles {
            id: row
            objectName: "row"
            title: "Height"
            tiles: [{ name: "Low" }, { name: "Half" }, { name: "Full" }]
            current: 1
            onPicked: index => choice = index
        }
    }
})",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> window(component.create());
    REQUIRE(window != nullptr);
    auto* menu = window->findChild<QObject*>(QStringLiteral("menu"));
    auto* row = window->findChild<QQuickItem*>(QStringLiteral("row"));
    REQUIRE((menu != nullptr && row != nullptr));
    REQUIRE(QMetaObject::invokeMethod(menu, "open"));
    QCoreApplication::processEvents();
    const auto press = [&](int key) {
        QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(row, &down);
        return window->property("said").toString().toStdString();
    };

    menu->setProperty("currentIndex", 0);
    CHECK(window->property("said").toString() == QStringLiteral("Height: Half"));
    CHECK(press(Qt::Key_Right) == "Height: Full");
    CHECK(press(Qt::Key_Right) == "Height: Full");
    CHECK(press(Qt::Key_Left) == "Height: Half");
    CHECK(press(Qt::Key_Left) == "Height: Low");
    REQUIRE(QMetaObject::invokeMethod(row, "triggered"));
    CHECK(window->property("choice").toInt() == 0);
    // Left without choosing, it goes back to the one it has.
    menu->setProperty("currentIndex", -1);
    CHECK(window->property("said").toString() == QStringLiteral("Height: Half"));
}

TEST_CASE("Lower panel: folded it keeps what its tab shows, so unfolding makes nothing",
          "[app][lower]") {
    const PanelAlone alone;
    const auto items = [](const QQuickItem* top) {
        qsizetype count = 0;
        QList<QQuickItem*> left = top->childItems();
        while (!left.isEmpty()) {
            left += left.takeFirst()->childItems();
            ++count;
        }
        return count;
    };
    for (const char* tab : {"tracks", "effects"}) {
        INFO(tab);
        alone.panel->setProperty("activeTab", QString::fromLatin1(tab));
        QCoreApplication::processEvents();
        const bool tracks = qstrcmp(tab, "tracks") == 0;
        const QQuickItem* pane = alone.item(tracks ? "tracksPaneLoader" : "effectsPaneLoader");
        const auto made = items(pane);
        REQUIRE(made > 50);
        alone.panel->setProperty("folded", true);
        alone.panel->setHeight(alone.item("lowerTabs")->height());
        QCoreApplication::processEvents();
        CHECK_FALSE(pane->isVisible());
        CHECK(items(pane) == made);
        alone.panel->setProperty("folded", false);
        alone.panel->setHeight(300);
        QCoreApplication::processEvents();
        CHECK(pane->isVisible());

        // For another song, folded it lets go of the rows of the tracks until it
        // unfolds; the console stays, and follows the song as it shows.
        alone.panel->setProperty("folded", true);
        alone.panel->setHeight(alone.item("lowerTabs")->height());
        REQUIRE(QMetaObject::invokeMethod(alone.panel, "letHiddenGo"));
        CHECK(pane->property("active").toBool() == !tracks);
        alone.panel->setProperty("folded", false);
        CHECK(pane->property("active").toBool());
        alone.panel->setHeight(300);
        QCoreApplication::processEvents();
        CHECK(items(pane) > 50);
    }
}

TEST_CASE("Lower panel: a tab out of sight follows the panel's edge once it rests",
          "[app][lower]") {
    const PanelAlone alone;
    for (const char* tab : {"effects", "tracks"}) {
        alone.panel->setProperty("activeTab", QString::fromLatin1(tab));
        QCoreApplication::processEvents();
    }
    const QQuickItem* shown = alone.item("tracksPaneLoader");
    const QQuickItem* hidden = alone.item("effectsPaneLoader");
    REQUIRE(hidden->property("active").toBool());
    // The header has settled for the tab.
    REQUIRE(ghostnote::app::testing::settle([&] { return hidden->size() == shown->size(); }));
    const QSizeF before = hidden->size();
    for (const double height : {290.0, 280.0, 270.0}) {
        QElapsedTimer step;
        step.start();
        alone.panel->setHeight(height);
        alone.panel->setWidth(900 + height);
        QCoreApplication::processEvents();
        CHECK(shown->width() == 900 + height);
        CHECK(shown->height() < before.height());
        if (step.elapsed() < 200) { // else a slow machine has given the edge its rest
            CHECK(hidden->size() == before);
        }
    }
    REQUIRE(ghostnote::app::testing::settle([&] { return hidden->size() == shown->size(); }));

    // Shown before that, it has the size at once, and the one that hides keeps
    // the size it had, not the one of the edge's last rest.
    const double rested = shown->height();
    alone.panel->setHeight(250);
    alone.panel->setProperty("activeTab", QStringLiteral("effects"));
    CHECK(hidden->height() == alone.panel->property("paneHeight").toDouble());
    CHECK(hidden->width() == alone.panel->width());
    CHECK(shown->height() < rested);
    REQUIRE(ghostnote::app::testing::settle([&] { return hidden->size() == shown->size(); }));
    alone.panel->setHeight(230);
    const QSizeF open = hidden->size();
    alone.panel->setProperty("folded", true);
    alone.panel->setHeight(alone.item("lowerTabs")->height());
    CHECK_FALSE(hidden->isVisible());
    CHECK(hidden->size() == open);
}

TEST_CASE("Lower panel: lanes saved by an effect's place read as its identifier",
          "[app][lower][effects]") {
    // Before ADR-0415 a lane named its effect by place, from 0; a song saved
    // then numbers its effects by place, from 1.
    LowerLanes lanes;
    lanes.setState(QStringLiteral("notes 1 200,fx:0:gain 1 96,fx:2:threshold 0 64"));
    const QString state = lanes.state();
    CHECK(state.contains(QStringLiteral("effect:1:gain 1 96")));
    CHECK(state.contains(QStringLiteral("effect:3:threshold 0 64")));
    CHECK_FALSE(state.contains(QStringLiteral("fx:")));
}

TEST_CASE("Lower panel: lanes auto-reveal when a track has content and keep manual overrides",
          "[app][lower]") {
    using ghostnote::core::ChainPlace;
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;
    using ghostnote::core::EqParameter;
    using ghostnote::core::Fraction;
    using ghostnote::core::MixParameter;
    using ghostnote::core::RecordingAttachment;

    ghostnote::app::testing::SongToEdit base("new");
    Song song = *base.score.song();
    song.addTrack(
        Track("Bass", Instrument{.name = "Bass", .kind = InstrumentKind::Fretted}, {Staff{}}));

    // Track 0 has volume + pan automation and an automated EQ band; track 1 is empty.
    song.setMixChanges(0, {{.measure = 0,
                            .offset = Fraction{0, 1},
                            .parameter = MixParameter::Volume,
                            .value = 0.75,
                            .gradual = false},
                           {.measure = 0,
                            .offset = Fraction{1, 2},
                            .parameter = MixParameter::Pan,
                            .value = -0.25,
                            .gradual = true}});
    Effect eq = Effect::of(EffectKind::Equalizer);
    eq.changes = {{.measure = 0,
                   .offset = Fraction{0, 1},
                   .parameter = EqParameter::of(0, EqParameter::kGain),
                   .value = 3.0,
                   .gradual = false}};
    song.setEffects(ChainPlace::ofTrack(0), {eq});
    song.setRecording(RecordingAttachment{.path = "take.wav"});

    // 1. Untouched lanes auto-reveal on track 0 and auto-hide when switching to track 1.
    LowerLanes autoLanes;
    const QString cleanDefault = autoLanes.state();
    autoLanes.syncWithSong(&song, 0);
    CHECK(autoLanes.isShown(QStringLiteral("notes")));
    CHECK(autoLanes.isShown(QStringLiteral("dynamics")));
    CHECK(autoLanes.isShown(QStringLiteral("volume")));
    CHECK(autoLanes.isShown(QStringLiteral("pan")));
    CHECK(autoLanes.isShown(QStringLiteral("recording")));
    CHECK(autoLanes.isShown(QStringLiteral("effect:1:band0-gain")));
    // Transient auto-reveal does not pollute persisted state.
    CHECK(autoLanes.state() == cleanDefault);

    // Resizing an auto-revealed lane preserves its height without pinning visibility.
    autoLanes.resize(QStringLiteral("volume"), 92);
    autoLanes.resize(QStringLiteral("effect:1:band0-gain"), 88);
    autoLanes.syncWithSong(&song, 1);
    CHECK(autoLanes.isShown(QStringLiteral("volume")));
    CHECK_FALSE(autoLanes.isShown(QStringLiteral("pan")));
    CHECK(autoLanes.isShown(QStringLiteral("recording"))); // song-wide attachment
    CHECK(autoLanes.rowCount() == 6);

    LowerLanes restoredHeight;
    restoredHeight.setState(autoLanes.state());
    CHECK(restoredHeight.isShown(QStringLiteral("volume")));
    restoredHeight.syncWithSong(&song, 0);
    CHECK(restoredHeight.isShown(QStringLiteral("volume")));
    CHECK(restoredHeight.height(QStringLiteral("volume")) == 92);
    CHECK(restoredHeight.isShown(QStringLiteral("effect:1:band0-gain")));
    CHECK(restoredHeight.height(QStringLiteral("effect:1:band0-gain")) == 88);
    restoredHeight.syncWithSong(&song, 1);
    CHECK(restoredHeight.isShown(QStringLiteral("volume")));
    CHECK(restoredHeight.rowCount() == 6);

    // Clearing the recording hides an untouched recording lane; attaching reveals it again.
    song.setRecording(std::nullopt);
    autoLanes.syncWithSong(&song, 1);
    CHECK_FALSE(autoLanes.isShown(QStringLiteral("recording")));
    song.setRecording(RecordingAttachment{.path = "take.wav"});
    autoLanes.syncWithSong(&song, 1);
    CHECK(autoLanes.isShown(QStringLiteral("recording")));

    // 2. Manually hidden lanes stay hidden across syncs, track switches, and state round-trips.
    LowerLanes hiddenByUser;
    hiddenByUser.show(QStringLiteral("volume"), false);
    hiddenByUser.show(QStringLiteral("dynamics"), false);
    hiddenByUser.show(QStringLiteral("recording"), false);
    hiddenByUser.syncWithSong(&song, 0);
    CHECK_FALSE(hiddenByUser.isShown(QStringLiteral("volume")));
    CHECK_FALSE(hiddenByUser.isShown(QStringLiteral("dynamics")));
    CHECK_FALSE(hiddenByUser.isShown(QStringLiteral("recording")));
    CHECK(hiddenByUser.isShown(QStringLiteral("pan")));
    CHECK(hiddenByUser.isShown(QStringLiteral("effect:1:band0-gain")));

    // Hide the effect lane by hand via toggleEffectLane and verify repeated syncs keep it hidden.
    hiddenByUser.toggleEffectLane(1, QStringLiteral("band0-gain"));
    CHECK_FALSE(hiddenByUser.isShown(QStringLiteral("effect:1:band0-gain")));
    hiddenByUser.syncWithSong(&song, 0);
    hiddenByUser.syncWithSong(&song, 1);
    hiddenByUser.syncWithSong(&song, 0);
    CHECK_FALSE(hiddenByUser.isShown(QStringLiteral("volume")));
    CHECK_FALSE(hiddenByUser.isShown(QStringLiteral("dynamics")));
    CHECK_FALSE(hiddenByUser.isShown(QStringLiteral("recording")));
    CHECK_FALSE(hiddenByUser.isShown(QStringLiteral("effect:1:band0-gain")));
    CHECK(hiddenByUser.hasHiddenWithPoints());

    LowerLanes restoredHidden;
    restoredHidden.setState(hiddenByUser.state());
    restoredHidden.syncWithSong(&song, 0);
    CHECK_FALSE(restoredHidden.isShown(QStringLiteral("volume")));
    CHECK_FALSE(restoredHidden.isShown(QStringLiteral("dynamics")));
    CHECK_FALSE(restoredHidden.isShown(QStringLiteral("recording")));
    CHECK_FALSE(restoredHidden.isShown(QStringLiteral("effect:1:band0-gain")));
    CHECK(restoredHidden.isShown(QStringLiteral("pan")));

    // 3. Manually shown empty lanes stay shown across syncWithSong and state round-trips.
    LowerLanes shownByUser;
    shownByUser.show(QStringLiteral("pan"), true);
    shownByUser.show(QStringLiteral("recording"), true);
    song.setRecording(std::nullopt);
    shownByUser.syncWithSong(&song, 1);
    CHECK(shownByUser.isShown(QStringLiteral("pan")));
    CHECK(shownByUser.isShown(QStringLiteral("recording")));
    CHECK(shownByUser.isShown(QStringLiteral("volume")));

    LowerLanes restoredShown;
    restoredShown.setState(shownByUser.state());
    restoredShown.syncWithSong(&song, 1);
    CHECK(restoredShown.isShown(QStringLiteral("pan")));
    CHECK(restoredShown.isShown(QStringLiteral("recording")));
    CHECK(restoredShown.isShown(QStringLiteral("volume")));

    // 4. Legacy saved states without ;manual= keep explicit deviations and allow auto-reveal on
    //    untouched defaults, regardless of whether syncWithSong runs before or after setState.
    LowerLanes legacyAfterSync;
    legacyAfterSync.syncWithSong(&song, 0);
    legacyAfterSync.setState(
        QStringLiteral("notes 1 200,dynamics 0 64,volume 0 64,pan 0 64,recording 0 64"));
    CHECK_FALSE(legacyAfterSync.isShown(QStringLiteral("dynamics")));
    CHECK_FALSE(legacyAfterSync.isShown(QStringLiteral("volume")));
    CHECK(legacyAfterSync.isShown(QStringLiteral("pan")));
}

TEST_CASE("Lower panel: the lane of the hi-hat's opening shows itself on a track that tells it",
          "[app][lower]") {
    using ghostnote::core::Track;
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track::fromPreset(*ghostnote::core::findInstrumentPreset("drum-kit")));
    song.addTrack(Track::fromPreset(*ghostnote::core::findInstrumentPreset("electric-guitar")));
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats = {{.duration = ghostnote::core::Duration(ghostnote::core::NoteValue::Whole),
              .notes = {ghostnote::core::drumNote(42)}}};
    const QString lane = QStringLiteral("hihat");
    LowerLanes lanes;
    lanes.syncWithSong(&song, 0);
    CHECK_FALSE(lanes.isShown(lane));
    ghostnote::core::setHatPedal(beats[0].notes[0], {60});
    lanes.syncWithSong(&song, 0);
    CHECK(lanes.isShown(lane));
    CHECK(lanes.data(lanes.index(5), LowerLanes::HasPointsRole).toBool());
    lanes.syncWithSong(&song, 1);
    CHECK_FALSE(lanes.isShown(lane));
}
