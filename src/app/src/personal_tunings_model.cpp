// SPDX-License-Identifier: AGPL-3.0-or-later
#include "personal_tunings_model.hpp"

#include <ghostnote/io/personal_library_store.hpp>
#include <ghostnote/io/personal_tuning_io.hpp>

#include "failure_text.hpp"
#include <QStringList>
#include <QVariantMap>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

QString toQString(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QVariantMap entryToMap(const core::TuningPresetEntry& entry) {
    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::fromStdString(entry.id));
    map.insert(QStringLiteral("name"), QString::fromStdString(entry.name));
    map.insert(QStringLiteral("family"), toQString(core::nameOf(entry.family)));
    map.insert(QStringLiteral("stringCount"), entry.stringCount());
    map.insert(QStringLiteral("stringOrder"), toQString(core::nameOf(entry.stringOrder)));
    map.insert(QStringLiteral("openStrings"), QString::fromStdString(entry.formattedOpenStrings()));
    map.insert(QStringLiteral("canonicalStrings"), QString::fromStdString(entry.tuning.toString()));
    map.insert(QStringLiteral("builtIn"), entry.builtIn);
    return map;
}

QString joinProblems(const std::vector<std::string>& problems) {
    QStringList lines;
    lines.reserve(static_cast<qsizetype>(problems.size()));
    for (const std::string& problem : problems) {
        lines.append(QString::fromStdString(problem));
    }
    return lines.join(QStringLiteral("; "));
}

QVariantList entriesToList(std::span<const core::TuningPresetEntry> entries) {
    QVariantList list;
    list.reserve(static_cast<qsizetype>(entries.size()));
    for (const auto& entry : entries) {
        list.append(entryToMap(entry));
    }
    return list;
}

} // namespace

PersonalTuningsModel::PersonalTuningsModel(QObject* parent) : QObject(parent) {}

void PersonalTuningsModel::setRemember(bool remember) {
    if (remember_ == remember) {
        return;
    }
    remember_ = remember;
    emit rememberChanged();
    if (remember_ && !storagePath_.isEmpty()) {
        reload();
    }
}

void PersonalTuningsModel::setStoragePath(const QString& path) {
    if (storagePath_ == path) {
        return;
    }
    storagePath_ = path;
    emit storagePathChanged();
    if (remember_ && !storagePath_.isEmpty()) {
        reload();
    }
}

QVariantList PersonalTuningsModel::allPresets() const {
    const auto all = library_.allPresets();
    return entriesToList(all);
}

QVariantList PersonalTuningsModel::personalPresets() const {
    return entriesToList(library_.personalPresets());
}

bool PersonalTuningsModel::reload() {
    if (storagePath_.isEmpty()) {
        library_ = core::PersonalTuningLibrary{};
        setFeedback({}, {});
        emit presetsChanged();
        return true;
    }

    auto loaded = io::loadPersonalTuningsFile(std::filesystem::path(storagePath_.toStdU16String()));
    if (!loaded) {
        // The damaged file is left as it is; the next save keeps it aside first.
        library_ = core::PersonalTuningLibrary{};
        unreadable_ = true;
        setFeedback(tr("Your personal tunings could not be read (%1). The file is left as "
                       "it is; the next change you save keeps it aside and starts a new one.")
                        .arg(QString::fromStdString(loaded.error())),
                    {});
        emit presetsChanged();
        return false;
    }

    library_ = std::move(loaded->library);
    // Entries left out are kept too: the file is set aside before the next save.
    unreadable_ = !loaded->problems.empty();
    if (unreadable_) {
        setFeedback(tr("Some of your personal tunings could not be read and were left out "
                       "(%1). The file is left as it is; the next change you save keeps it "
                       "aside and starts a new one.")
                        .arg(joinProblems(loaded->problems)),
                    {});
    } else {
        setFeedback({}, {});
    }
    emit presetsChanged();
    return true;
}

QVariantList PersonalTuningsModel::presetsForFamily(const QString& familyId) const {
    const std::optional<core::InstrumentFamily> family =
        core::parseName<core::InstrumentFamily>(familyId.toUtf8().toStdString());
    if (!family) {
        return {};
    }
    const auto filtered = library_.presetsForFamily(*family);
    return entriesToList(filtered);
}

QVariantList PersonalTuningsModel::presetsForAddTrack(const QString& instrumentPresetId) const {
    if (instrumentPresetId.isEmpty()) {
        return allPresets();
    }
    const core::InstrumentPreset* preset =
        core::findInstrumentPreset(instrumentPresetId.toUtf8().toStdString());
    if (!preset) {
        return {};
    }
    if (preset->kind != core::InstrumentKind::Fretted) {
        return {};
    }
    const auto filtered = library_.presetsForFamily(preset->family);
    return entriesToList(filtered);
}

bool PersonalTuningsModel::saveTuning(const QString& name, const QString& familyId,
                                      const QString& openStringsText, const QString& stringOrder,
                                      bool confirmReplace, int trackCapo) {
    const std::optional<core::InstrumentFamily> family =
        core::parseName<core::InstrumentFamily>(familyId.toUtf8().toStdString());
    if (!family) {
        setFeedback(tr("Unknown instrument family '%1'.").arg(familyId), {});
        return false;
    }

    const std::optional<core::TuningStringOrder> order =
        core::parseName<core::TuningStringOrder>(stringOrder.toUtf8().toStdString());
    if (!order) {
        setFeedback(tr("Unknown string order '%1'.").arg(stringOrder), {});
        return false;
    }

    const std::optional<core::Tuning> parsedTuning =
        core::parseTuningInOrder(openStringsText.toUtf8().toStdString(), *order);
    if (!parsedTuning) {
        setFeedback(tr("Invalid open strings: '%1'.").arg(openStringsText), {});
        return false;
    }

    const core::TuningPresetOperationResult op = library_.saveFromTrack(
        name.toUtf8().toStdString(), *family, *parsedTuning, trackCapo, *order, confirmReplace);
    applyMutationResult(op);
    return op.ok;
}

bool PersonalTuningsModel::duplicatePreset(const QString& sourceId, const QString& newName) {
    const core::TuningPresetOperationResult op =
        library_.duplicate(sourceId.toUtf8().toStdString(), newName.toUtf8().toStdString(),
                           tr("Copy", "as in: a copy of a tuning").toStdString());
    applyMutationResult(op);
    return op.ok;
}

bool PersonalTuningsModel::renamePreset(const QString& id, const QString& newName) {
    const core::TuningPresetOperationResult op =
        library_.rename(id.toUtf8().toStdString(), newName.toUtf8().toStdString());
    applyMutationResult(op);
    return op.ok;
}

bool PersonalTuningsModel::removePreset(const QString& id) {
    const core::TuningPresetOperationResult op = library_.remove(id.toUtf8().toStdString());
    applyMutationResult(op);
    return op.ok;
}

bool PersonalTuningsModel::persistIfEnabled(QString& note) {
    if (!remember_ || storagePath_.isEmpty()) {
        return true;
    }
    const std::filesystem::path path(storagePath_.toStdU16String());
    if (unreadable_) {
        const auto aside = io::keepUnreadableAside(path);
        if (!aside) {
            setFeedback(failureText(Attempt::SaveFile, aside.error()), {});
            return false;
        }
        unreadable_ = false;
        if (!aside->empty()) {
            note = tr("The unreadable tunings file was kept as %1.")
                       .arg(QString::fromStdU16String(aside->filename().u16string()));
        }
    }
    if (const auto saved = io::savePersonalTuningsFile(path, library_); !saved) {
        setFeedback(failureText(Attempt::SaveFile, saved.error()), {});
        return false;
    }
    return true;
}

void PersonalTuningsModel::applyMutationResult(const core::TuningPresetOperationResult& result) {
    if (!result.ok) {
        const QString replaceId =
            result.conflictingId ? QString::fromStdString(*result.conflictingId) : QString{};
        QString taken;
        for (const core::TuningPresetEntry& entry : library_.personalPresets()) {
            if (result.conflictingId == entry.id) {
                taken = QString::fromStdString(entry.name);
            }
        }
        setFeedback(failureText(result.error, taken, result.message), {}, replaceId);
        return;
    }

    QString note;
    if (!persistIfEnabled(note)) {
        emit presetsChanged();
        return;
    }
    QString message = QString::fromStdString(result.message);
    if (!note.isEmpty()) {
        message = message.isEmpty() ? note : message + QLatin1Char(' ') + note;
    }
    setFeedback({}, message);
    emit presetsChanged();
}

void PersonalTuningsModel::setFeedback(const QString& error, const QString& message,
                                       const QString& replaceId) {
    lastError_ = error;
    lastMessage_ = message;
    pendingReplaceId_ = replaceId;
    emit feedbackChanged();
}

} // namespace ghostnote::app
