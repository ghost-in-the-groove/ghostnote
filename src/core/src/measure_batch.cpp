// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/measure_batch.hpp>
#include <ghostnote/core/well_formed.hpp>

#include "lost_ties.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

MeasureBatchPreview makeErrorPreview(MeasureBatchStatus status, std::size_t currentCount,
                                     bool physicalCopy, std::string summary) {
    MeasureBatchPreview preview;
    preview.status = status;
    preview.currentMeasureCount = currentCount;
    preview.resultingMeasureCount = currentCount;
    preview.isPhysicalCopy = physicalCopy;
    preview.summary = std::move(summary);
    return preview;
}

// Writes in `copy`, a copy of measure `lo` of `staff` after measure `hi`, the
// tuning and the clef `lo` is read with where `hi` ends on others.
void startAs(const Staff& staff, std::size_t lo, std::size_t hi, SharedValue<Measure>& copy) {
    const Tuning* const tuning = staff.tuningAt(lo);
    if (!copy.get().tuning && tuning != nullptr && *tuning != *staff.tuningAt(hi)) {
        copy.edit().tuning = SharedOptional<Tuning>(*tuning);
    }
    if (const Clef clef = staff.clefAt(lo); !copy.get().clef && clef != staff.clefAt(hi)) {
        copy.edit().clef = clef;
    }
}

MeasureBatchPlan buildRepeatPlan(const Song& song, std::size_t firstMeasure,
                                 std::size_t lastMeasure, std::size_t copyCount,
                                 std::size_t maxSongMeasures, std::string commandName) {
    MeasureBatchPlan plan;
    plan.preview =
        previewRepeatSelectionMeasures(song, firstMeasure, lastMeasure, copyCount, maxSongMeasures);
    if (plan.preview.status != MeasureBatchStatus::Ready) {
        return plan;
    }

    const std::size_t lo = std::min(firstMeasure, lastMeasure);
    const std::size_t hi = std::max(firstMeasure, lastMeasure);
    const std::size_t spanLen = hi - lo + 1;

    std::vector<std::unique_ptr<Command>> steps;
    steps.reserve(1 + plan.preview.addedMeasures * (1 + song.trackCount() * 2));

    // The preview has checked that they fit. Not insertMeasures(), which strikes
    // the note held past them before the copies that hold it are in.
    steps.push_back(
        std::make_unique<InsertMeasures>(plan.preview.insertAt, plan.preview.addedMeasures));

    const std::uint8_t endings = song.endingsAt(plan.preview.insertAt);
    for (std::size_t copyIdx = 0; copyIdx < copyCount; ++copyIdx) {
        for (std::size_t offset = 0; offset < spanLen; ++offset) {
            const std::size_t src = lo + offset;
            const std::size_t dst = plan.preview.insertAt + copyIdx * spanLen + offset;

            MeasureHeader hdr = song.measureHeader(src);
            // Physical copies carry meter, key, tempoChanges and feel without written repeat
            // marks, in the endings of where they go.
            hdr.repeatStart = false;
            hdr.repeatTimes = 0;
            hdr.alternateEndings = endings;
            hdr.section.clear();
            steps.push_back(std::make_unique<SetMeasureHeader>(dst, std::move(hdr)));

            for (std::size_t t = 0; t < song.trackCount(); ++t) {
                const Track& track = song.track(t);
                for (std::size_t s = 0; s < track.staffCount(); ++s) {
                    // Shared with the measure it repeats, not copied.
                    SharedValue<Measure> copy = track.staff(s).sharedMeasure(src);
                    if (offset == 0) {
                        startAs(track.staff(s), lo, hi, copy);
                    }
                    steps.push_back(std::make_unique<ReplaceMeasure>(t, s, dst, std::move(copy)));
                }
            }
        }
    }

    // The first notes of each copy, and those after the last one, may be tied to
    // a note that is not before them any more.
    std::vector<detail::Seam> seams;
    for (std::size_t copyIdx = 0; copyIdx < copyCount; ++copyIdx) {
        seams.push_back({.after = {.measure = plan.preview.insertAt + copyIdx * spanLen},
                         .before = detail::Seam::Place{.measure = lo}});
    }
    seams.push_back({.after = {.measure = plan.preview.insertAt + plan.preview.addedMeasures},
                     .before = detail::Seam::Place{.measure = plan.preview.insertAt}});
    plan.command = detail::strikeLostTies(
        song, std::make_unique<CommandGroup>(std::move(commandName), std::move(steps)),
        std::move(seams));
    return plan;
}

} // namespace

MeasureBatchPreview previewInsertMeasuresBatch(const Song& song, std::size_t anchorMeasure,
                                               MeasureInsertSide side, std::size_t count,
                                               std::size_t maxSongMeasures) {
    const std::size_t current = song.measureCount();
    if (count == 0 || count > kMaxMeasureBatchCount) {
        return makeErrorPreview(MeasureBatchStatus::InvalidCount, current, false,
                                "Measure count must be between 1 and " +
                                    std::to_string(kMaxMeasureBatchCount) + ".");
    }
    if ((current == 0 && anchorMeasure > 0) || (current > 0 && anchorMeasure >= current)) {
        return makeErrorPreview(MeasureBatchStatus::OutOfRange, current, false,
                                "Anchor measure is outside the song.");
    }
    if (count > maxSongMeasures || current > maxSongMeasures - count) {
        return makeErrorPreview(MeasureBatchStatus::ExceedsMeasureLimit, current, false,
                                "Inserting " + std::to_string(count) +
                                    " measure(s) would exceed the " +
                                    std::to_string(maxSongMeasures) + "-measure limit.");
    }
    if (!hasRoomForMeasures(song, count)) {
        return makeErrorPreview(MeasureBatchStatus::ExceedsMeasureLimit, current, false,
                                "The song cannot hold that many measures over all its staves.");
    }

    MeasureBatchPreview preview;
    preview.status = MeasureBatchStatus::Ready;
    preview.insertAt =
        (current == 0) ? 0
                       : (side == MeasureInsertSide::Before ? anchorMeasure : anchorMeasure + 1);
    preview.addedMeasures = count;
    preview.currentMeasureCount = current;
    preview.resultingMeasureCount = current + count;
    preview.isPhysicalCopy = false;
    preview.summary = "Insert " + std::to_string(count) + " empty measure(s) " +
                      std::string(nameOf(side)) + " measure " + std::to_string(anchorMeasure + 1) +
                      " (resulting total: " + std::to_string(preview.resultingMeasureCount) + ").";
    return preview;
}

MeasureBatchPlan planInsertMeasuresBatch(const Song& song, std::size_t anchorMeasure,
                                         MeasureInsertSide side, std::size_t count,
                                         std::size_t maxSongMeasures) {
    MeasureBatchPlan plan;
    plan.preview = previewInsertMeasuresBatch(song, anchorMeasure, side, count, maxSongMeasures);
    if (plan.preview.status != MeasureBatchStatus::Ready) {
        return plan;
    }
    plan.command = insertMeasures(song, plan.preview.insertAt, count);
    return plan;
}

MeasureBatchPreview previewRepeatSelectionMeasures(const Song& song, std::size_t firstMeasure,
                                                   std::size_t lastMeasure, std::size_t copyCount,
                                                   std::size_t maxSongMeasures) {
    const std::size_t current = song.measureCount();
    if (current == 0) {
        return makeErrorPreview(MeasureBatchStatus::EmptySong, current, true,
                                "Cannot duplicate measures in an empty song.");
    }
    if (copyCount == 0 || copyCount > kMaxMeasureBatchCount) {
        return makeErrorPreview(MeasureBatchStatus::InvalidCount, current, true,
                                "Copy count must be between 1 and " +
                                    std::to_string(kMaxMeasureBatchCount) + ".");
    }

    const std::size_t lo = std::min(firstMeasure, lastMeasure);
    const std::size_t hi = std::max(firstMeasure, lastMeasure);
    if (hi >= current) {
        return makeErrorPreview(MeasureBatchStatus::OutOfRange, current, true,
                                "Selected measures are outside the song.");
    }

    const std::size_t spanLen = hi - lo + 1;
    if (current > maxSongMeasures || copyCount > maxSongMeasures / spanLen ||
        spanLen * copyCount > maxSongMeasures - current) {
        return makeErrorPreview(MeasureBatchStatus::ExceedsMeasureLimit, current, true,
                                "Repeating the selection " + std::to_string(copyCount) +
                                    " time(s) would exceed the " + std::to_string(maxSongMeasures) +
                                    "-measure limit.");
    }

    const std::size_t added = spanLen * copyCount;
    if (!hasRoomForMeasures(song, added)) {
        return makeErrorPreview(MeasureBatchStatus::ExceedsMeasureLimit, current, true,
                                "The song cannot hold that many measures over all its staves.");
    }
    MeasureBatchPreview preview;
    preview.status = MeasureBatchStatus::Ready;
    preview.insertAt = hi + 1;
    preview.addedMeasures = added;
    preview.currentMeasureCount = current;
    preview.resultingMeasureCount = current + added;
    preview.isPhysicalCopy = true;
    preview.summary = "Insert " + std::to_string(added) + " physical copy measure(s) (" +
                      std::to_string(copyCount) + "x selection m." + std::to_string(lo + 1) +
                      "-m." + std::to_string(hi + 1) +
                      "; total: " + std::to_string(preview.resultingMeasureCount) + ").";
    return preview;
}

MeasureBatchPlan planRepeatSelectionMeasures(const Song& song, std::size_t firstMeasure,
                                             std::size_t lastMeasure, std::size_t copyCount,
                                             std::size_t maxSongMeasures) {
    return buildRepeatPlan(song, firstMeasure, lastMeasure, copyCount, maxSongMeasures,
                           "Repeat selection measures");
}

MeasureBatchPreview previewDuplicateLastMeasure(const Song& song, std::size_t copyCount,
                                                std::size_t maxSongMeasures) {
    if (song.measureCount() == 0) {
        return makeErrorPreview(MeasureBatchStatus::EmptySong, 0, true,
                                "Cannot duplicate the last measure of an empty song.");
    }
    const std::size_t last = song.measureCount() - 1;
    return previewRepeatSelectionMeasures(song, last, last, copyCount, maxSongMeasures);
}

MeasureBatchPlan planDuplicateLastMeasure(const Song& song, std::size_t copyCount,
                                          std::size_t maxSongMeasures) {
    if (song.measureCount() == 0) {
        MeasureBatchPlan plan;
        plan.preview = previewDuplicateLastMeasure(song, copyCount, maxSongMeasures);
        return plan;
    }
    const std::size_t last = song.measureCount() - 1;
    return buildRepeatPlan(song, last, last, copyCount, maxSongMeasures, "Duplicate last measure");
}

} // namespace ghostnote::core
