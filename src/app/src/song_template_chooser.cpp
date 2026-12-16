// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_template_chooser.hpp"

#include <QStringList>

namespace ghostnote::app {

namespace {

QVariantMap summaryToMap(const core::BuiltInTemplateSummary& summary) {
    QStringList tracks;
    tracks.reserve(static_cast<qsizetype>(summary.trackNames.size()));
    for (const std::string& trackName : summary.trackNames) {
        tracks.append(QString::fromStdString(trackName));
    }

    QVariantList sections;
    sections.reserve(static_cast<qsizetype>(summary.sections.size()));
    for (const auto& sec : summary.sections) {
        QVariantMap secMap;
        secMap.insert(QStringLiteral("name"), QString::fromStdString(sec.name));
        secMap.insert(QStringLiteral("startMeasure"), static_cast<int>(sec.startMeasure));
        secMap.insert(QStringLiteral("measureCount"), static_cast<int>(sec.measureCount));
        sections.append(secMap);
    }

    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::fromStdString(summary.id));
    map.insert(QStringLiteral("name"), QString::fromStdString(summary.name));
    map.insert(QStringLiteral("description"), QString::fromStdString(summary.description));
    map.insert(QStringLiteral("trackNames"), tracks);
    map.insert(QStringLiteral("trackCount"), static_cast<int>(summary.trackCount));
    map.insert(QStringLiteral("measureCount"), static_cast<int>(summary.measureCount));
    map.insert(QStringLiteral("timeSignature"), QString::fromStdString(summary.timeSignature));
    map.insert(QStringLiteral("keySignature"), QString::fromStdString(summary.keySignature));
    map.insert(QStringLiteral("tempoBpm"), summary.tempoBpm);
    map.insert(QStringLiteral("sections"), sections);
    return map;
}

} // namespace

SongTemplateChooser::SongTemplateChooser(QObject* parent) : QObject(parent) {}

QVariantList SongTemplateChooser::templates() const {
    const auto summaries = core::builtInSongTemplateSummaries();
    QVariantList list;
    list.reserve(static_cast<qsizetype>(summaries.size()));
    for (const auto& summary : summaries) {
        list.append(summaryToMap(summary));
    }
    return list;
}

void SongTemplateChooser::setSelectedTemplateId(const QString& id) {
    if (selectedTemplateId_ == id) {
        return;
    }
    selectedTemplateId_ = id;
    emit selectionChanged();
}

QVariantMap SongTemplateChooser::selectedSummary() const {
    return previewTemplate(selectedTemplateId_);
}

core::Song SongTemplateChooser::createBlankSong() const {
    if (const std::optional<core::Song> blank =
            core::createSongFromBuiltInTemplate("blank-score")) {
        return *blank;
    }
    core::Song fallback;
    fallback.appendMeasures(8);
    return fallback;
}

std::optional<core::Song> SongTemplateChooser::createSong(const QString& templateId) const {
    return core::createSongFromBuiltInTemplate(templateId.toUtf8().toStdString());
}

QVariantMap SongTemplateChooser::previewTemplate(const QString& templateId) const {
    const std::optional<core::SongTemplate> tmpl =
        core::builtInSongTemplate(templateId.toUtf8().toStdString());
    if (!tmpl) {
        return {};
    }
    return summaryToMap(core::summarizeSongTemplate(*tmpl));
}

QVariantMap SongTemplateChooser::instantiateSummary(const QString& templateId) {
    const std::optional<core::Song> created = createSong(templateId);
    if (!created) {
        lastError_ = QStringLiteral("Unknown built-in template '%1'.").arg(templateId);
        emit errorChanged();
        QVariantMap failed;
        failed.insert(QStringLiteral("ok"), false);
        return failed;
    }

    if (!lastError_.isEmpty()) {
        lastError_.clear();
        emit errorChanged();
    }

    QVariantList staves;
    for (std::size_t t = 0; t < created->trackCount(); ++t) {
        const core::Track& track = created->track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const core::Staff& staff = track.staff(s);
            QVariantMap staffMap;
            staffMap.insert(QStringLiteral("trackIndex"), static_cast<int>(t));
            staffMap.insert(QStringLiteral("staffIndex"), static_cast<int>(s));
            staffMap.insert(QStringLiteral("trackName"), QString::fromStdString(track.name()));
            staffMap.insert(QStringLiteral("kind"),
                            QString::fromUtf8(core::nameOf(track.instrument().kind).data(),
                                              static_cast<qsizetype>(
                                                  core::nameOf(track.instrument().kind).size())));
            staffMap.insert(
                QStringLiteral("clef"),
                QString::fromUtf8(core::nameOf(staff.clef()).data(),
                                  static_cast<qsizetype>(core::nameOf(staff.clef()).size())));
            staffMap.insert(QStringLiteral("fretted"), staff.isFretted());
            staffMap.insert(QStringLiteral("stringCount"),
                            staff.tuning() ? staff.tuning()->stringCount() : 0);
            staffMap.insert(QStringLiteral("tuning"),
                            staff.tuning() ? QString::fromStdString(staff.tuning()->toString())
                                           : QString{});
            staves.append(staffMap);
        }
    }

    QVariantMap out;
    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("templateId"), templateId);
    out.insert(QStringLiteral("hasSourcePath"), false);
    out.insert(QStringLiteral("firstCaretTrack"), 0);
    out.insert(QStringLiteral("firstCaretStaff"), 0);
    out.insert(QStringLiteral("firstCaretMeasure"), 0);
    out.insert(QStringLiteral("trackCount"), static_cast<int>(created->trackCount()));
    out.insert(QStringLiteral("measureCount"), static_cast<int>(created->measureCount()));
    out.insert(QStringLiteral("staves"), staves);
    return out;
}

} // namespace ghostnote::app
