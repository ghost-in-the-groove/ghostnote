// SPDX-License-Identifier: AGPL-3.0-or-later
#include "voice_gap_fill_model.hpp"

namespace ghostnote::app {

namespace {

bool indicesValid(int track, int staff, int measure, int voice) noexcept {
    return track >= 0 && staff >= 0 && measure >= 0 && voice >= 0;
}

core::VoiceGapFillPreview outOfRangePreview(const char* message) {
    core::VoiceGapFillPreview out;
    out.status = core::VoiceGapFillStatus::OutOfRange;
    out.summary = message;
    return out;
}

} // namespace

VoiceGapFillModel::VoiceGapFillModel(QObject* parent) : QObject(parent) {}

void VoiceGapFillModel::setAutoFillOnWriteAdvance(bool enabled) {
    if (autoFillOnWriteAdvance_ == enabled) {
        return;
    }
    autoFillOnWriteAdvance_ = enabled;
    emit settingsChanged();
}

QString VoiceGapFillModel::status() const {
    const std::string_view name = core::nameOf(preview_.status);
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

QStringList VoiceGapFillModel::restDurations() const {
    QStringList out;
    out.reserve(static_cast<qsizetype>(preview_.rests.size()));
    for (const core::Duration& rest : preview_.rests) {
        out.append(QString::fromStdString(rest.toString()));
    }
    return out;
}

void VoiceGapFillModel::inspectGapMarker(const core::Song& song, int track, int staff, int measure,
                                         int voice, bool appendOnFinalMeasure) {
    if (!indicesValid(track, staff, measure, voice)) {
        setPreview(outOfRangePreview("Negative track, staff, measure or voice index."));
        return;
    }
    setPreview(core::previewVoiceGapFill(
        song, static_cast<std::size_t>(track), static_cast<std::size_t>(staff),
        static_cast<std::size_t>(measure), static_cast<std::size_t>(voice), appendOnFinalMeasure));
}

bool VoiceGapFillModel::fillGapMarker(core::Document& document, int track, int staff, int measure,
                                      int voice, bool appendOnFinalMeasure) {
    if (!indicesValid(track, staff, measure, voice)) {
        setPreview(outOfRangePreview("Negative track, staff, measure or voice index."));
        return false;
    }
    core::VoiceGapFillPlan planned = core::planVoiceGapFill(
        document.song(), static_cast<std::size_t>(track), static_cast<std::size_t>(staff),
        static_cast<std::size_t>(measure), static_cast<std::size_t>(voice), appendOnFinalMeasure);
    setPreview(planned.preview);
    if (!planned.command) {
        return false;
    }
    document.execute(std::move(planned.command));
    setPreview(core::previewVoiceGapFill(
        document.song(), static_cast<std::size_t>(track), static_cast<std::size_t>(staff),
        static_cast<std::size_t>(measure), static_cast<std::size_t>(voice), appendOnFinalMeasure));
    return true;
}

bool VoiceGapFillModel::onDeliberateAdvance(core::Document& document, int track, int staff,
                                            int measure, int voice, bool writeMode,
                                            bool appendOnFinalMeasure) {
    if (!indicesValid(track, staff, measure, voice)) {
        setPreview(outOfRangePreview("Negative track, staff, measure or voice index."));
        return false;
    }
    core::VoiceGapFillPlan planned = core::planDeliberateAdvanceFill(
        document.song(), static_cast<std::size_t>(track), static_cast<std::size_t>(staff),
        static_cast<std::size_t>(measure), static_cast<std::size_t>(voice), autoFillOnWriteAdvance_,
        writeMode, appendOnFinalMeasure);
    setPreview(planned.preview);
    if (!planned.command) {
        return false;
    }
    document.execute(std::move(planned.command));
    setPreview(core::previewVoiceGapFill(
        document.song(), static_cast<std::size_t>(track), static_cast<std::size_t>(staff),
        static_cast<std::size_t>(measure), static_cast<std::size_t>(voice), appendOnFinalMeasure));
    return true;
}

void VoiceGapFillModel::setPreview(core::VoiceGapFillPreview next) {
    if (preview_ == next) {
        return;
    }
    preview_ = std::move(next);
    emit previewChanged();
}

} // namespace ghostnote::app
