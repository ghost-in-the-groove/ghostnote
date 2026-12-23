// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chord_library_model.hpp"

#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/fret_shape.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/chord_library_io.hpp>
#include <ghostnote/io/personal_library_store.hpp>

#include "failure_text.hpp"
#include <QDir>
#include <QStandardPaths>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

std::optional<core::Tuning> resolveTuningText(const QString& text) {
    const std::string utf8 = text.trimmed().toStdString();
    if (utf8.empty()) {
        return std::nullopt;
    }
    if (const std::optional<core::Tuning> preset = core::Tuning::preset(utf8)) {
        return preset;
    }
    return core::Tuning::parse(utf8);
}

QVariantMap mutationToMap(const core::ChordLibraryMutation& mutation, const QString& name = {}) {
    QVariantMap out;
    out.insert(QStringLiteral("ok"), mutation.ok);
    const std::string_view code = core::nameOf(mutation.error);
    out.insert(QStringLiteral("code"),
               QString::fromUtf8(code.data(), static_cast<qsizetype>(code.size())));
    const std::string& id =
        mutation.entry ? mutation.entry->id : mutation.conflictingId.value_or(std::string());
    out.insert(QStringLiteral("id"), QString::fromStdString(id));
    out.insert(QStringLiteral("message"),
               mutation.ok ? QString::fromStdString(mutation.message)
                           : failureText(mutation.error, name, mutation.message));
    return out;
}

QVariantMap itemToMap(const core::ChordLibraryItem& item) {
    QVariantMap out;
    out.insert(QStringLiteral("id"), QString::fromStdString(item.id));
    out.insert(QStringLiteral("name"), QString::fromStdString(item.name));
    out.insert(QStringLiteral("chordSymbol"), QString::fromStdString(item.chordSymbol));
    out.insert(QStringLiteral("tuning"), QString::fromStdString(item.tuning));
    out.insert(QStringLiteral("stringCount"), item.stringCount);
    out.insert(QStringLiteral("capo"), item.capo);
    out.insert(QStringLiteral("favourite"), item.favourite);
    out.insert(QStringLiteral("builtin"), item.builtin);
    if (item.relativeFrets) {
        out.insert(QStringLiteral("shape"),
                   QString::fromStdString(core::formatFretShape(*item.relativeFrets)));
        QVariantList fretsList;
        fretsList.reserve(static_cast<qsizetype>(item.relativeFrets->size()));
        for (const int f : *item.relativeFrets) {
            fretsList.append(f);
        }
        out.insert(QStringLiteral("relativeFrets"), fretsList);
    } else {
        out.insert(QStringLiteral("shape"), QString());
        out.insert(QStringLiteral("relativeFrets"), QVariantList());
    }
    QStringList tagList;
    tagList.reserve(static_cast<qsizetype>(item.tags.size()));
    for (const std::string& tag : item.tags) {
        tagList.append(QString::fromStdString(tag));
    }
    out.insert(QStringLiteral("tags"), tagList);
    return out;
}

QVariantMap recallToMap(const core::ChordLibraryRecall& recall) {
    QVariantMap out;
    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("mode"),
               QString::fromUtf8(core::nameOf(recall.mode).data(),
                                 static_cast<qsizetype>(core::nameOf(recall.mode).size())));
    out.insert(QStringLiteral("status"),
               QString::fromUtf8(core::nameOf(recall.status).data(),
                                 static_cast<qsizetype>(core::nameOf(recall.status).size())));
    out.insert(QStringLiteral("validForTarget"), recall.validForTarget);
    out.insert(QStringLiteral("contextMatched"), recall.contextMatched);
    out.insert(QStringLiteral("explanation"), QString::fromStdString(recall.explanation));
    if (recall.recalledFrets) {
        out.insert(QStringLiteral("recalledShape"),
                   QString::fromStdString(core::formatFretShape(*recall.recalledFrets)));
        QVariantList fretsList;
        fretsList.reserve(static_cast<qsizetype>(recall.recalledFrets->size()));
        for (const int f : *recall.recalledFrets) {
            fretsList.append(f);
        }
        out.insert(QStringLiteral("relativeFrets"), fretsList);
    } else {
        out.insert(QStringLiteral("recalledShape"), QString());
        out.insert(QStringLiteral("relativeFrets"), QVariantList());
    }
    QVariantList alts;
    alts.reserve(static_cast<qsizetype>(recall.alternatives.size()));
    for (const core::ChordSearchCandidate& cand : recall.alternatives) {
        QVariantMap candMap;
        candMap.insert(QStringLiteral("shape"), QString::fromStdString(cand.shapeText));
        candMap.insert(QStringLiteral("fingersUsed"), cand.fingering.fingersUsed);
        candMap.insert(QStringLiteral("stoppedSpan"), cand.fingering.stoppedSpan);
        alts.append(candMap);
    }
    out.insert(QStringLiteral("alternatives"), alts);
    return out;
}

std::optional<core::ChordLibraryItem> buildItem(const QString& name, const QString& chordSymbol,
                                                const QString& shapeText, const QStringList& tags,
                                                const QString& tuningText, int capo, bool favourite,
                                                QString& errorOut) {
    core::ChordLibraryItem item;
    item.name = name.toStdString();
    item.chordSymbol = chordSymbol.toStdString();
    item.capo = capo;
    item.favourite = favourite;
    item.tags.reserve(static_cast<std::size_t>(tags.size()));
    for (const QString& t : tags) {
        item.tags.push_back(t.toStdString());
    }

    const QString trimmedTuning = tuningText.trimmed();
    std::optional<core::Tuning> parsedTuning;
    if (!trimmedTuning.isEmpty()) {
        parsedTuning = resolveTuningText(trimmedTuning);
        if (!parsedTuning) {
            errorOut = QStringLiteral("Unrecognised tuning preset or pitch list.");
            return std::nullopt;
        }
        item.tuning = parsedTuning->toString();
        item.stringCount = parsedTuning->stringCount();
    }

    const QString trimmedShape = shapeText.trimmed();
    if (!trimmedShape.isEmpty()) {
        const std::optional<int> expectedStrings =
            parsedTuning ? std::optional<int>(parsedTuning->stringCount()) : std::nullopt;
        const auto parsed =
            core::parseCanonicalFretShape(trimmedShape.toStdString(), expectedStrings);
        if (!parsed) {
            errorOut = QStringLiteral("Invalid fretboard shape string.");
            return std::nullopt;
        }
        if (!parsedTuning) {
            item.stringCount = static_cast<int>(parsed->relativeFrets.size());
        }
        item.relativeFrets = parsed->relativeFrets;
    }
    return item;
}

} // namespace

ChordLibraryModel::ChordLibraryModel(QObject* parent) : QObject(parent) {}

QString ChordLibraryModel::resolvedStoragePath() const {
    if (!filePath_.isEmpty()) {
        return filePath_;
    }
    const QString baseDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(baseDir).filePath(QStringLiteral("chord_library.json"));
}

void ChordLibraryModel::setRemember(bool remember) {
    if (remember == remember_) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        reloadFromDisk();
    }
    emit rememberChanged();
}

void ChordLibraryModel::setFilePath(const QString& path) {
    if (path == filePath_) {
        return;
    }
    filePath_ = path;
    if (remember_) {
        reloadFromDisk();
    }
}

std::filesystem::path ChordLibraryModel::storageFsPath() const {
    return std::filesystem::path(resolvedStoragePath().toStdU16String());
}

void ChordLibraryModel::reloadFromDisk() {
    auto loaded = io::loadChordLibrary(storageFsPath(), true);
    if (loaded) {
        library_ = std::move(loaded->library);
        // Items left out are kept too: the file is set aside before the next save.
        unreadable_ = !loaded->problems.empty();
        QStringList problems;
        for (const std::string& problem : loaded->problems) {
            problems.append(QString::fromStdString(problem));
        }
        setLastError(unreadable_ ? tr("Some of your chords could not be read and were left out "
                                      "(%1). The file is left as it is; the next change you "
                                      "save keeps it aside and starts a new one.")
                                       .arg(problems.join(QStringLiteral("; ")))
                                 : QString());
    } else {
        // The damaged file is left as it is; the next save keeps it aside first.
        library_ = core::ChordLibrary{true};
        unreadable_ = true;
        setLastError(tr("Your chord library could not be read (%1). The file is left as it is; "
                        "the next change you save keeps it aside and starts a new one.")
                         .arg(QString::fromStdString(loaded.error())));
    }
    emit itemsChanged();
}

void ChordLibraryModel::persistIfRemembering() {
    if (!remember_) {
        return;
    }
    const std::filesystem::path target = storageFsPath();
    QString note;
    if (unreadable_) {
        const auto aside = io::keepUnreadableAside(target);
        if (!aside) {
            setLastError(failureText(Attempt::SaveFile, aside.error()));
            return;
        }
        unreadable_ = false;
        if (!aside->empty()) {
            note = tr("The unreadable chord library was kept as %1.")
                       .arg(QString::fromStdU16String(aside->filename().u16string()));
        }
    }
    if (const auto saved = io::saveChordLibrary(library_, target); !saved) {
        setLastError(failureText(Attempt::SaveFile, saved.error()));
    } else {
        setLastError(note);
    }
}

void ChordLibraryModel::setLastError(const QString& message) {
    if (lastError_ != message) {
        lastError_ = message;
        emit errorChanged();
    }
}

QVariantList ChordLibraryModel::items() const {
    const core::ChordLibraryFilter criteria{
        .query = query_.toStdString(),
        .tag = tagFilter_.toStdString(),
        .favouritesOnly = favouritesOnly_,
        .personalOnly = personalOnly_,
        .stringCount =
            stringCountFilter_ > 0 ? std::optional<int>(stringCountFilter_) : std::nullopt,
        .tuning = tuningFilter_.toStdString(),
    };
    const std::vector<core::ChordLibraryItem> matched = library_.filter(criteria);
    QVariantList out;
    out.reserve(static_cast<qsizetype>(matched.size()));
    for (const core::ChordLibraryItem& item : matched) {
        out.append(itemToMap(item));
    }
    return out;
}

QVariantList ChordLibraryModel::favourites() const {
    const std::vector<core::ChordLibraryItem> favs = library_.favourites();
    QVariantList out;
    out.reserve(static_cast<qsizetype>(favs.size()));
    for (const core::ChordLibraryItem& item : favs) {
        out.append(itemToMap(item));
    }
    return out;
}

QStringList ChordLibraryModel::tags() const {
    const std::vector<std::string> raw = library_.allTags();
    QStringList out;
    out.reserve(static_cast<qsizetype>(raw.size()));
    for (const std::string& tag : raw) {
        out.append(QString::fromStdString(tag));
    }
    return out;
}

void ChordLibraryModel::setQuery(const QString& query) {
    if (query_ != query) {
        query_ = query;
        emit filterChanged();
        emit itemsChanged();
    }
}

void ChordLibraryModel::setTagFilter(const QString& tag) {
    if (tagFilter_ != tag) {
        tagFilter_ = tag;
        emit filterChanged();
        emit itemsChanged();
    }
}

void ChordLibraryModel::setFavouritesOnly(bool favouritesOnly) {
    if (favouritesOnly_ != favouritesOnly) {
        favouritesOnly_ = favouritesOnly;
        emit filterChanged();
        emit itemsChanged();
    }
}

void ChordLibraryModel::setPersonalOnly(bool personalOnly) {
    if (personalOnly_ != personalOnly) {
        personalOnly_ = personalOnly;
        emit filterChanged();
        emit itemsChanged();
    }
}

void ChordLibraryModel::setStringCountFilter(int stringCount) {
    if (stringCountFilter_ != stringCount) {
        stringCountFilter_ = stringCount;
        emit filterChanged();
        emit itemsChanged();
    }
}

void ChordLibraryModel::setTuningFilter(const QString& tuning) {
    if (tuningFilter_ != tuning) {
        tuningFilter_ = tuning;
        emit filterChanged();
        emit itemsChanged();
    }
}

QVariantMap ChordLibraryModel::saveItem(const QString& name, const QString& chordSymbol,
                                        const QString& shapeText, const QStringList& tags,
                                        const QString& tuning, int capo, bool favourite,
                                        bool replaceExisting) {
    QString buildError;
    const auto item =
        buildItem(name, chordSymbol, shapeText, tags, tuning, capo, favourite, buildError);
    if (!item) {
        return {
            {QStringLiteral("ok"), false},
            {QStringLiteral("code"), QStringLiteral("invalid-input")},
            {QStringLiteral("id"), QString()},
            {QStringLiteral("message"), buildError},
        };
    }

    const core::ChordLibraryMutation res = library_.addItem(*item, replaceExisting);
    if (res.ok) {
        persistIfRemembering();
        emit itemsChanged();
    }
    return mutationToMap(res, name);
}

QVariantMap ChordLibraryModel::saveFavourite(const QString& name, const QString& chordSymbol,
                                             const QString& shapeText, const QString& tuning,
                                             int capo) {
    QString buildError;
    auto item = buildItem(name, chordSymbol, shapeText, {}, tuning, capo, true, buildError);
    if (!item) {
        return {
            {QStringLiteral("ok"), false},
            {QStringLiteral("code"), QStringLiteral("invalid-input")},
            {QStringLiteral("id"), QString()},
            {QStringLiteral("message"), buildError},
        };
    }

    const core::ChordLibraryMutation res = library_.saveFavourite(std::move(*item));
    if (res.ok) {
        persistIfRemembering();
        emit itemsChanged();
    }
    return mutationToMap(res, name);
}

QVariantMap ChordLibraryModel::updateItem(const QString& id, const QString& name,
                                          const QString& chordSymbol, const QString& shapeText,
                                          const QStringList& tags, const QString& tuning, int capo,
                                          bool favourite) {
    QString buildError;
    const auto item =
        buildItem(name, chordSymbol, shapeText, tags, tuning, capo, favourite, buildError);
    if (!item) {
        return {
            {QStringLiteral("ok"), false},
            {QStringLiteral("code"), QStringLiteral("invalid-input")},
            {QStringLiteral("id"), id},
            {QStringLiteral("message"), buildError},
        };
    }

    const core::ChordLibraryMutation res = library_.updateItem(id.toStdString(), *item);
    if (res.ok) {
        persistIfRemembering();
        emit itemsChanged();
    }
    return mutationToMap(res, name);
}

QVariantMap ChordLibraryModel::duplicateItem(const QString& sourceId, const QString& newName) {
    const core::ChordLibraryMutation res =
        library_.duplicateItem(sourceId.toStdString(), newName.toStdString(),
                               tr("Copy", "as in: a copy of a chord").toStdString());
    if (res.ok) {
        persistIfRemembering();
        emit itemsChanged();
    }
    return mutationToMap(res, newName);
}

bool ChordLibraryModel::toggleFavourite(const QString& id) {
    const core::ChordLibraryMutation res = library_.toggleFavourite(id.toStdString());
    if (!res.ok) {
        return false;
    }
    persistIfRemembering();
    emit itemsChanged();
    const auto updated = library_.findById(id.toStdString());
    return updated ? updated->favourite : false;
}

QVariantMap ChordLibraryModel::removeItem(const QString& id) {
    const core::ChordLibraryMutation res = library_.removeItem(id.toStdString());
    if (res.ok) {
        persistIfRemembering();
        emit itemsChanged();
    }
    return mutationToMap(res);
}

QVariantMap ChordLibraryModel::recallForTuning(const QString& id, const QString& tuning, int capo,
                                               int maxPhysicalFret, const QString& mode) const {
    const auto item = library_.findById(id.toStdString());
    if (!item) {
        return {
            {QStringLiteral("ok"), false},
            {QStringLiteral("explanation"), QStringLiteral("Chord library item not found.")},
        };
    }
    const auto parsedTuning = resolveTuningText(tuning);
    if (!parsedTuning) {
        return {
            {QStringLiteral("ok"), false},
            {QStringLiteral("explanation"), QStringLiteral("Invalid target tuning.")},
        };
    }
    const auto parsedMode = core::parseName<core::ChordRecallMode>(mode.trimmed().toStdString())
                                .value_or(core::ChordRecallMode::PhysicalShape);
    const core::ChordLibraryRecall recall =
        core::recallChordItem(*item, *parsedTuning, capo, maxPhysicalFret, parsedMode);
    return recallToMap(recall);
}

QVariantMap ChordLibraryModel::recallForInstrument(const QString& id,
                                                   const QString& instrumentPresetId,
                                                   const QString& tuningOverride, int capo,
                                                   const QString& mode) const {
    const auto item = library_.findById(id.toStdString());
    if (!item) {
        return {
            {QStringLiteral("ok"), false},
            {QStringLiteral("explanation"), QStringLiteral("Chord library item not found.")},
        };
    }
    const core::InstrumentPreset* preset =
        core::findInstrumentPreset(instrumentPresetId.trimmed().toStdString());
    if (preset == nullptr) {
        return {
            {QStringLiteral("ok"), false},
            {QStringLiteral("explanation"), QStringLiteral("Unknown instrument preset.")},
        };
    }

    core::Song song;
    song.addTrack(core::Track::fromPreset(*preset));
    song.appendMeasures(1);
    core::Staff& staff = song.track(0).staff(0);
    if (staff.tuning().has_value()) {
        std::optional<core::Tuning> targetTuning = staff.tuning();
        if (!tuningOverride.trimmed().isEmpty()) {
            const auto parsedTuning = resolveTuningText(tuningOverride);
            if (!parsedTuning) {
                return {
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("explanation"), QStringLiteral("Invalid tuning override.")},
                };
            }
            targetTuning = *parsedTuning;
        }
        const int targetCapo = capo >= 0 ? capo : staff.capo();
        if (targetCapo > core::Tuning::kMaxFret) {
            return {
                {QStringLiteral("ok"), false},
                {QStringLiteral("explanation"), QStringLiteral("Capo out of range.")},
            };
        }
        staff.setTuning(targetTuning, targetCapo);
    }

    const core::ResolvedInstrument resolved = core::resolveChordInstrument(song, 0, 0);
    const auto parsedMode = core::parseName<core::ChordRecallMode>(mode.trimmed().toStdString())
                                .value_or(core::ChordRecallMode::PhysicalShape);
    const core::ChordLibraryRecall recall = core::recallChordItem(*item, resolved, parsedMode);
    return recallToMap(recall);
}

} // namespace ghostnote::app
