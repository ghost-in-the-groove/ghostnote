// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/validation.hpp>
#include <ghostnote/core/voice_gap_fill.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {

VoiceGapFillPreview previewVoiceGapFill(const Song& song, std::size_t track, std::size_t staff,
                                        std::size_t measure, std::size_t voice,
                                        bool appendNextMeasureOnFinal) {
    VoiceGapFillPreview preview;

    if (track >= song.trackCount()) {
        return preview;
    }
    const Track& targetTrack = song.track(track);
    if (staff >= targetTrack.staffCount()) {
        return preview;
    }
    if (measure >= song.measureCount() || voice >= Measure::kMaxVoices) {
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
        return preview;
    case VoiceFill::Complete:
        preview.status = VoiceGapFillStatus::AlreadyComplete;
        return preview;
    case VoiceFill::Overfull:
        preview.status = VoiceGapFillStatus::Overfull;
        return preview;
    case VoiceFill::Incomplete:
        break;
    }

    const std::optional<std::vector<Duration>> needed = restsToFill(targetVoice, time);
    if (!needed) {
        preview.status = VoiceGapFillStatus::UnfillableGap;
        return preview;
    }

    preview.status = VoiceGapFillStatus::CanFill;
    preview.rests = *needed;
    preview.willAppendMeasure =
        appendNextMeasureOnFinal && preview.isFinalMeasure && hasRoomForMeasures(song, 1);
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

} // namespace ghostnote::core
