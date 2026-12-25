// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/measure_batch.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <utility>
#include <vector>

namespace {

using ghostnote::core::Beat;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Fraction;
using ghostnote::core::Measure;
using ghostnote::core::MeasureBatchPlan;
using ghostnote::core::MeasureBatchPreview;
using ghostnote::core::MeasureBatchStatus;
using ghostnote::core::MeasureInsertSide;
using ghostnote::core::NamedLoop;
using ghostnote::core::nameOf;
using ghostnote::core::Note;
using ghostnote::core::Pitch;
using ghostnote::core::planDuplicateLastMeasure;
using ghostnote::core::planInsertMeasuresBatch;
using ghostnote::core::planRepeatSelectionMeasures;
using ghostnote::core::previewDuplicateLastMeasure;
using ghostnote::core::previewInsertMeasuresBatch;
using ghostnote::core::previewRepeatSelectionMeasures;
using ghostnote::core::ReplaceMeasure;
using ghostnote::core::SetMeasureHeader;
using ghostnote::core::Song;
using ghostnote::core::Step;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::Track;
using ghostnote::core::Tuning;

Song makeRichMultiTrackSong() {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-bass")));
    song.appendMeasures(4);

    // Measure 0 has a tempo change and note on track 0.
    auto hdr0 = song.measureHeader(0);
    hdr0.tempoChanges.push_back(TempoChange{Fraction(0), Tempo(132), false});

    Measure gtr0;
    Beat b0;
    b0.duration = *Duration::parse("2");
    b0.notes.push_back(Note{Pitch(Step::E, 0, 3), std::nullopt});
    gtr0.voices[0].beats.push_back(b0);

    // Measure 1 has a tuning change on track 0, written repeat signs (to verify physical copy
    // strips them), and bass note on track 1.
    auto hdr1 = song.measureHeader(1);
    hdr1.repeatStart = true;
    hdr1.repeatTimes = 2;
    hdr1.doubleBar = true;

    Measure gtr1;
    gtr1.tuning = ghostnote::core::SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));
    Beat b1;
    b1.duration = *Duration::parse("4");
    b1.notes.push_back(Note{Pitch(Step::D, 0, 2), std::nullopt});
    gtr1.voices[0].beats.push_back(b1);

    Measure bass1;
    Beat bassNote;
    bassNote.duration = *Duration::parse("1");
    bassNote.notes.push_back(Note{Pitch(Step::D, 0, 2), std::nullopt});
    bass1.voices[0].beats.push_back(bassNote);

    song.setLoops({NamedLoop{"Chorus Loop", 2, 3}});

    Document doc(std::move(song));
    doc.execute(std::make_unique<SetMeasureHeader>(0, hdr0));
    doc.execute(std::make_unique<SetMeasureHeader>(1, hdr1));
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, gtr0));
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 1, gtr1));
    doc.execute(std::make_unique<ReplaceMeasure>(1, 0, 1, bass1));
    return doc.song();
}

} // namespace

TEST_CASE("Measure batch rejects overflow and bad counts before allocating",
          "[measure_batch][core]") {
    REQUIRE(nameOf(MeasureInsertSide::Before) == "before");
    REQUIRE(nameOf(MeasureBatchStatus::ExceedsMeasureLimit) == "exceeds-measure-limit");

    const Song song = makeRichMultiTrackSong();

    const MeasureBatchPlan zeroCount =
        planInsertMeasuresBatch(song, 0, MeasureInsertSide::Before, 0);
    REQUIRE(zeroCount.preview.status == MeasureBatchStatus::InvalidCount);
    REQUIRE(zeroCount.command == nullptr);

    const MeasureBatchPlan overInsert =
        planInsertMeasuresBatch(song, 1, MeasureInsertSide::After, 5, 7);
    REQUIRE(overInsert.preview.status == MeasureBatchStatus::ExceedsMeasureLimit);
    REQUIRE(overInsert.preview.resultingMeasureCount == 4);
    REQUIRE(overInsert.command == nullptr);

    // 2-bar selection copied 3 times would add 6 measures (4 + 6 = 10 > limit 9).
    const MeasureBatchPlan overRepeat = planRepeatSelectionMeasures(song, 0, 1, 3, 9);
    REQUIRE(overRepeat.preview.status == MeasureBatchStatus::ExceedsMeasureLimit);
    REQUIRE(overRepeat.command == nullptr);

    Song empty;
    REQUIRE(previewDuplicateLastMeasure(empty).status == MeasureBatchStatus::EmptySong);
    REQUIRE(planDuplicateLastMeasure(empty).command == nullptr);
}

TEST_CASE("Measure batch insert, duplicate last and repeat selection handle all tracks, loops, and "
          "single undo",
          "[measure_batch][core]") {
    SECTION("Batch insert before shifts later named loops and cleans up on undo") {
        Document doc(makeRichMultiTrackSong());
        MeasureBatchPlan plan =
            planInsertMeasuresBatch(doc.song(), 2, MeasureInsertSide::Before, 3);
        REQUIRE(plan.preview.status == MeasureBatchStatus::Ready);
        REQUIRE(plan.preview.insertAt == 2);
        REQUIRE(plan.preview.resultingMeasureCount == 7);
        REQUIRE(plan.command != nullptr);

        doc.execute(std::move(plan.command));
        REQUIRE(doc.song().measureCount() == 7);
        REQUIRE(doc.song().track(0).staff(0).measureCount() == 7);
        REQUIRE(doc.song().track(1).staff(0).measureCount() == 7);
        REQUIRE(doc.song().loops().size() == 1);
        REQUIRE(doc.song().loops()[0] == NamedLoop{"Chorus Loop", 5, 6});

        doc.undo();
        REQUIRE(doc.song().measureCount() == 4);
        REQUIRE(doc.song().loops()[0] == NamedLoop{"Chorus Loop", 2, 3});
    }

    SECTION("Repeat selection produces physical copies distinct from repeat signs and reverses in "
            "one undo step") {
        Document doc(makeRichMultiTrackSong());
        const std::size_t undoBefore = doc.undoCount();

        // Copy measures 0..1 twice (4 added measures inserted at 2 -> total 8).
        MeasureBatchPlan plan = planRepeatSelectionMeasures(doc.song(), 0, 1, 2);
        REQUIRE(plan.preview.status == MeasureBatchStatus::Ready);
        REQUIRE(plan.preview.isPhysicalCopy);
        REQUIRE(plan.preview.insertAt == 2);
        REQUIRE(plan.preview.addedMeasures == 4);
        REQUIRE(plan.preview.resultingMeasureCount == 8);
        REQUIRE(plan.command != nullptr);

        doc.execute(std::move(plan.command));
        REQUIRE(doc.undoCount() == undoBefore + 1);
        REQUIRE(doc.song().measureCount() == 8);

        // Copied measure 2 (from m.0) keeps tempo change; m.3 & m.5 (from m.1) keep notes + tuning
        // across both tracks while clearing written repeat signs.
        REQUIRE(doc.song().measureHeader(2).tempoChanges.size() == 1);
        REQUIRE(doc.song().measureHeader(2).tempoChanges[0].tempo == Tempo(132));
        REQUIRE(doc.song().track(0).staff(0).measure(3).tuning.hasValue());
        REQUIRE(*doc.song().track(0).staff(0).measure(3).tuning ==
                *Tuning::preset("guitar-drop-d"));
        REQUIRE(doc.song().track(1).staff(0).measure(3).voices[0].beats.size() == 1);
        REQUIRE(doc.song().track(0).staff(0).measure(5).voices[0].beats.size() == 1);
        REQUIRE(!doc.song().measureHeader(3).repeatStart);
        REQUIRE(doc.song().measureHeader(3).repeatTimes == 0);
        // Existing loop at [2, 3] shifted cleanly by +4 to [6, 7].
        REQUIRE(doc.song().loops()[0] == NamedLoop{"Chorus Loop", 6, 7});

        // One undo step reverts all copied headers, tracks, measures and loop shifts.
        doc.undo();
        REQUIRE(doc.song().measureCount() == 4);
        REQUIRE(doc.song().loops()[0] == NamedLoop{"Chorus Loop", 2, 3});
        REQUIRE(doc.undoCount() == undoBefore);
    }

    SECTION("Duplicate last measure appends physical copy at song end") {
        Document doc(makeRichMultiTrackSong());
        // Put note + header info in measure 3 (final bar) then duplicate once.
        auto hdr3 = doc.song().measureHeader(3);
        hdr3.tempoChanges.push_back(TempoChange{Fraction(0), Tempo(150), false});
        Measure m3;
        Beat beat;
        beat.duration = *Duration::parse("4");
        beat.notes.push_back(Note{Pitch(Step::G, 0, 4), std::nullopt});
        m3.voices[0].beats.push_back(beat);
        doc.execute(std::make_unique<SetMeasureHeader>(3, hdr3));
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 3, m3));

        MeasureBatchPlan dup = planDuplicateLastMeasure(doc.song(), 2);
        REQUIRE(dup.preview.status == MeasureBatchStatus::Ready);
        REQUIRE(dup.preview.isPhysicalCopy);
        REQUIRE(dup.preview.resultingMeasureCount == 6);
        doc.execute(std::move(dup.command));
        REQUIRE(doc.song().measureCount() == 6);
        REQUIRE(doc.song().measureHeader(4).tempoChanges.size() == 1);
        REQUIRE(doc.song().track(0).staff(0).measure(5).voices[0].beats.size() == 1);

        doc.undo();
        REQUIRE(doc.song().measureCount() == 4);
    }
}

TEST_CASE("Repeating a selection inside an ending keeps the ending", "[measure_batch]") {
    // |: 1 | 2 (1.) | 3 (1.) :| 4 (2.)
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.appendMeasures(4);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).alternateEndings = 1;
    song.measureHeader(2).alternateEndings = 1;
    song.measureHeader(2).repeatTimes = 2;
    song.measureHeader(3).alternateEndings = 2;
    Document doc(song);

    MeasureBatchPlan inside = planRepeatSelectionMeasures(doc.song(), 1, 1, 1, 64);
    REQUIRE(inside.preview.status == MeasureBatchStatus::Ready);
    doc.execute(std::move(inside.command));
    CHECK(doc.song().playOrder() == std::vector<std::size_t>{0, 1, 2, 3, 0, 4});
    doc.undo();
    CHECK(doc.song() == song);

    // After the end repeat, the copies open the ending that follows.
    MeasureBatchPlan after = planRepeatSelectionMeasures(doc.song(), 2, 2, 2, 64);
    REQUIRE(after.preview.status == MeasureBatchStatus::Ready);
    doc.execute(std::move(after.command));
    CHECK(doc.song().playOrder() == std::vector<std::size_t>{0, 1, 2, 0, 3, 4, 5});
}

TEST_CASE("Copies refuse a song already larger than the requested limit", "[measure_batch]") {
    const auto song = makeRichMultiTrackSong();
    CHECK_FALSE(planDuplicateLastMeasure(song, 1, 3).command);
}

TEST_CASE("Repeating a selection over a tuning or clef change keeps how its start is read",
          "[measure_batch][core]") {
    const auto standard = Tuning::standardGuitar();
    const auto dropD = *Tuning::preset("guitar-drop-d");
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    song.appendMeasures(3);
    auto& guitar = song.track(0).staff(0);
    guitar.measure(1).tuning = ghostnote::core::SharedOptional<Tuning>(dropD);
    for (std::size_t m = 0; m < 3; ++m) {
        guitar.measure(m).voices[0].beats = {
            Beat{.duration = *Duration::parse("1"), .notes = {guitar.frettedNoteAt(m, 6, 0)}}};
    }
    const auto treble = song.track(1).staff(0).clef();
    const auto bass = song.track(1).staff(1).clef();
    REQUIRE(treble != bass);
    song.track(1).staff(0).measure(1).clef = bass;
    REQUIRE(ghostnote::core::validate(song).empty());

    Document doc{Song(song)};
    doc.execute(planRepeatSelectionMeasures(doc.song(), 0, 1, 2).command);
    CHECK(ghostnote::core::validate(doc.song()).empty());
    const auto& strings = doc.song().track(0).staff(0);
    const auto& right = doc.song().track(1).staff(0);
    for (const std::size_t copy : {std::size_t{2}, std::size_t{4}}) {
        CHECK(*strings.tuningAt(copy) == standard);
        CHECK(*strings.tuningAt(copy + 1) == dropD);
        CHECK(right.clefAt(copy) == treble);
        CHECK(right.clefAt(copy + 1) == bass);
    }
    CHECK(*strings.tuningAt(6) == dropD); // the measure after them
    CHECK(right.clefAt(6) == bass);
    doc.undo();
    CHECK(doc.song() == song);

    // Without a change in the selection the copies stay shared.
    doc.execute(planRepeatSelectionMeasures(doc.song(), 1, 2, 1).command);
    CHECK(strings.sharedMeasure(3).shares(strings.sharedMeasure(1)));
    CHECK(ghostnote::core::validate(doc.song()).empty());
}
