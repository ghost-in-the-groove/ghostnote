// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_extend_model.hpp"

namespace ghostnote::app {

namespace {

QString outcomeString(core::SongExtendOutcome outcome) {
    const std::string_view name = core::nameOf(outcome);
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

core::SongExtendContext makeContext(int track, int staff, int measure, int voice, bool writeMode,
                                    bool playing, bool preferenceEnabled, bool dismissed,
                                    core::SongExtendTrigger trigger) {
    core::SongExtendContext ctx;
    ctx.preferenceEnabled = preferenceEnabled;
    ctx.writeMode = writeMode;
    ctx.playing = playing;
    ctx.targetDismissed = dismissed;
    ctx.track = static_cast<std::size_t>(track);
    ctx.staff = static_cast<std::size_t>(staff);
    ctx.measure = static_cast<std::size_t>(measure);
    ctx.voice = static_cast<std::size_t>(voice);
    ctx.trigger = trigger;
    return ctx;
}

} // namespace

SongExtendModel::SongExtendModel(QObject* parent) : QObject(parent) {}

void SongExtendModel::setExtendOnWriteAdvance(bool enabled) {
    if (extendOnWriteAdvance_ == enabled) {
        return;
    }
    extendOnWriteAdvance_ = enabled;
    emit preferenceChanged();
}

void SongExtendModel::dismissTarget() {
    if (targetDismissed_ && !showProvisionalTarget_) {
        return;
    }
    targetDismissed_ = true;
    showProvisionalTarget_ = false;
    lastOutcome_ = outcomeString(core::SongExtendOutcome::TargetDismissed);
    lastMessage_ = QStringLiteral("Provisional Add measure target dismissed.");
    emit targetChanged();
    emit stateChanged();
}

void SongExtendModel::resetDismissal() {
    if (!targetDismissed_) {
        return;
    }
    targetDismissed_ = false;
    emit targetChanged();
}

void SongExtendModel::updateTargetState(const core::Song& song, int track, int staff, int measure,
                                        int voice, bool writeMode, bool playing) {
    bool nextVisible = false;
    if (track >= 0 && staff >= 0 && measure >= 0 && voice >= 0) {
        const core::SongExtendContext ctx =
            makeContext(track, staff, measure, voice, writeMode, playing, extendOnWriteAdvance_,
                        targetDismissed_, core::SongExtendTrigger::KeyAdvance);
        nextVisible = core::shouldShowAddMeasureTarget(song, ctx);
    }
    if (showProvisionalTarget_ == nextVisible) {
        return;
    }
    showProvisionalTarget_ = nextVisible;
    emit targetChanged();
}

bool SongExtendModel::advanceRight(core::Document& document, int track, int staff, int measure,
                                   int voice, bool writeMode, bool playing, bool isAutoRepeat) {
    return runExtend(document, track, staff, measure, voice, writeMode, playing,
                     isAutoRepeat ? core::SongExtendTrigger::KeyAutoRepeat
                                  : core::SongExtendTrigger::KeyAdvance);
}

bool SongExtendModel::clickProvisionalTarget(core::Document& document, int track, int staff,
                                             int measure, int voice, bool writeMode, bool playing) {
    return runExtend(document, track, staff, measure, voice, writeMode, playing,
                     core::SongExtendTrigger::ProvisionalTargetClick);
}

bool SongExtendModel::runExtend(core::Document& document, int track, int staff, int measure,
                                int voice, bool writeMode, bool playing,
                                core::SongExtendTrigger trigger) {
    if (track < 0 || staff < 0 || measure < 0 || voice < 0) {
        lastOutcome_ = outcomeString(core::SongExtendOutcome::OutOfRange);
        lastMessage_ = QStringLiteral("Negative track, staff, measure or voice index.");
        showProvisionalTarget_ = false;
        emit targetChanged();
        emit stateChanged();
        return false;
    }

    const core::SongExtendContext ctx =
        makeContext(track, staff, measure, voice, writeMode, playing, extendOnWriteAdvance_,
                    targetDismissed_, trigger);
    core::SongExtendPlan planned = core::planExtendSongAtEnd(document.song(), ctx);
    lastOutcome_ = outcomeString(planned.outcome);
    lastMessage_ = QString::fromStdString(planned.message);

    if (planned.outcome != core::SongExtendOutcome::CanAppend || !planned.command) {
        if (showProvisionalTarget_ != planned.showProvisionalTarget) {
            showProvisionalTarget_ = planned.showProvisionalTarget;
            emit targetChanged();
        }
        emit stateChanged();
        return false;
    }

    document.execute(std::move(planned.command));
    // Re-evaluate against the new final measure (which is empty), hiding the target cleanly.
    const core::SongExtendContext afterCtx =
        makeContext(track, staff, measure, voice, writeMode, playing, extendOnWriteAdvance_,
                    targetDismissed_, trigger);
    const bool afterVisible = core::shouldShowAddMeasureTarget(document.song(), afterCtx);
    if (showProvisionalTarget_ != afterVisible) {
        showProvisionalTarget_ = afterVisible;
        emit targetChanged();
    }
    emit stateChanged();
    return true;
}

} // namespace ghostnote::app
