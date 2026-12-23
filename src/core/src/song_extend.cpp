// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song_extend.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <cstddef>

namespace ghostnote::core {

namespace {

bool indicesInBounds(const Song& song, const SongExtendContext& ctx) noexcept {
    if (song.measureCount() == 0 || ctx.track >= song.trackCount() ||
        ctx.voice >= Measure::kMaxVoices || ctx.measure >= song.measureCount()) {
        return false;
    }
    return ctx.staff < song.track(ctx.track).staffCount();
}

} // namespace

bool shouldShowAddMeasureTarget(const Song& song, const SongExtendContext& ctx) {
    if (!indicesInBounds(song, ctx) || !ctx.writeMode || ctx.playing || ctx.targetDismissed) {
        return false;
    }
    if (ctx.measure + 1 != song.measureCount() || !hasRoomForMeasures(song, 1)) {
        return false;
    }
    const TimeSignature& time = song.measureHeader(ctx.measure).timeSignature;
    const Voice& targetVoice =
        song.track(ctx.track).staff(ctx.staff).measure(ctx.measure).voices[ctx.voice];
    return voiceFill(targetVoice, time) == VoiceFill::Complete;
}

SongExtendPlan planExtendSongAtEnd(const Song& song, const SongExtendContext& ctx) {
    SongExtendPlan plan;
    plan.resultingMeasureCount = song.measureCount();

    if (!indicesInBounds(song, ctx)) {
        plan.outcome = SongExtendOutcome::OutOfRange;
        plan.message = "Target track, staff, measure or voice is out of range.";
        return plan;
    }
    if (ctx.playing) {
        plan.outcome = SongExtendOutcome::PlaybackActive;
        plan.message = "Song cannot extend automatically while playing.";
        return plan;
    }
    if (!ctx.writeMode) {
        plan.outcome = SongExtendOutcome::NotWriteMode;
        plan.message = "Switch to Write mode to extend the song at the final measure.";
        return plan;
    }
    if (ctx.measure + 1 != song.measureCount()) {
        plan.outcome = SongExtendOutcome::NotAtFinalMeasure;
        plan.message = "Caret is not in the final measure.";
        return plan;
    }

    const TimeSignature& time = song.measureHeader(ctx.measure).timeSignature;
    const Voice& targetVoice =
        song.track(ctx.track).staff(ctx.staff).measure(ctx.measure).voices[ctx.voice];
    const VoiceFill fill = voiceFill(targetVoice, time);
    if (fill == VoiceFill::Empty) {
        plan.outcome = SongExtendOutcome::FinalMeasureEmpty;
        plan.message = "Final measure is empty; write music before adding another measure.";
        return plan;
    }
    if (fill != VoiceFill::Complete) {
        plan.outcome = SongExtendOutcome::FinalMeasureIncomplete;
        plan.message = "Final measure is not yet filled.";
        return plan;
    }
    if (ctx.targetDismissed) {
        plan.outcome = SongExtendOutcome::TargetDismissed;
        plan.message = "Provisional Add measure target was dismissed.";
        return plan;
    }

    plan.showProvisionalTarget = true;

    if (ctx.trigger == SongExtendTrigger::KeyAutoRepeat) {
        plan.outcome = SongExtendOutcome::KeyHeldIgnored;
        plan.message = "Release and press Right once to append another measure.";
        return plan;
    }
    if (ctx.trigger == SongExtendTrigger::KeyAdvance && !ctx.preferenceEnabled) {
        plan.outcome = SongExtendOutcome::PreferenceDisabled;
        plan.message = "Right-advance extension preference is off; click the provisional target or "
                       "enable the preference.";
        return plan;
    }

    plan.command = insertMeasures(song, song.measureCount(), 1);
    plan.outcome = SongExtendOutcome::CanAppend;
    plan.resultingMeasureCount = song.measureCount() + 1;
    plan.message = "Append 1 continuation measure after the final bar.";
    return plan;
}

} // namespace ghostnote::core
