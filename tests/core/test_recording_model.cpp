// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace ghostnote::core;

Song songWithMeasures(std::size_t count) {
    Song song;
    song.appendMeasures(count);
    return song;
}

RecordingAttachment sampleRecording() {
    RecordingAttachment rec;
    rec.path = "takes/lead_guitar_take_01_with_long_name_for_heap_allocation.wav";
    for (std::size_t i = 0; i < rec.sha256.size(); ++i) {
        rec.sha256[i] = static_cast<std::uint8_t>(i + 1U);
    }
    rec.volume = 1.25;
    rec.muted = false;
    rec.referenceA4Hz = 438.0;
    rec.syncPoints = {
        {.measure = 0, .recordingSeconds = 0.5},
        {.measure = 2, .recordingSeconds = 5.25},
        {.measure = 4, .recordingSeconds = 10.0},
    };
    return rec;
}

} // namespace

TEST_CASE("Song recording defaults to empty and validates attachments", "[core][recording_model]") {
    Song song = songWithMeasures(4);
    CHECK_FALSE(song.recording().has_value());

    const RecordingAttachment valid = sampleRecording();
    song.setRecording(valid);
    REQUIRE(song.recording().has_value());
    CHECK(*song.recording() == valid);

    // Negative zero is canonicalised while preserving value equality.
    RecordingAttachment negativeZero = valid;
    negativeZero.volume = -0.0;
    negativeZero.syncPoints = {{.measure = 0, .recordingSeconds = -0.0},
                               {.measure = 4, .recordingSeconds = 9.0}};
    song.setRecording(negativeZero);
    REQUIRE(song.recording().has_value());
    CHECK_FALSE(std::signbit(song.recording()->volume));
    CHECK_FALSE(std::signbit(song.recording()->syncPoints[0].recordingSeconds));
    CHECK(*song.recording() == negativeZero);

    // Boundary volume and reference A4 values succeed.
    RecordingAttachment bounds = valid;
    bounds.volume = kMaxRecordingVolume;
    bounds.muted = true;
    bounds.referenceA4Hz = kMinRecordingReferenceA4Hz;
    song.setRecording(bounds);
    CHECK(song.recording()->volume == kMaxRecordingVolume);
    CHECK(song.recording()->referenceA4Hz == kMinRecordingReferenceA4Hz);

    bounds.referenceA4Hz = kMaxRecordingReferenceA4Hz;
    song.setRecording(bounds);
    CHECK(song.recording()->referenceA4Hz == kMaxRecordingReferenceA4Hz);

    const Song kept = song;
    const auto expectInvalid = [&](RecordingAttachment bad) {
        CHECK_THROWS_AS(song.setRecording(std::move(bad)), std::invalid_argument);
        CHECK(song == kept);
    };

    {
        RecordingAttachment bad = valid;
        bad.path.clear();
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.volume = -0.01;
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.volume = kMaxRecordingVolume + 0.01;
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.volume = std::numeric_limits<double>::quiet_NaN();
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.volume = std::numeric_limits<double>::infinity();
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.referenceA4Hz = kMinRecordingReferenceA4Hz - 0.1;
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.referenceA4Hz = kMaxRecordingReferenceA4Hz + 0.1;
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.referenceA4Hz = std::numeric_limits<double>::quiet_NaN();
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {{.measure = 5, .recordingSeconds = 1.0}};
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {{.measure = 0, .recordingSeconds = -0.1}};
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {
            {.measure = 0, .recordingSeconds = std::numeric_limits<double>::infinity()}};
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {{.measure = 1, .recordingSeconds = 1.0},
                          {.measure = 1, .recordingSeconds = 2.0}};
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {{.measure = 2, .recordingSeconds = 1.0},
                          {.measure = 1, .recordingSeconds = 2.0}};
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {{.measure = 0, .recordingSeconds = 2.0},
                          {.measure = 1, .recordingSeconds = 2.0}};
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {{.measure = 0, .recordingSeconds = 3.0},
                          {.measure = 1, .recordingSeconds = 2.0}};
        expectInvalid(std::move(bad));
    }

    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {{.measure = 1, .recordingSeconds = 1.0, .position = 1.0}};
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {{.measure = 4, .recordingSeconds = 1.0, .position = 0.5}};
        expectInvalid(std::move(bad));
    }
    {
        RecordingAttachment bad = valid;
        bad.syncPoints = {{.measure = 1, .recordingSeconds = 1.0, .occurrence = 1}};
        expectInvalid(std::move(bad));
    }

    song.setRecording(std::nullopt);
    CHECK_FALSE(song.recording().has_value());
}

TEST_CASE("A recording that follows the play order pins each time a measure is played",
          "[core][recording_model]") {
    Song initial = songWithMeasures(5);
    RecordingAttachment rec;
    rec.path = "backing.wav";
    rec.followsPlayOrder = true;
    // Kept in the score's order, which is not the recording's when measures repeat.
    rec.syncPoints = {
        {.measure = 0, .recordingSeconds = 0.5},
        {.measure = 1, .recordingSeconds = 2.0, .position = 0.5},
        {.measure = 1, .recordingSeconds = 9.0, .occurrence = 1},
        {.measure = 3, .recordingSeconds = 7.0, .position = 0.25},
        {.measure = 3, .recordingSeconds = 12.0, .occurrence = 1},
        {.measure = 5, .recordingSeconds = 20.0},
    };
    initial.setRecording(rec);
    Document doc(initial);

    // The measures that come move the pins with theirs, occurrence and place kept.
    doc.execute(insertMeasures(doc.song(), 2, 1));
    REQUIRE(doc.song().recording().has_value());
    CHECK(doc.song().recording()->syncPoints ==
          std::vector<RecordingSyncAnchor>{
              {.measure = 0, .recordingSeconds = 0.5},
              {.measure = 1, .recordingSeconds = 2.0, .position = 0.5},
              {.measure = 1, .recordingSeconds = 9.0, .occurrence = 1},
              {.measure = 4, .recordingSeconds = 7.0, .position = 0.25},
              {.measure = 4, .recordingSeconds = 12.0, .occurrence = 1},
              {.measure = 6, .recordingSeconds = 20.0},
          });
    doc.undo();
    CHECK(doc.song() == initial);

    // Those that go take every pin of theirs, and undo brings them back.
    doc.execute(removeMeasures(doc.song(), 1, 1));
    CHECK(doc.song().recording()->syncPoints ==
          std::vector<RecordingSyncAnchor>{
              {.measure = 0, .recordingSeconds = 0.5},
              {.measure = 2, .recordingSeconds = 7.0, .position = 0.25},
              {.measure = 2, .recordingSeconds = 12.0, .occurrence = 1},
              {.measure = 4, .recordingSeconds = 20.0},
          });
    doc.undo();
    CHECK(doc.song() == initial);

    // Two pins of one place are still a mistake.
    rec.syncPoints[1] = rec.syncPoints[0];
    CHECK_THROWS_AS(initial.setRecording(rec), std::invalid_argument);
}

TEST_CASE("SetRecording and changeRecording undo and redo cleanly", "[core][recording_model]") {
    Song initial = songWithMeasures(4);
    Document doc(initial);
    doc.markSaved();

    CHECK(changeRecording(doc.song(), std::nullopt) == nullptr);

    RecordingAttachment invalid = sampleRecording();
    invalid.path.clear();
    CHECK_THROWS_AS(changeRecording(doc.song(), invalid), std::invalid_argument);

    RecordingAttachment first = sampleRecording();
    auto cmd = changeRecording(doc.song(), first, "Attach backing track");
    REQUIRE(cmd != nullptr);
    CHECK(cmd->name() == "Attach backing track");
    CHECK(cmd->changes() == Changes{.notation = false, .sound = false});
    CHECK(cmd->heldBytes() > 0);

    doc.execute(std::move(cmd));
    CHECK(doc.isModified());
    CHECK(doc.lastChanges() == Changes{.notation = false, .sound = false});
    REQUIRE(doc.song().recording().has_value());
    CHECK(*doc.song().recording() == first);
    CHECK(changeRecording(doc.song(), first) == nullptr);

    RecordingAttachment updated = first;
    updated.volume = 0.5;
    updated.muted = true;
    updated.referenceA4Hz = 444.0;
    updated.syncPoints.pop_back();
    auto updateCmd = changeRecording(doc.song(), updated);
    REQUIRE(updateCmd != nullptr);
    CHECK(updateCmd->name() == "Change recording");
    doc.execute(std::move(updateCmd));
    REQUIRE(doc.song().recording().has_value());
    CHECK(*doc.song().recording() == updated);

    auto detachCmd = changeRecording(doc.song(), std::nullopt, "Remove recording");
    REQUIRE(detachCmd != nullptr);
    CHECK(detachCmd->heldBytes() == 0);
    doc.execute(std::move(detachCmd));
    CHECK_FALSE(doc.song().recording().has_value());

    doc.undo();
    REQUIRE(doc.song().recording().has_value());
    CHECK(*doc.song().recording() == updated);

    doc.undo();
    REQUIRE(doc.song().recording().has_value());
    CHECK(*doc.song().recording() == first);

    doc.undo();
    CHECK(doc.song() == initial);
    CHECK_FALSE(doc.isModified());

    doc.redo();
    REQUIRE(doc.song().recording().has_value());
    CHECK(*doc.song().recording() == first);
    doc.redo();
    REQUIRE(doc.song().recording().has_value());
    CHECK(*doc.song().recording() == updated);
    doc.redo();
    CHECK_FALSE(doc.song().recording().has_value());

    // Direct SetRecording rejects invalid data on apply without modifying the song.
    const Song beforeFail = doc.song();
    CHECK_THROWS_AS(doc.execute(std::make_unique<SetRecording>(invalid)), std::invalid_argument);
    CHECK(doc.song() == beforeFail);
}

TEST_CASE("InsertMeasures and RemoveMeasures shift, drop, and restore sync points",
          "[core][recording_model]") {
    Song initial = songWithMeasures(5);
    RecordingAttachment rec;
    rec.path = "takes/sync_shift_test_long_path_to_measure_held_bytes.wav";
    rec.syncPoints = {
        {.measure = 0, .recordingSeconds = 1.0},  {.measure = 1, .recordingSeconds = 3.0},
        {.measure = 2, .recordingSeconds = 5.0},  {.measure = 4, .recordingSeconds = 9.0},
        {.measure = 5, .recordingSeconds = 11.0},
    };
    initial.setRecording(rec);

    Document doc(initial);

    // Inserting 2 measures at measure 2 shifts anchors >= 2 (including end boundary 5).
    doc.execute(insertMeasures(doc.song(), 2, 2));
    CHECK(doc.song().measureCount() == 7);
    REQUIRE(doc.song().recording().has_value());
    CHECK(doc.song().recording()->syncPoints == std::vector<RecordingSyncAnchor>{
                                                    {.measure = 0, .recordingSeconds = 1.0},
                                                    {.measure = 1, .recordingSeconds = 3.0},
                                                    {.measure = 4, .recordingSeconds = 5.0},
                                                    {.measure = 6, .recordingSeconds = 9.0},
                                                    {.measure = 7, .recordingSeconds = 11.0},
                                                });

    doc.undo();
    CHECK(doc.song() == initial);
    doc.redo();
    CHECK(doc.song().measureCount() == 7);
    doc.undo();
    CHECK(doc.song() == initial);

    // Removing [1, 4) drops anchors at 1 and 2 while keeping 0 and shifting 4 -> 1, 5 -> 2.
    auto removeCmd = removeMeasures(doc.song(), 1, 3);
    REQUIRE(removeCmd != nullptr);
    doc.execute(std::move(removeCmd));
    CHECK(doc.song().measureCount() == 2);
    REQUIRE(doc.song().recording().has_value());
    CHECK(doc.song().recording()->syncPoints == std::vector<RecordingSyncAnchor>{
                                                    {.measure = 0, .recordingSeconds = 1.0},
                                                    {.measure = 1, .recordingSeconds = 9.0},
                                                    {.measure = 2, .recordingSeconds = 11.0},
                                                });

    doc.undo();
    CHECK(doc.song() == initial);

    doc.redo();
    CHECK(doc.song().measureCount() == 2);
    CHECK(doc.song().recording()->syncPoints == std::vector<RecordingSyncAnchor>{
                                                    {.measure = 0, .recordingSeconds = 1.0},
                                                    {.measure = 1, .recordingSeconds = 9.0},
                                                    {.measure = 2, .recordingSeconds = 11.0},
                                                });
}

TEST_CASE("Removing all measures leaves end boundary anchor at zero and restores on undo",
          "[core][recording_model]") {
    Song initial = songWithMeasures(3);
    RecordingAttachment rec;
    rec.path = "backing.flac";
    rec.syncPoints = {
        {.measure = 0, .recordingSeconds = 0.25},
        {.measure = 1, .recordingSeconds = 2.5},
        {.measure = 3, .recordingSeconds = 7.5},
    };
    initial.setRecording(rec);

    Document doc(initial);
    doc.execute(removeMeasures(doc.song(), 0, 3));
    CHECK(doc.song().measureCount() == 0);
    REQUIRE(doc.song().recording().has_value());
    CHECK(doc.song().recording()->syncPoints ==
          std::vector<RecordingSyncAnchor>{{.measure = 0, .recordingSeconds = 7.5}});

    doc.undo();
    CHECK(doc.song() == initial);

    // On an empty song with an anchor at 0, inserting measures shifts 0 -> count and undo reverts.
    Song zero = songWithMeasures(0);
    RecordingAttachment zeroRec;
    zeroRec.path = "empty_song.wav";
    zeroRec.syncPoints = {{.measure = 0, .recordingSeconds = 1.5}};
    zero.setRecording(zeroRec);
    Document zeroDoc(zero);
    zeroDoc.execute(insertMeasures(zeroDoc.song(), 0, 2));
    CHECK(zeroDoc.song().recording()->syncPoints ==
          std::vector<RecordingSyncAnchor>{{.measure = 2, .recordingSeconds = 1.5}});
    zeroDoc.undo();
    CHECK(zeroDoc.song() == zero);
}
