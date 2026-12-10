// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's volume and pan changing during the song as the app shows and
// edits them (ADR-0193): the value at the caret's beat, a change set there,
// made gradual and taken away as one undo step each that plays at once and
// lays nothing out, the change a beat holds wherever it stands, the song
// panel's lanes, and the caret taken to a change.
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "mix_changes.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <vector>

namespace {

using Catch::Matchers::WithinAbs;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::Fraction;
using ghostnote::core::MixChange;
using ghostnote::core::MixParameter;
using Move = ScoreDocument::CaretMove;

// What the mix popup shows of `parameter` ("volume" or "pan") at the caret.
QVariantMap atCaret(const ScoreDocument& score, const char* parameter) {
    return score.caretMix().value(QString::fromLatin1(parameter)).toMap();
}
double valueAtCaret(const ScoreDocument& score, const char* parameter) {
    return atCaret(score, parameter).value(QStringLiteral("value")).toDouble();
}
bool changeAtCaret(const ScoreDocument& score, const char* parameter) {
    return atCaret(score, parameter).value(QStringLiteral("here")).toBool();
}
const std::vector<MixChange>& changesOf(const ScoreDocument& score, std::size_t track = 0) {
    return score.song()->track(track).mixChanges();
}
// The lane of `parameter` of track `track` in the song panel.
QVariantMap laneOf(const ScoreDocument& score, int track, const char* parameter) {
    return score.tracks()
        .at(track)
        .toMap()
        .value(QStringLiteral("mixLane"))
        .toMap()
        .value(QString::fromLatin1(parameter))
        .toMap();
}
QString changeName() {
    return ScoreDocument::tr("Change the mix during the song");
}

} // namespace

TEST_CASE("mix changes: a volume set at the caret's beat is one edit that plays and lays nothing "
          "out") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    const double start = score.song()->track(0).mix().volume;

    // Before any change a beat has the fader's value, and room for one.
    CHECK(valueAtCaret(score, "volume") == start);
    CHECK_FALSE(changeAtCaret(score, "volume"));
    CHECK(score.caretMix().value(QStringLiteral("room")).toBool());
    CHECK(score.caretMix().value(QStringLiteral("measure")).toInt() == 1);

    score.caretToMeasure(2);
    const std::uint64_t layouts = score.layoutWork().asked;
    const std::uint64_t sequences = score.sequenceWork().asked;
    score.setCaretMix(QStringLiteral("volume"), 0.456); // a fader's place, kept in hundredths
    REQUIRE(changesOf(score) == std::vector<MixChange>{{.measure = 2,
                                                        .offset = Fraction{},
                                                        .parameter = MixParameter::Volume,
                                                        .value = 0.46,
                                                        .gradual = false}});
    CHECK(score.undoName() == changeName());
    CHECK(score.layoutWork().asked == layouts);
    CHECK(score.sequenceWork().asked > sequences);
    CHECK(changeAtCaret(score, "volume"));
    CHECK(valueAtCaret(score, "volume") == 0.46);
    CHECK(valueAtCaret(score, "pan") == score.song()->track(0).mix().pan);
    CHECK_FALSE(changeAtCaret(score, "pan"));
    // Playback plays it once the sequence is built.
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.sequence()->mixPoints(0, MixParameter::Volume).empty());

    // The same value again is no edit; a beat further on holds the value.
    score.setCaretMix(QStringLiteral("volume"), 0.46);
    CHECK(changesOf(score).size() == 1);
    score.caretToMeasure(5);
    CHECK(valueAtCaret(score, "volume") == 0.46);
    CHECK_FALSE(changeAtCaret(score, "volume"));
    // Before it, the fader's.
    score.caretToMeasure(1);
    CHECK(valueAtCaret(score, "volume") == start);

    score.undo();
    CHECK(changesOf(score).empty());
    REQUIRE(song.laidOut());
    CHECK(song.unchanged());
}

TEST_CASE("mix changes: a gradual change moves to the next one, and the cross takes one away") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.caretToMeasure(2);
    score.setCaretMix(QStringLiteral("volume"), 0.2);
    score.caretToMeasure(6);
    score.setCaretMix(QStringLiteral("volume"), 1.0);
    score.caretToMeasure(4);
    CHECK(valueAtCaret(score, "volume") == 0.2);

    // Only a beat with a change can make it gradual.
    score.setCaretMixGradual(QStringLiteral("volume"), true);
    REQUIRE(changesOf(score).size() == 2);
    CHECK_FALSE(changesOf(score).front().gradual);

    score.caretToMeasure(2);
    score.setCaretMixGradual(QStringLiteral("volume"), true);
    CHECK(changesOf(score).front().gradual);
    CHECK(atCaret(score, "volume").value(QStringLiteral("gradual")).toBool());
    CHECK(score.undoName() == changeName());
    // Halfway between them in the score's time, halfway between the values.
    score.caretToMeasure(4);
    CHECK_THAT(valueAtCaret(score, "volume"), WithinAbs(0.6, 1e-9));

    // A value set on a gradual change keeps it gradual.
    score.caretToMeasure(2);
    score.setCaretMix(QStringLiteral("volume"), 0.4);
    CHECK(changesOf(score).front().value == 0.4);
    CHECK(changesOf(score).front().gradual);

    // Pan changes apart from volume: no pan change to take away here, and
    // taking none away is no step to undo.
    const std::size_t steps = changesOf(score).size();
    score.removeCaretMix(QStringLiteral("pan"));
    CHECK(changesOf(score).size() == steps);
    score.setCaretMix(QStringLiteral("pan"), -0.3);
    REQUIRE(changesOf(score).size() == 3);
    CHECK(valueAtCaret(score, "pan") == -0.3);
    CHECK(valueAtCaret(score, "volume") == 0.4);

    score.removeCaretMix(QStringLiteral("volume"));
    REQUIRE(changesOf(score).size() == 2);
    CHECK_FALSE(changeAtCaret(score, "volume"));
    CHECK(changeAtCaret(score, "pan"));

    // Every step is undone on its own: six of them.
    for (int i = 0; i < 6; ++i) {
        score.undo();
    }
    CHECK(changesOf(score).empty());
    REQUIRE(song.laidOut());
    CHECK(song.unchanged());
}

TEST_CASE("mix changes: a beat holds the change in its time, wherever the change stands") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    // A half note in the second measure, and a pan change a quarter into it,
    // where no beat starts (as Guitar Pro and MIDI place them).
    score.caretToMeasure(1);
    score.setInputValue(2);
    score.typeDigit(5);
    REQUIRE(song.laidOut());
    ghostnote::core::Song made = *score.song();
    REQUIRE(made.track(0).staff(0).measure(1).voices[0].beats.size() == 1);
    made.setMixChanges(0, {{.measure = 1,
                            .offset = Fraction(1, 4),
                            .parameter = MixParameter::Pan,
                            .value = -0.5,
                            .gradual = false}});
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const std::filesystem::path file =
        std::filesystem::path(folder.path().toStdWString()) / "pan.ghost";
    ghostnote::io::saveNative(made, file);
    score.open(QUrl::fromLocalFile(QString::fromStdWString(file.wstring())));
    REQUIRE(song.laidOut());
    REQUIRE(changesOf(score).size() == 1);

    // The half note holds the change, the caret's beat starting before it.
    score.caretToMeasure(1);
    CHECK(changeAtCaret(score, "pan"));
    CHECK(valueAtCaret(score, "pan") == -0.5);
    // Changed where it stands, then gradual there.
    score.setCaretMix(QStringLiteral("pan"), 0.25);
    REQUIRE(changesOf(score).size() == 1);
    CHECK(changesOf(score).front().offset == Fraction(1, 4));
    CHECK(changesOf(score).front().value == 0.25);
    // The free slot after the half note, the measure's second half, holds none.
    score.moveCaret(Move::NextBeat);
    REQUIRE(score.caret().measure == 1);
    REQUIRE(score.caret().beat == 1);
    CHECK_FALSE(changeAtCaret(score, "pan"));
    CHECK(valueAtCaret(score, "pan") == 0.25);
    score.setCaretMix(QStringLiteral("pan"), -1.0);
    REQUIRE(changesOf(score).size() == 2);
    CHECK(changesOf(score).back().offset == Fraction(1, 2));

    // Taken to a change, the caret is on the beat that holds it.
    score.caretToMeasure(4);
    score.caretToMixChange(0, 0);
    CHECK(score.caret().measure == 1);
    CHECK(score.caret().beat == 0);
    score.caretToMixChange(0, 1);
    CHECK(score.caret().beat == 1);
}

TEST_CASE("mix changes: a beat past the end of an overfull measure has no room for a change") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    // Two half notes, then 2/4: the second starts where the measure ends.
    score.setInputValue(2);
    score.typeDigit(3);
    score.caretToMeasure(0);
    score.moveCaret(Move::NextBeat);
    score.typeDigit(5);
    score.setTimeSignature(2, 4);
    REQUIRE(song.laidOut());
    REQUIRE(score.song()->track(0).staff(0).measure(0).voices[0].beats.size() == 2);
    score.caretToMeasure(0);
    CHECK(score.caretMix().value(QStringLiteral("room")).toBool());
    score.moveCaret(Move::NextBeat);
    REQUIRE(score.caret().measure == 0);
    REQUIRE(score.caret().beat == 1);
    CHECK_FALSE(score.caretMix().value(QStringLiteral("room")).toBool());
    const QString before = score.undoName();
    score.setCaretMix(QStringLiteral("volume"), 0.1);
    CHECK(changesOf(score).empty());
    CHECK(score.undoName() == before);
}

TEST_CASE("mix changes: the song panel's lanes draw a track's changes across the song") {
    SongToEdit song("fade.gp5");
    ScoreDocument& score = song.score;
    const ghostnote::core::Song& fade = *score.song();
    REQUIRE(changesOf(score).size() == 2); // volume and pan, a quarter into the first measure
    const double x = 0.25 / fade.length().toDouble();
    const double start = fade.track(0).mix().volume;

    const QVariantMap volume = laneOf(score, 0, "volume");
    const QVariantList line = volume.value(QStringLiteral("line")).toList();
    REQUIRE(line.size() == 4);
    // Held from the start, a step at the change, then held to the end.
    CHECK(line.at(0).toPointF() == QPointF(0.0, 1.0 - start));
    CHECK_THAT(line.at(1).toPointF().x(), WithinAbs(x, 1e-12));
    CHECK(line.at(1).toPointF().y() == 1.0 - start);
    CHECK(line.at(2).toPointF().y() == 0.75);
    CHECK(line.at(3).toPointF() == QPointF(1.0, 0.75));
    const QVariantList dots = volume.value(QStringLiteral("dots")).toList();
    REQUIRE(dots.size() == 1);
    const QVariantMap dot = dots.front().toMap();
    CHECK(dot.value(QStringLiteral("measure")).toInt() == 1);
    CHECK(dot.value(QStringLiteral("value")).toDouble() == 0.25);
    CHECK_FALSE(dot.value(QStringLiteral("gradual")).toBool());
    CHECK_THAT(dot.value(QStringLiteral("x")).toDouble(), WithinAbs(x, 1e-12));

    // Pan up for left: half right is three quarters down.
    const QVariantList pan = laneOf(score, 0, "pan").value(QStringLiteral("dots")).toList();
    REQUIRE(pan.size() == 1);
    CHECK(pan.front().toMap().value(QStringLiteral("y")).toDouble() == 0.75);
    CHECK(pan.front().toMap().value(QStringLiteral("index")).toInt() == 1);

    // The fader is the start: it moves the line before the change only.
    score.setTrackMix(0, 0.5, 0.0, false, false);
    CHECK(changesOf(score).size() == 2);
    const QVariantList moved = laneOf(score, 0, "volume").value(QStringLiteral("line")).toList();
    CHECK(moved.at(0).toPointF() == QPointF(0.0, 0.5));
    CHECK(moved.at(3).toPointF() == QPointF(1.0, 0.75));

    // Taking the volume change away takes its lane away.
    score.caretToMixChange(0, 0);
    score.removeCaretMix(QStringLiteral("volume"));
    CHECK(laneOf(score, 0, "volume").isEmpty());
    CHECK_FALSE(laneOf(score, 0, "pan").isEmpty());
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("mix changes: a track's sound changes are not drawn or edited as lanes") {
    ghostnote::core::Song song;
    song.addTrack(
        ghostnote::core::Track::fromPreset(*ghostnote::core::findInstrumentPreset("piano")));
    song.appendMeasures(2);
    song.setMixChanges(0, {{.measure = 1, .parameter = MixParameter::Program, .value = 4}});
    CHECK_FALSE(ghostnote::core::hasLevelChanges(song.track(0))); // ADR-0208
    song.setMixChanges(0, {{.measure = 1, .parameter = MixParameter::Program, .value = 4},
                           {.measure = 1, .value = 0.5}});
    CHECK(ghostnote::core::hasLevelChanges(song.track(0)));
    CHECK(ghostnote::app::laneParameter(QStringLiteral("volume")) == MixParameter::Volume);
    CHECK(ghostnote::app::laneParameter(QStringLiteral("pan")) == MixParameter::Pan);
    CHECK_FALSE(ghostnote::app::laneParameter(QStringLiteral("program")).has_value());
    CHECK_FALSE(ghostnote::app::laneParameter(QStringLiteral("reverb")).has_value());
}

TEST_CASE("mix changes: a sound chosen at the caret plays from its beat, named on the pages") {
    // ADR-0208.
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    const int own = score.song()->track(0).instrument().midiProgram;
    const auto sound = [&score] {
        return score.caretMix().value(QStringLiteral("program")).toMap();
    };
    const auto program = [&sound] {
        return sound().value(QStringLiteral("value")).toInt();
    };
    const auto here = [&sound] {
        return sound().value(QStringLiteral("here")).toBool();
    };
    CHECK(program() == own);
    CHECK(sound().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Electric Guitar (clean)"));
    CHECK_FALSE(here());

    score.caretToMeasure(2);
    const std::uint64_t layouts = score.layoutWork().asked;
    const std::uint64_t sequences = score.sequenceWork().asked;
    score.setCaretSound(29);
    REQUIRE(
        changesOf(score) ==
        std::vector<MixChange>{{.measure = 2, .parameter = MixParameter::Program, .value = 29}});
    CHECK(score.undoName() == changeName());
    CHECK(score.layoutWork().asked > layouts); // the pages name the new sound
    CHECK(score.sequenceWork().asked > sequences);
    CHECK(here());
    CHECK(program() == 29);
    CHECK(sound().value(QStringLiteral("name")).toString() == QStringLiteral("Overdriven Guitar"));
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.sequence()->mixPoints(0, MixParameter::Program).empty());

    // Further on it plays on; before it, the track's own.
    score.caretToMeasure(5);
    CHECK(program() == 29);
    CHECK_FALSE(here());
    score.caretToMeasure(1);
    CHECK(program() == own);

    // Another program replaces the change; the one before it takes it away.
    score.caretToMeasure(2);
    score.setCaretSound(30);
    REQUIRE(changesOf(score).size() == 1);
    CHECK(changesOf(score).front().value == 30);
    score.setCaretSound(own);
    CHECK(changesOf(score).empty());
    // One that would only repeat the sound in force is none.
    score.caretToMeasure(4);
    score.setCaretSound(own);
    CHECK(changesOf(score).empty());
    // Taken away at the caret; a program out of range is nothing.
    score.setCaretSound(30);
    REQUIRE(changesOf(score).size() == 1);
    score.removeCaretSound();
    CHECK(changesOf(score).empty());
    score.setCaretSound(128);
    score.setCaretSound(-1);
    CHECK(changesOf(score).empty());

    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("mix changes: a drum track has no sound to change at the caret") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    QStringList failures;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&failures](const QString& message) { failures.append(message); });
    score.addTrack(QStringLiteral("drum-kit"));
    REQUIRE(score.caret().track == 1);
    const QVariantMap sound = score.caretMix().value(QStringLiteral("program")).toMap();
    CHECK(sound.value(QStringLiteral("value")).toInt() == -1);
    CHECK(sound.value(QStringLiteral("name")).toString().isEmpty());
    score.setCaretSound(3);
    CHECK(failures.size() == 1);
    CHECK(changesOf(score, 1).empty());
}

TEST_CASE("mix changes: a gradual change slopes on its lane to the next one") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    // No changes, no lane.
    CHECK_FALSE(score.tracks().front().toMap().contains(QStringLiteral("mixLane")));
    score.caretToMeasure(2);
    score.setCaretMix(QStringLiteral("volume"), 0.2);
    score.setCaretMixGradual(QStringLiteral("volume"), true);
    score.caretToMeasure(6);
    score.setCaretMix(QStringLiteral("volume"), 1.0);
    const QVariantList line = laneOf(score, 0, "volume").value(QStringLiteral("line")).toList();
    // From the start, the step at measure 3, the slope to measure 7, the end.
    REQUIRE(line.size() == 5);
    CHECK(line.at(1).toPointF() == QPointF(0.25, line.at(0).toPointF().y()));
    CHECK(line.at(2).toPointF() == QPointF(0.25, 0.8));
    CHECK(line.at(3).toPointF() == QPointF(0.75, 0.0));
    CHECK(line.at(4).toPointF() == QPointF(1.0, 0.0));
    CHECK(laneOf(score, 0, "pan").isEmpty());
}

TEST_CASE("mix changes: a dot clicked takes the caret to its change, on the track it is on") {
    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    int changing = -1;
    for (std::size_t t = 0; t < score.song()->trackCount(); ++t) {
        if (!changesOf(score, t).empty()) {
            changing = static_cast<int>(t);
        }
    }
    REQUIRE(changing >= 0);
    const MixChange change = changesOf(score, static_cast<std::size_t>(changing)).front();
    score.setTrack(changing == 0 ? 1 : 0);
    REQUIRE(song.laidOut());

    score.caretToMixChange(changing, 0);
    CHECK(score.track() == changing);
    CHECK(static_cast<int>(score.caret().track) == changing);
    CHECK(score.caret().measure == change.measure);
    REQUIRE(song.laidOut());
    CHECK(score.caretPage() >= 0);
    const char* parameter = change.parameter == MixParameter::Volume ? "volume" : "pan";
    CHECK(changeAtCaret(score, parameter));
    CHECK(valueAtCaret(score, parameter) == change.value);

    // With every track shown, the caret goes there and the view stays.
    score.setTrack(ScoreDocument::kAllTracks);
    REQUIRE(song.laidOut());
    score.caretToMeasure(0);
    score.caretToMixChange(changing, 0);
    CHECK(score.track() == ScoreDocument::kAllTracks);
    CHECK(score.caret().measure == change.measure);
    // A change the track does not have leaves the caret.
    score.caretToMixChange(changing, 99);
    CHECK(score.caret().measure == change.measure);
}

TEST_CASE("Mix points: withMovedMix and ScoreDocument point edits are one undo step", "[app]") {
    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    REQUIRE(score.song()->trackCount() >= 2);
    const std::uint64_t layoutsBefore = score.layoutWork().asked;

    // withMovedMix moves atomically and removes any overlapping point at the target.
    ghostnote::core::Song plain = *score.song();
    REQUIRE(plain.measureCount() >= 2);
    const std::vector<MixChange> two{
        {.measure = 0,
         .offset = Fraction{0, 1},
         .parameter = MixParameter::Volume,
         .value = 0.4,
         .gradual = false},
        {.measure = 1,
         .offset = Fraction{1, 2},
         .parameter = MixParameter::Volume,
         .value = 0.9,
         .gradual = true},
        {.measure = 0,
         .offset = Fraction{0, 1},
         .parameter = MixParameter::Pan,
         .value = -0.5,
         .gradual = false},
    };
    plain.setMixChanges(0, two);
    const std::vector<MixChange> moved = ghostnote::app::withMovedMix(
        plain, 0, MixParameter::Volume, 0, Fraction{0, 1}, 1, Fraction{1, 2}, 0.654, true);
    REQUIRE(moved.size() == 2);
    CHECK(moved[0].parameter == MixParameter::Pan);
    CHECK(moved[1].measure == 1);
    CHECK(moved[1].offset == Fraction{1, 2});
    CHECK(moved[1].parameter == MixParameter::Volume);
    CHECK_THAT(moved[1].value, WithinAbs(0.65, 1e-6));
    CHECK(moved[1].gradual);

    // Clear track 0 volume/pan changes first if any, then exercise ScoreDocument APIs.
    while (!changesOf(score, 0).empty()) {
        const MixChange c = changesOf(score, 0).back();
        if (c.parameter == MixParameter::Program) {
            break;
        }
        const auto name = ghostnote::core::nameOf(c.parameter);
        score.removeMixPoint(0, QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())),
                             static_cast<int>(c.measure), static_cast<int>(c.offset.numerator()),
                             static_cast<int>(c.offset.denominator()));
        REQUIRE(song.laidOut());
    }
    const std::size_t baselineCount = changesOf(score, 0).size();

    // Add a volume point: 1 undo step, resequences with 0 new layouts.
    const auto seqBeforeAdd = score.sequence();
    score.setMixPoint(0, QStringLiteral("volume"), 0, 1, 4, 0.55, false);
    REQUIRE(song.laidOut());
    CHECK(score.sequence() != seqBeforeAdd);
    CHECK(score.layoutWork().asked == layoutsBefore);
    CHECK(changesOf(score, 0).size() == baselineCount + 1);

    // Repeating an identical setMixPoint is a no-op (adds no undo step).
    score.setMixPoint(0, QStringLiteral("volume"), 0, 1, 4, 0.55, false);
    REQUIRE(song.laidOut());

    // Move that point to measure 1 offset 1/2 as gradual: ONE undo step total.
    score.moveMixPoint(0, QStringLiteral("volume"), 0, 1, 4, 1, 1, 2, 0.25, true);
    REQUIRE(song.laidOut());
    CHECK(changesOf(score, 0).size() == baselineCount + 1);
    bool foundTarget = false;
    for (const MixChange& c : changesOf(score, 0)) {
        if (c.parameter == MixParameter::Volume && c.measure == 1 && c.offset == Fraction{1, 2}) {
            foundTarget = true;
            CHECK_THAT(c.value, WithinAbs(0.25, 1e-6));
            CHECK(c.gradual);
        }
    }
    CHECK(foundTarget);

    // Identical moveMixPoint is a no-op.
    score.moveMixPoint(0, QStringLiteral("volume"), 1, 1, 2, 1, 1, 2, 0.25, true);
    REQUIRE(song.laidOut());

    // One undo jumps straight back to (0, 1/4, 0.55, sudden).
    score.undo();
    REQUIRE(song.laidOut());
    bool foundOrigin = false;
    for (const MixChange& c : changesOf(score, 0)) {
        if (c.parameter == MixParameter::Volume && c.measure == 0 && c.offset == Fraction{1, 4}) {
            foundOrigin = true;
            CHECK_THAT(c.value, WithinAbs(0.55, 1e-6));
            CHECK_FALSE(c.gradual);
        }
    }
    CHECK(foundOrigin);

    // Another undo removes the added point.
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(changesOf(score, 0).size() == baselineCount);

    // Redo restores, then removeMixPoint deletes in 1 step and undo restores.
    score.redo();
    REQUIRE(song.laidOut());
    score.removeMixPoint(0, QStringLiteral("volume"), 0, 1, 4);
    REQUIRE(song.laidOut());
    CHECK(changesOf(score, 0).size() == baselineCount);
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(changesOf(score, 0).size() == baselineCount + 1);
    CHECK(score.layoutWork().asked == layoutsBefore);

    // setCaretTrack switches single shown track or preserves all-tracks view.
    score.setTrack(0);
    REQUIRE(song.laidOut());
    score.setCaretTrack(1);
    REQUIRE(song.laidOut());
    CHECK(score.caretTrack() == 1);
    CHECK(score.track() == 1);

    score.setTrack(ScoreDocument::kAllTracks);
    REQUIRE(song.laidOut());
    score.setCaretTrack(0);
    REQUIRE(song.laidOut());
    CHECK(score.caretTrack() == 0);
    CHECK(score.track() == ScoreDocument::kAllTracks);
}

TEST_CASE("mix changes: ScoreDocument effect points and trackEffectParameters", "[app]") {
    using ghostnote::core::ChainPlace;
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;
    using ghostnote::core::EqBand;
    using ghostnote::core::EqShape;
    using ghostnote::core::Song;

    SongToEdit base("new");
    Song plain = *base.score.song();

    Effect eq = Effect::of(EffectKind::Equalizer);
    ghostnote::core::setEqBand(
        eq.values, 2, EqBand{.shape = EqShape::Bell, .frequency = 1200.0, .gain = 3.0, .q = 1.2});
    plain.setEffects(ChainPlace::ofTrack(0),
                     {Effect::of(EffectKind::Utility), eq, Effect::of(EffectKind::Compressor)});

    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("effect_points.ghost"));
    ghostnote::io::saveNative(plain, std::filesystem::path(path.toStdWString()));

    ScoreDocument score;
    score.open(QUrl::fromLocalFile(path));
    const auto waitReady = [&score] {
        QElapsedTimer clock;
        clock.start();
        while ((score.status() != ScoreDocument::Status::Ready || score.busy() ||
                score.pageCount() == 0 || score.sequence() == nullptr) &&
               clock.elapsed() < 30000) {
            QCoreApplication::processEvents();
        }
        return score.status() == ScoreDocument::Status::Ready && !score.busy() &&
               score.song() != nullptr && score.sequence() != nullptr;
    };
    REQUIRE(waitReady());

    // Set an effect automation point in 1 undo step; identical call is a no-op.
    score.setEffectPoint(0, 1, QStringLiteral("gain"), 0, 1, 4, -6.5, true);
    REQUIRE(waitReady());
    REQUIRE(score.song()->track(0).effects()[0].changes.size() == 1);
    score.setEffectPoint(0, 1, QStringLiteral("gain"), 0, 1, 4, -6.5, true);
    REQUIRE(waitReady());

    // Move across measure/offset in ONE undo step.
    score.moveEffectPoint(0, 1, QStringLiteral("gain"), 0, 1, 4, 1, 1, 2, 4.0, false);
    REQUIRE(waitReady());
    REQUIRE(score.song()->track(0).effects()[0].changes.size() == 1);
    CHECK(score.song()->track(0).effects()[0].changes[0].measure == 1);
    CHECK(score.song()->track(0).effects()[0].changes[0].offset == Fraction{1, 2});
    CHECK_THAT(score.song()->track(0).effects()[0].changes[0].value, WithinAbs(4.0, 1e-6));
    CHECK_FALSE(score.song()->track(0).effects()[0].changes[0].gradual);

    // One undo jumps straight back to (0, 1/4, -6.5, gradual).
    score.undo();
    REQUIRE(waitReady());
    REQUIRE(score.song()->track(0).effects()[0].changes.size() == 1);
    CHECK(score.song()->track(0).effects()[0].changes[0].measure == 0);
    CHECK(score.song()->track(0).effects()[0].changes[0].offset == Fraction{1, 4});
    CHECK_THAT(score.song()->track(0).effects()[0].changes[0].value, WithinAbs(-6.5, 1e-6));
    CHECK(score.song()->track(0).effects()[0].changes[0].gradual);

    score.redo();
    REQUIRE(waitReady());
    score.removeEffectPoint(0, 1, QStringLiteral("gain"), 1, 1, 2);
    REQUIRE(waitReady());
    CHECK(score.song()->track(0).effects()[0].changes.empty());
    score.undo();
    REQUIRE(waitReady());
    CHECK(score.song()->track(0).effects()[0].changes.size() == 1);

    // Compressor ratio supports +inf and clamps gradual to false.
    score.setEffectPoint(0, 3, QStringLiteral("ratio"), 0, 0, 1,
                         std::numeric_limits<double>::infinity(), true);
    REQUIRE(waitReady());
    REQUIRE(score.song()->track(0).effects()[2].changes.size() == 1);
    CHECK(std::isinf(score.song()->track(0).effects()[2].changes[0].value));
    CHECK_FALSE(score.song()->track(0).effects()[2].changes[0].gradual);

    // Automate band 5 gain on EQ so both band 2 (shape != None) and band 5 (automated) are active.
    score.setEffectPoint(0, 2, QStringLiteral("band5-gain"), 0, 0, 1, 2.5, false);
    REQUIRE(waitReady());

    const QVariantList effectsMeta = score.trackEffectParameters(0);
    REQUIRE(effectsMeta.size() == 3);
    const QVariantMap eqMap = effectsMeta[1].toMap();
    CHECK(eqMap.value(QStringLiteral("effectId")).toInt() == 2);
    const QVariantList eqParams = eqMap.value(QStringLiteral("parameters")).toList();
    bool sawBand2Active = false;
    bool sawBand5ActiveWithPoints = false;
    bool sawBand0Inactive = false;
    for (const QVariant& item : eqParams) {
        const QVariantMap p = item.toMap();
        const QString name = p.value(QStringLiteral("name")).toString();
        if (name == QStringLiteral("band2-frequency")) {
            sawBand2Active = p.value(QStringLiteral("active")).toBool();
        } else if (name == QStringLiteral("band5-gain")) {
            sawBand5ActiveWithPoints = p.value(QStringLiteral("active")).toBool() &&
                                       p.value(QStringLiteral("hasPoints")).toBool();
        } else if (name == QStringLiteral("band0-frequency")) {
            sawBand0Inactive = !p.value(QStringLiteral("active")).toBool();
        }
    }
    CHECK(sawBand2Active);
    CHECK(sawBand5ActiveWithPoints);
    CHECK(sawBand0Inactive);
}
