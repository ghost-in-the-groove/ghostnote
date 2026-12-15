// SPDX-License-Identifier: AGPL-3.0-or-later
#include "section_passage_model.hpp"

#include <QVariantMap>

namespace ghostnote::app {

namespace {

QString statusName(core::SectionPassageStatus status) {
    const std::string_view name = core::nameOf(status);
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

} // namespace

SectionPassageModel::SectionPassageModel(QObject* parent) : QObject(parent) {}

QVariantList SectionPassageModel::spansToVariantList(const std::vector<core::SectionSpan>& spans) {
    QVariantList list;
    list.reserve(static_cast<qsizetype>(spans.size()));
    for (const auto& span : spans) {
        QVariantMap map;
        map.insert(QStringLiteral("name"), QString::fromStdString(span.name));
        map.insert(QStringLiteral("startMeasure"), static_cast<int>(span.startMeasure));
        map.insert(QStringLiteral("endMeasure"), static_cast<int>(span.endMeasure));
        map.insert(QStringLiteral("measureCount"), static_cast<int>(span.measureCount()));
        list.append(map);
    }
    return list;
}

QVariantList SectionPassageModel::interiorBoundaries() const {
    return spansToVariantList(preview_.interiorBoundaries);
}

QVariantList SectionPassageModel::sections() const {
    return sections_;
}

void SectionPassageModel::openForSelection(const core::Song& song, int firstMeasure,
                                           int lastMeasure) {
    if (firstMeasure < 0 || lastMeasure < 0) {
        preview_ = core::SectionPassagePreview{};
        preview_.explanation = "Selected measures must be non-negative.";
        sections_ = spansToVariantList(core::songSectionSpans(song));
        draftName_.clear();
        lastError_ = QString::fromStdString(preview_.explanation);
        lastStatus_ = statusName(core::SectionPassageStatus::OutOfRange);
        emit stateChanged();
        emit draftChanged();
        return;
    }

    preview_ = core::previewSectionFromSelection(song, static_cast<std::size_t>(firstMeasure),
                                                 static_cast<std::size_t>(lastMeasure));
    sections_ = spansToVariantList(core::songSectionSpans(song));
    draftName_ = QString::fromStdString(preview_.existingBoundaryName);
    lastError_ = preview_.valid ? QString{} : QString::fromStdString(preview_.explanation);
    lastStatus_ = preview_.valid ? QStringLiteral("ready")
                                 : statusName(core::SectionPassageStatus::OutOfRange);
    emit stateChanged();
    emit draftChanged();
}

void SectionPassageModel::refreshFromSong(const core::Song& song) {
    if (!preview_.valid) {
        sections_ = spansToVariantList(core::songSectionSpans(song));
        emit stateChanged();
        return;
    }
    preview_ = core::previewSectionFromSelection(song, preview_.boundaryMeasure,
                                                 preview_.selectionEndMeasure);
    sections_ = spansToVariantList(core::songSectionSpans(song));
    emit stateChanged();
}

bool SectionPassageModel::applyTo(core::Document& document, const QString& name,
                                  bool confirmReplace) {
    if (!preview_.valid) {
        lastStatus_ = statusName(core::SectionPassageStatus::OutOfRange);
        lastError_ = QString::fromStdString(preview_.explanation);
        emit stateChanged();
        return false;
    }

    core::SectionPassageResult planned = core::planSectionFromSelection(
        document.song(), preview_.boundaryMeasure, preview_.selectionEndMeasure,
        name.toUtf8().toStdString(), confirmReplace);
    lastStatus_ = statusName(planned.status);

    if (planned.status != core::SectionPassageStatus::Applied || !planned.command) {
        preview_ = planned.preview;
        lastError_ = QString::fromStdString(planned.message);
        emit stateChanged();
        return false;
    }

    document.execute(std::move(planned.command));
    lastError_.clear();
    preview_ = core::previewSectionFromSelection(document.song(), preview_.boundaryMeasure,
                                                 preview_.selectionEndMeasure);
    sections_ = spansToVariantList(core::songSectionSpans(document.song()));
    draftName_ = QString::fromStdString(preview_.existingBoundaryName);
    emit stateChanged();
    emit draftChanged();
    return true;
}

void SectionPassageModel::setDraftName(const QString& name) {
    if (draftName_ == name) {
        return;
    }
    draftName_ = name;
    emit draftChanged();
}

void SectionPassageModel::cancel() {
    draftName_ = preview_.valid ? QString::fromStdString(preview_.existingBoundaryName) : QString{};
    lastError_.clear();
    lastStatus_ = QStringLiteral("cancelled");
    emit stateChanged();
    emit draftChanged();
}

} // namespace ghostnote::app
