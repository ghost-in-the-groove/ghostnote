// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_template_chooser.hpp"

#include <ghostnote/core/ascii.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/personal_library_store.hpp>
#include <ghostnote/io/result.hpp>

#include "failure_text.hpp"
#include "score_common.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>
#include <QStringList>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

// The words of the templates that come with core (song_templates.cpp): their
// names and descriptions and those of their tracks and sections.
constexpr const char* kTemplateWords[] = {
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Blank Score"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Single blank electric guitar score in 4/4, C major."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Electric Guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Solo Guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Acoustic steel-string guitar with Intro, Verse and Chorus."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Classical Guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Nylon-string guitar in 3/4 with Exposition and Development."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Guitar and Voice"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Lead vocal staff paired with acoustic guitar accompaniment."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Voice"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Acoustic Guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Bass"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Four-string electric bass in E minor with two groove sections."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Piano"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Grand staff piano score with Theme A and Theme B."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Guitar Duo"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Lead electric guitar and rhythm acoustic guitar in D major."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Lead Guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Rhythm Guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Rock Band"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Lead and rhythm guitars, bass and drums with verse/chorus/bridge form."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Drums"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Metal Band"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Drop-D twin guitars, 5-string bass and drums in D minor."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Jazz Trio"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates",
                      "Piano, upright bass and drums with eighth-note swing feel."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Upright Bass"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "String Quartet"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Two violins, viola and cello in G major."),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Violin I"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Violin II"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Viola"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Cello"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Intro"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Verse"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Chorus"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Outro"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Bridge"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Exposition"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Development"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Recapitulation"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Groove A"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Groove B"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Theme A"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Theme B"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Main Riff"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Breakdown"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Head A"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Head A2"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Bridge B"),
    QT_TRANSLATE_NOOP("ghostnote::app::SongTemplates", "Head A3"),
};

// A built-in template of core's in the interface's language, as the window
// shows it and as a song is made from it; none for another id.
std::optional<core::SongTemplate> builtInTemplate(std::string_view id) {
    std::optional<core::SongTemplate> tmpl = core::builtInSongTemplate(id);
    if (!tmpl) {
        return tmpl;
    }
    const auto translated = [](const std::string& text) {
        return text.empty()
                   ? text
                   : QCoreApplication::translate("ghostnote::app::SongTemplates", text.c_str())
                         .toStdString();
    };
    tmpl->name = translated(tmpl->name);
    tmpl->description = translated(tmpl->description);
    for (std::size_t t = 0; t < tmpl->song.trackCount(); ++t) {
        core::Track& track = tmpl->song.track(t);
        track.setName(translated(track.name()));
    }
    for (std::size_t m = 0; m < tmpl->song.measureCount(); ++m) {
        std::string& section = tmpl->song.measureHeader(m).section;
        section = translated(section);
    }
    return tmpl;
}

// Whether the window shows a built-in template by this name: core reserves
// their names in English, and the list has them in the interface's language.
bool namesBuiltIn(const QString& name) {
    const std::string wanted = name.trimmed().toStdString();
    return std::ranges::any_of(core::builtInSongTemplateIds(), [&wanted](std::string_view id) {
        return core::equalsIgnoringAsciiCase(builtInTemplate(id)->name, wanted);
    });
}

QString toQString(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QStringList toQStringList(const std::vector<std::string>& items) {
    QStringList out;
    out.reserve(static_cast<qsizetype>(items.size()));
    for (const std::string& item : items) {
        out.append(QString::fromStdString(item));
    }
    return out;
}

QVariantMap optionsToMap(const core::SongTemplateOptions& options) {
    QVariantMap map;
    map.insert(QStringLiteral("ensemble"), options.includeEnsemble);
    map.insert(QStringLiteral("scoreSetup"), options.includeScoreSetup);
    map.insert(QStringLiteral("structure"), options.includeStructure);
    map.insert(QStringLiteral("sound"), options.includeSound);
    map.insert(QStringLiteral("music"), options.includeMusic);
    return map;
}

QVariantMap viewHintsToMap(const core::TemplateViewHints& hints) {
    QVariantMap map;
    map.insert(QStringLiteral("viewMode"), hints.viewMode == core::TemplateViewMode::Continuous
                                               ? QStringLiteral("continuous")
                                               : QStringLiteral("page"));
    map.insert(QStringLiteral("readingDirection"),
               hints.readingDirection == core::TemplateReadingDirection::Horizontal
                   ? QStringLiteral("horizontal")
                   : QStringLiteral("vertical"));
    map.insert(QStringLiteral("showNotation"), hints.showNotation);
    map.insert(QStringLiteral("showTablature"), hints.showTablature);
    return map;
}

// Each sound `missing` said once in the interface's language, in place of the
// line core leaves for it.
void wordMissingSounds(QStringList& warnings, const std::vector<std::string>& missing) {
    for (const std::string& sound : missing) {
        const QString name = QString::fromStdString(sound);
        warnings.removeAll(QStringLiteral("Missing optional sound: %1").arg(name));
        const QString line = SongTemplateChooser::tr("Missing optional sound: %1").arg(name);
        if (!warnings.contains(line)) {
            warnings.append(line);
        }
    }
}

QVariantMap summaryToMap(const core::BuiltInTemplateSummary& summary,
                         const std::vector<std::string>& warnings = {}) {
    QStringList tracks = toQStringList(summary.trackNames);

    QVariantList sections;
    sections.reserve(static_cast<qsizetype>(summary.sections.size()));
    for (const auto& sec : summary.sections) {
        QVariantMap secMap;
        secMap.insert(QStringLiteral("name"), QString::fromStdString(sec.name));
        secMap.insert(QStringLiteral("startMeasure"), static_cast<int>(sec.startMeasure));
        secMap.insert(QStringLiteral("measureCount"), static_cast<int>(sec.measureCount));
        sections.append(secMap);
    }

    QStringList missingSounds = toQStringList(summary.missingSounds);
    QStringList warningList = toQStringList(warnings);
    wordMissingSounds(warningList, summary.missingSounds);

    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::fromStdString(summary.id));
    map.insert(QStringLiteral("name"), QString::fromStdString(summary.name));
    map.insert(QStringLiteral("description"), QString::fromStdString(summary.description));
    map.insert(QStringLiteral("trackNames"), tracks);
    map.insert(QStringLiteral("trackCount"), static_cast<int>(summary.trackCount));
    map.insert(QStringLiteral("measureCount"), static_cast<int>(summary.measureCount));
    map.insert(QStringLiteral("timeSignature"), QString::fromStdString(summary.timeSignature));
    map.insert(QStringLiteral("keySignature"), keyName(summary.keySignature));
    map.insert(QStringLiteral("tempoBpm"), summary.tempoBpm);
    map.insert(QStringLiteral("sections"), sections);
    map.insert(QStringLiteral("builtIn"), summary.builtIn);
    map.insert(QStringLiteral("included"), optionsToMap(summary.included));
    map.insert(QStringLiteral("viewHints"), viewHintsToMap(summary.viewHints));
    map.insert(QStringLiteral("missingSounds"), missingSounds);
    map.insert(QStringLiteral("warnings"), warningList);
    map.insert(QStringLiteral("hasWarnings"), !warningList.isEmpty());
    return map;
}

io::FormatProblem problemOf(io::TemplateFileProblemKind kind) {
    switch (kind) {
    case io::TemplateFileProblemKind::UnsupportedVersion:
        return io::FormatProblem::Newer;
    case io::TemplateFileProblemKind::IoError:
        return io::FormatProblem::Unreadable;
    case io::TemplateFileProblemKind::DamagedData:
    case io::TemplateFileProblemKind::None:
        break;
    }
    return io::FormatProblem::Damaged;
}

QString issueKindName(io::TemplateFileProblemKind kind) {
    switch (kind) {
    case io::TemplateFileProblemKind::UnsupportedVersion:
        return QStringLiteral("unsupported-version");
    case io::TemplateFileProblemKind::DamagedData:
        return QStringLiteral("damaged-data");
    case io::TemplateFileProblemKind::IoError:
        return QStringLiteral("io-error");
    case io::TemplateFileProblemKind::None:
        return QStringLiteral("none");
    }
    return QStringLiteral("unknown");
}

core::SongTemplateOptions makeTemplateOptions(bool includeEnsemble, bool includeScoreSetup,
                                              bool includeStructure, bool includeSound,
                                              bool includeMusic) noexcept {
    return core::SongTemplateOptions{
        .includeEnsemble = includeEnsemble,
        .includeScoreSetup = includeScoreSetup,
        .includeStructure = includeStructure,
        .includeSound = includeSound,
        .includeMusic = includeMusic,
    };
}

} // namespace

std::span<const char* const> builtInTemplateWords() {
    return kTemplateWords;
}

SongTemplateChooser::SongTemplateChooser(QObject* parent) : QObject(parent) {}

void SongTemplateChooser::setRemember(bool remember) {
    if (remember_ == remember) {
        return;
    }
    remember_ = remember;
    emit rememberChanged();
    if (persistenceEnabled()) {
        reload();
    }
}

void SongTemplateChooser::setStorageDirectory(const QString& directory) {
    if (storageDirectory_ == directory) {
        return;
    }
    storageDirectory_ = directory;
    emit storageDirectoryChanged();
    if (persistenceEnabled()) {
        reload();
    }
}

QVariantList SongTemplateChooser::templates() const {
    QVariantList list = builtInTemplates();
    list.append(personalTemplates());
    return list;
}

QVariantList SongTemplateChooser::builtInTemplates() const {
    const std::span<const std::string_view> ids = core::builtInSongTemplateIds();
    QVariantList list;
    list.reserve(static_cast<qsizetype>(ids.size()));
    for (const std::string_view id : ids) {
        list.append(summaryToMap(core::summarizeSongTemplate(*builtInTemplate(id))));
    }
    return list;
}

QVariantList SongTemplateChooser::personalTemplates() const {
    const auto personal = library_.personalTemplates();
    QVariantList list;
    list.reserve(static_cast<qsizetype>(personal.size()));
    for (const auto& entry : personal) {
        auto summary = core::summarizeSongTemplate(entry.tmpl);
        summary.builtIn = false;
        list.append(summaryToMap(summary, entry.warnings));
    }
    return list;
}

QVariantList SongTemplateChooser::templateIssues() const {
    QVariantList list;
    list.reserve(static_cast<qsizetype>(issues_.size()));
    for (const io::TemplateFileProblem& issue : issues_) {
        QVariantMap map;
        map.insert(QStringLiteral("fileName"), QString::fromStdString(issue.fileName));
        map.insert(QStringLiteral("path"), toQString(files::utf8(issue.path)));
        map.insert(QStringLiteral("kind"), issueKindName(issue.kind));
        map.insert(QStringLiteral("message"),
                   failureText(io::FormatError{issue.message, problemOf(issue.kind)}));
        list.append(map);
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
    if (const std::optional<core::Song> blank = createSong(QStringLiteral("blank-score"))) {
        return *blank;
    }
    core::Song fallback;
    fallback.appendMeasures(8);
    return fallback;
}

std::optional<core::Song> SongTemplateChooser::createSong(const QString& templateId) const {
    const std::string id = templateId.toUtf8().toStdString();
    if (const std::optional<core::SongTemplate> builtIn = builtInTemplate(id)) {
        return core::instantiateSongTemplate(*builtIn);
    }
    return library_.instantiate(id);
}

QVariantMap SongTemplateChooser::previewFromSong(const core::Song& source,
                                                 const core::SongTemplateOptions& options,
                                                 const core::TemplateViewHints& viewHints,
                                                 const QString& name,
                                                 const QString& description) const {
    const core::SongTemplate extracted =
        core::extractSongTemplate(source, options, viewHints, name.toUtf8().toStdString(),
                                  description.toUtf8().toStdString());
    core::BuiltInTemplateSummary summary = core::summarizeSongTemplate(extracted);
    summary.builtIn = false;
    return summaryToMap(summary);
}

bool SongTemplateChooser::savePersonalTemplateFromSong(
    const core::Song& source, const QString& name, const core::SongTemplateOptions& options,
    const core::TemplateViewHints& viewHints, const QString& description, bool confirmReplace) {
    if (refusesName(name)) {
        return false;
    }
    core::PersonalTemplateLibrary candidate = library_;
    const core::PersonalTemplateOperationResult op =
        candidate.saveFromSong(source, name.toUtf8().toStdString(), options, viewHints,
                               description.toUtf8().toStdString(), confirmReplace);
    return commitSave(std::move(candidate), op);
}

bool SongTemplateChooser::replacePersonalTemplateFromSong(
    const QString& id, const core::Song& source, const core::SongTemplateOptions& options,
    const core::TemplateViewHints& viewHints, const QString& description, bool confirmReplace) {
    core::PersonalTemplateLibrary candidate = library_;
    const core::PersonalTemplateOperationResult op =
        candidate.replaceFromSong(id.toUtf8().toStdString(), source, options, viewHints,
                                  description.toUtf8().toStdString(), confirmReplace);
    return commitSave(std::move(candidate), op);
}

void SongTemplateChooser::setAtomicWriterForTesting(io::AtomicTemplateWriter writer) {
    atomicWriter_ = std::move(writer);
}

QString SongTemplateChooser::sourceSongTitle() const {
    if (!sourceSong_) {
        return {};
    }
    return QString::fromStdString(sourceSong_->song.info().title);
}

void SongTemplateChooser::setSourceSong(core::Song source, core::TemplateViewHints viewHints) {
    sourceSong_.emplace(
        SourceSongSnapshot{.song = std::move(source), .viewHints = std::move(viewHints)});
    emit sourceSongChanged();
}

void SongTemplateChooser::clearSourceSong() {
    if (!sourceSong_) {
        return;
    }
    sourceSong_.reset();
    emit sourceSongChanged();
}

QVariantMap SongTemplateChooser::previewSourceSong(bool includeEnsemble, bool includeScoreSetup,
                                                   bool includeStructure, bool includeSound,
                                                   bool includeMusic, const QString& name,
                                                   const QString& description) const {
    if (!sourceSong_) {
        return {};
    }
    const core::SongTemplateOptions options = makeTemplateOptions(
        includeEnsemble, includeScoreSetup, includeStructure, includeSound, includeMusic);
    return previewFromSong(sourceSong_->song, options, sourceSong_->viewHints, name, description);
}

bool SongTemplateChooser::saveSourceSong(const QString& name, bool includeEnsemble,
                                         bool includeScoreSetup, bool includeStructure,
                                         bool includeSound, bool includeMusic,
                                         const QString& description, bool confirmReplace) {
    if (!sourceSong_) {
        setFeedback(tr("Open a song first to save it as a template."), {});
        return false;
    }
    const core::SongTemplateOptions options = makeTemplateOptions(
        includeEnsemble, includeScoreSetup, includeStructure, includeSound, includeMusic);
    return savePersonalTemplateFromSong(sourceSong_->song, name, options, sourceSong_->viewHints,
                                        description, confirmReplace);
}

bool SongTemplateChooser::replaceFromSourceSong(const QString& id, bool includeEnsemble,
                                                bool includeScoreSetup, bool includeStructure,
                                                bool includeSound, bool includeMusic,
                                                const QString& description, bool confirmReplace) {
    if (!sourceSong_) {
        setFeedback(tr("Open a song first to replace a personal template."), {});
        return false;
    }
    const core::SongTemplateOptions options = makeTemplateOptions(
        includeEnsemble, includeScoreSetup, includeStructure, includeSound, includeMusic);
    return replacePersonalTemplateFromSong(id, sourceSong_->song, options, sourceSong_->viewHints,
                                           description, confirmReplace);
}

bool SongTemplateChooser::reload() {
    const std::filesystem::path dir = resolvedStorageDirectory();
    if (dir.empty()) {
        library_.clear();
        filePaths_.clear();
        issues_.clear();
        setFeedback({}, {});
        emit templatesChanged();
        emit selectionChanged();
        return true;
    }

    const io::PersonalTemplateDirectoryLoad loaded = io::loadPersonalTemplatesDirectory(dir);
    if (!loaded.ok) {
        setFeedback(failureText(Attempt::ReadFile, loaded.error), {});
        return false;
    }

    core::PersonalTemplateLibrary nextLib;
    std::unordered_map<std::string, std::filesystem::path> nextPaths;
    std::vector<io::TemplateFileProblem> nextIssues = loaded.problems;

    for (const io::PersonalTemplateFileEntry& entry : loaded.templates) {
        if (std::optional<std::string> refused =
                nextLib.addLoadedEntry(entry.tmpl, entry.warnings)) {
            nextIssues.push_back(io::TemplateFileProblem{
                .path = entry.path,
                .fileName = files::utf8(entry.path.filename()),
                .kind = io::TemplateFileProblemKind::DamagedData,
                .message = std::move(*refused),
            });
        } else {
            nextPaths.emplace(nextLib.personalTemplates().back().tmpl.id, entry.path);
        }
    }

    library_ = std::move(nextLib);
    filePaths_ = std::move(nextPaths);
    issues_ = std::move(nextIssues);

    if (!library_.findById(selectedTemplateId_.toUtf8().toStdString()).has_value()) {
        selectedTemplateId_ = QStringLiteral("blank-score");
    }

    if (!issues_.empty()) {
        setFeedback({}, tr("Loaded personal templates with %1 issue(s).")
                            .arg(static_cast<int>(issues_.size())));
    } else {
        setFeedback({}, {});
    }
    emit templatesChanged();
    emit selectionChanged();
    return true;
}

QVariantMap SongTemplateChooser::previewTemplate(const QString& templateId) const {
    const std::string utf8Id = templateId.toUtf8().toStdString();
    if (const std::optional<core::PersonalTemplateEntry> personal =
            library_.findPersonalById(utf8Id)) {
        auto summary = core::summarizeSongTemplate(personal->tmpl);
        summary.builtIn = false;
        return summaryToMap(summary, personal->warnings);
    }
    if (const std::optional<core::SongTemplate> builtIn = builtInTemplate(utf8Id)) {
        return summaryToMap(core::summarizeSongTemplate(*builtIn));
    }
    return {};
}

QVariantMap SongTemplateChooser::instantiateSummary(const QString& templateId) {
    const std::string utf8Id = templateId.toUtf8().toStdString();
    const std::optional<core::Song> created = createSong(templateId);
    if (!created) {
        setFeedback(tr("Unknown template '%1'.").arg(templateId), {});
        QVariantMap failed;
        failed.insert(QStringLiteral("ok"), false);
        return failed;
    }

    QStringList warnings;
    if (const std::optional<core::PersonalTemplateEntry> personal =
            library_.findPersonalById(utf8Id)) {
        warnings = toQStringList(personal->warnings);
        wordMissingSounds(warnings, personal->tmpl.missingSounds);
    }

    setFeedback({}, {}, warnings);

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
                            toQString(core::nameOf(track.instrument().kind)));
            staffMap.insert(QStringLiteral("clef"), toQString(core::nameOf(staff.clef())));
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
    out.insert(QStringLiteral("warnings"), warnings);
    out.insert(QStringLiteral("hasWarnings"), !warnings.isEmpty());
    return out;
}

bool SongTemplateChooser::refusesName(const QString& name) {
    if (!namesBuiltIn(name)) {
        return false;
    }
    setFeedback(failureText(core::PersonalLibraryError::BuiltInReadOnly, {}, {}), {});
    return true;
}

bool SongTemplateChooser::duplicateTemplate(const QString& sourceId, const QString& newName) {
    if (refusesName(newName)) {
        return false;
    }
    core::PersonalTemplateLibrary candidate = library_;
    const std::string id = sourceId.toUtf8().toStdString();
    std::string name = newName.toUtf8().toStdString();
    const std::string copy = tr("Copy", "as in: a copy of a template").toStdString();
    // A copy of a built-in keeps the words the window showed it with.
    std::optional<core::SongTemplate> shown = builtInTemplate(id);
    if (shown && name.empty()) {
        name = core::personalCopyName(
            shown->name,
            [&candidate](std::string_view taken) {
                return candidate.findPersonalByName(taken).has_value();
            },
            copy);
    }
    core::PersonalTemplateOperationResult op = candidate.duplicate(id, name, copy);
    if (shown && op.ok && op.entry) {
        const std::string copyId = op.entry->tmpl.id;
        shown->id = copyId;
        shown->name = op.entry->tmpl.name;
        op = candidate.replaceTemplate(copyId, std::move(*shown), true);
    }
    return commitSave(std::move(candidate), op);
}

bool SongTemplateChooser::renameTemplate(const QString& id, const QString& newName) {
    if (refusesName(newName)) {
        return false;
    }
    core::PersonalTemplateLibrary candidate = library_;
    const core::PersonalTemplateOperationResult op =
        candidate.rename(id.toUtf8().toStdString(), newName.toUtf8().toStdString());
    return commitSave(std::move(candidate), op);
}

bool SongTemplateChooser::removeTemplate(const QString& id, bool confirm) {
    const std::string utf8Id = id.toUtf8().toStdString();
    if (!confirm) {
        if (core::isBuiltInSongTemplateId(utf8Id)) {
            setFeedback(tr("Built-in templates cannot be deleted."), {});
            return false;
        }
        const auto existing = library_.findPersonalById(utf8Id);
        if (!existing) {
            setFeedback(tr("Personal template not found."), {});
            return false;
        }
        setFeedback(tr("Confirm removing personal template '%1'.")
                        .arg(QString::fromStdString(existing->tmpl.name)),
                    {}, {}, id);
        return false;
    }

    core::PersonalTemplateLibrary candidate = library_;
    const core::PersonalTemplateOperationResult op = candidate.remove(utf8Id);
    if (!op.ok) {
        setFeedback(failureText(op.error, {}, op.message), {});
        return false;
    }

    if (persistenceEnabled()) {
        const std::filesystem::path target = targetPathForId(utf8Id);
        if (!target.empty()) {
            const auto removed = io::removePersonalTemplateFile(target);
            if (!removed) {
                setFeedback(failureText(Attempt::DeleteFile, removed.error()), {});
                return false;
            }
        }
        filePaths_.erase(utf8Id);
    }

    library_ = std::move(candidate);
    if (selectedTemplateId_.toUtf8().toStdString() == utf8Id) {
        selectedTemplateId_ = QStringLiteral("blank-score");
    }
    setFeedback({}, tr("The template was removed."));
    emit templatesChanged();
    emit selectionChanged();
    return true;
}

void SongTemplateChooser::clearFeedback() {
    setFeedback({}, {});
}

bool SongTemplateChooser::persistenceEnabled() const noexcept {
    return remember_ || !storageDirectory_.isEmpty();
}

std::filesystem::path SongTemplateChooser::resolvedStorageDirectory() const {
    if (!storageDirectory_.isEmpty()) {
        return files::pathFromUtf8(storageDirectory_.toUtf8().toStdString());
    }
    if (!remember_) {
        return {};
    }
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return files::pathFromUtf8(
        QDir(base).filePath(QStringLiteral("templates")).toUtf8().toStdString());
}

std::filesystem::path SongTemplateChooser::targetPathForId(std::string_view id) const {
    if (const auto it = filePaths_.find(std::string(id)); it != filePaths_.end()) {
        return it->second;
    }
    const std::filesystem::path dir = resolvedStorageDirectory();
    if (dir.empty()) {
        return {};
    }
    return io::personalTemplateFilePath(dir, id);
}

bool SongTemplateChooser::commitSave(core::PersonalTemplateLibrary candidate,
                                     const core::PersonalTemplateOperationResult& result) {
    if (!result.ok || !result.entry) {
        const QString replaceId =
            result.conflictingId ? QString::fromStdString(*result.conflictingId) : QString{};
        QString taken;
        for (const core::PersonalTemplateEntry& entry : library_.personalTemplates()) {
            if (result.conflictingId == entry.tmpl.id) {
                taken = QString::fromStdString(entry.tmpl.name);
            }
        }
        setFeedback(failureText(result.error, taken, result.message), {}, {}, replaceId);
        return false;
    }

    const core::SongTemplate& tmpl = result.entry->tmpl;
    QString message = tr("Saved the template \"%1\".").arg(QString::fromStdString(tmpl.name));
    std::filesystem::path savedPath;
    if (persistenceEnabled()) {
        savedPath = targetPathForId(tmpl.id);
        // A file that could not be read is kept aside, never written over.
        const auto issue = std::ranges::find(issues_, savedPath, &io::TemplateFileProblem::path);
        if (issue != issues_.end()) {
            const auto aside = io::keepUnreadableAside(savedPath);
            if (!aside) {
                setFeedback(failureText(Attempt::SaveFile, aside.error()), {});
                return false;
            }
            issues_.erase(issue);
            if (!aside->empty()) {
                message += QLatin1Char(' ') +
                           tr("The unreadable template file was kept as %1.")
                               .arg(QString::fromStdU16String(aside->filename().u16string()));
            }
        }
        const io::PersonalTemplateSaveResult saved =
            atomicWriter_ ? io::savePersonalTemplateFile(savedPath, tmpl, atomicWriter_)
                          : io::savePersonalTemplateFile(savedPath, tmpl);
        if (!saved.ok) {
            // Preserve both the previous file on disk and the previous in-memory library.
            setFeedback(failureText(Attempt::SaveFile, saved.error), {});
            return false;
        }
        filePaths_[tmpl.id] = savedPath;
    }

    library_ = std::move(candidate);
    const QString savedId = QString::fromStdString(tmpl.id);
    setFeedback({}, message, toQStringList(result.entry->warnings), {}, savedId);
    emit templatesChanged();
    emit selectionChanged();
    return true;
}

void SongTemplateChooser::setFeedback(const QString& error, const QString& message,
                                      const QStringList& warnings, const QString& replaceId,
                                      const QString& savedId) {
    const bool errChanged = (lastError_ != error);
    const bool changed = errChanged || (lastMessage_ != message) || (lastWarnings_ != warnings) ||
                         (pendingReplaceId_ != replaceId) || (lastSavedTemplateId_ != savedId);
    lastError_ = error;
    lastMessage_ = message;
    lastWarnings_ = warnings;
    pendingReplaceId_ = replaceId;
    lastSavedTemplateId_ = savedId;
    if (errChanged) {
        emit errorChanged();
    }
    if (changed) {
        emit feedbackChanged();
    }
}

} // namespace ghostnote::app
