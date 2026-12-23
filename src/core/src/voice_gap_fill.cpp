// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/validation.hpp>
#include <ghostnote/core/voice_gap_fill.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

std::string formatRestList(const std::vector<Duration>& rests) {
    std::string out;
    for (std::size_t i = 0; i < rests.size(); ++i) {
        if (i > 0) {
            out.append(", ");
        }
        out.append(rests[i].toString());
    }
    return out;
}

} // namespace

VoiceGapFillPreview previewVoiceGapFill(const Song& song, std::size_t track, std::size_t staff,
                                        std::size_t measure, std::size_t voice,
                                        bool appendNextMeasureOnFinal) {
    VoiceGapFillPreview preview;
    preview.track = track;
    preview.staff = staff;
    preview.measure = measure;
    preview.voice = voice;

    if (track >= song.trackCount()) {
        preview.summary = "Target track is out of range.";
        return preview;
    }
    const Track& targetTrack = song.track(track);
    if (staff >= targetTrack.staffCount()) {
        preview.summary = "Target staff is out of range.";
        return preview;
    }
    if (measure >= song.measureCount() || voice >= Measure::kMaxVoices) {
        preview.summary = "Target measure or voice is out of range.";
        return preview;
    }

    const TimeSignature& time = song.measureHeader(measure).timeSignature;
    const Voice& targetVoice = targetTrack.staff(staff).measure(measure).voices[voice];
    preview.isFinalMeasure = (measure + 1 == song.measureCount());

    const VoiceFill fill = voiceFill(targetVoice, time);
    preview.gap = voiceGap(targetVoice, time);

    switch (fill) {
    case VoiceFill::Empty:
        preview.status = VoiceGapFillStatus::EmptyMeasureRest;
        preview.summary = "Voice " + std::to_string(voice + 1) +
                          " is an empty measure rest; nothing to complete.";
        return preview;
    case VoiceFill::Complete:
        preview.status = VoiceGapFillStatus::AlreadyComplete;
        preview.summary = "Voice " + std::to_string(voice + 1) + " already fills the measure.";
        return preview;
    case VoiceFill::Overfull:
        preview.status = VoiceGapFillStatus::Overfull;
        preview.summary = "Voice " + std::to_string(voice + 1) + " overflows its measure by " +
                          (-preview.gap).toString() + ".";
        return preview;
    case VoiceFill::Incomplete:
        break;
    }

    const std::optional<std::vector<Duration>> needed = restsToFill(targetVoice, time);
    if (!needed) {
        preview.status = VoiceGapFillStatus::UnfillableGap;
        preview.summary = "Remaining gap (" + preview.gap.toString() + ") in voice " +
                          std::to_string(voice + 1) +
                          " cannot be represented with standard or tuplet rests.";
        return preview;
    }

    preview.status = VoiceGapFillStatus::CanFill;
    preview.rests = *needed;
    preview.willAppendMeasure =
        appendNextMeasureOnFinal && preview.isFinalMeasure && hasRoomForMeasures(song, 1);
    preview.summary = "Fill voice " + std::to_string(voice + 1) + " gap (" +
                      preview.gap.toString() + ") with rests [" + formatRestList(preview.rests) +
                      "]";
    if (preview.willAppendMeasure) {
        preview.summary.append(" and append 1 new measure after the final bar");
    }
    preview.summary.push_back('.');
    return preview;
}

VoiceGapFillPlan planVoiceGapFill(const Song& song, std::size_t track, std::size_t staff,
                                  std::size_t measure, std::size_t voice,
                                  bool appendNextMeasureOnFinal) {
    VoiceGapFillPlan plan;
    plan.preview =
        previewVoiceGapFill(song, track, staff, measure, voice, appendNextMeasureOnFinal);
    if (plan.preview.status != VoiceGapFillStatus::CanFill) {
        return plan;
    }

    const TimeSignature& time = song.measureHeader(measure).timeSignature;
    Measure updatedMeasure = song.track(track).staff(staff).measure(measure);
    if (!fillWithRests(updatedMeasure.voices[voice], time)) {
        plan.preview.status = VoiceGapFillStatus::UnfillableGap;
        return plan;
    }

    auto replaceCmd = std::make_unique<ReplaceMeasure>(
        track, staff, measure, std::move(updatedMeasure), std::string("Fill voice gap with rests"));

    if (plan.preview.willAppendMeasure) {
        std::vector<std::unique_ptr<Command>> steps;
        steps.push_back(std::move(replaceCmd));
        std::unique_ptr<Command> appendCmd = insertMeasures(song, song.measureCount(), 1);
        if (appendCmd) {
            steps.push_back(std::move(appendCmd));
        }
        plan.command = std::make_unique<CommandGroup>(
            std::string("Fill voice gap and append measure"), std::move(steps));
    } else {
        plan.command = std::move(replaceCmd);
    }

    return plan;
}

VoiceGapFillPlan planDeliberateAdvanceFill(const Song& song, std::size_t track, std::size_t staff,
                                           std::size_t measure, std::size_t voice,
                                           bool autoFillOnWriteAdvance, bool writeMode,
                                           bool appendOnFinalMeasure) {
    if (!writeMode || !autoFillOnWriteAdvance) {
        VoiceGapFillPlan passive;
        passive.preview =
            previewVoiceGapFill(song, track, staff, measure, voice, appendOnFinalMeasure);
        return passive;
    }
    return planVoiceGapFill(song, track, staff, measure, voice, appendOnFinalMeasure);
}

} // namespace ghostnote::core
