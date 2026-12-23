// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_preset_store.hpp"

#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/preset_library.hpp>

#include "effect_view.hpp"
#include "failure_text.hpp"
#include <QDir>
#include <QStandardPaths>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

QString textOf(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QStringList tagsOf(std::span<const std::string> tags) {
    QStringList list;
    list.reserve(static_cast<qsizetype>(tags.size()));
    for (const std::string& tag : tags) {
        list.push_back(formatPresetTag(tag));
    }
    return list;
}

bool titleBefore(const EffectPresetStore::Entry& a, const EffectPresetStore::Entry& b) {
    const int order = QString::compare(a.title, b.title, Qt::CaseInsensitive);
    return order != 0 ? order < 0 : a.file < b.file;
}

// Whether `search` finds a preset by its title (as the window writes it), its
// own name or its tags, each as its file holds it or as the window writes it.
bool found(const EffectPresetStore::Entry& entry, std::string_view name,
           std::span<const std::string> tags, const std::string& search) {
    std::vector<std::string> either(tags.begin(), tags.end());
    either.reserve(tags.size() * 2);
    for (const std::string& tag : tags) {
        either.push_back(formatPresetTag(tag).toLower().toStdString());
    }
    return core::presetFound(name, either, search) ||
           core::presetFound(entry.title.toStdString(), either, search);
}

} // namespace

QString presetTagsText(std::span<const std::string> tags) {
    return tagsOf(tags).join(QStringLiteral(", "));
}

EffectPresetStore& EffectPresetStore::shared() {
    static EffectPresetStore store(
        files::pathFromUtf8(QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
                                .filePath(QStringLiteral("presets"))
                                .toStdString()));
    return store;
}

EffectPresetStore::EffectPresetStore(std::filesystem::path folder) : folder_(std::move(folder)) {}

void EffectPresetStore::setFolder(std::filesystem::path folder) {
    folder_ = std::move(folder);
    listed_ = false;
    player_.clear();
}

void EffectPresetStore::ensureListed() {
    if (listed_) {
        return;
    }
    listed_ = true;
    player_.clear();
    problem_.clear();
    auto read = io::listPresetFolder(folder_);
    if (!read) {
        problem_ = failureText(Attempt::ReadFile, read.error());
        return;
    }
    player_.reserve(read->size());
    for (io::FolderPreset& file : *read) {
        Entry entry{.source = Source::Player,
                    .title = file.unreadable ? textOf(file.file) : textOf(file.preset.name),
                    .tags = tagsOf(file.preset.tags),
                    .file = textOf(file.file),
                    .kind = file.preset.kind(),
                    .table = 0,
                    .preset = {},
                    .problem = file.unreadable
                                   ? failureText(io::FormatError{file.problem, file.kind})
                                   : lossTexts(file.warnings).join(QStringLiteral("; "))};
        if (!file.unreadable) {
            entry.preset = std::make_shared<const core::PresetFile>(std::move(file.preset));
        }
        player_.push_back(std::move(entry));
    }
    std::ranges::sort(player_, titleBefore);
}

std::size_t EffectPresetStore::playerCount() {
    ensureListed();
    return player_.size();
}

std::vector<EffectPresetStore::Entry>
EffectPresetStore::listed(std::optional<core::EffectKind> kind, const QString& search) {
    ensureListed();
    const std::string words = search.toStdString();
    std::vector<Entry> list;
    if (kind) {
        const std::span<const core::EffectPreset> table = core::effectPresets(*kind);
        for (std::size_t p = 0; p < table.size(); ++p) {
            Entry entry{.source = Source::Table,
                        .title = formatEffectPresetName(*kind, table[p].name),
                        .tags = {},
                        .file = textOf(table[p].name),
                        .kind = kind,
                        .table = p,
                        .preset = {},
                        .problem = {}};
            if (found(entry, table[p].name, {}, words)) {
                list.push_back(std::move(entry));
            }
        }
    }
    const std::size_t builtinFrom = list.size();
    for (const io::BuiltinPreset& builtin : io::builtinPresets()) {
        const core::PresetFile& preset = builtin.preset;
        if (preset.kind() != kind) {
            continue;
        }
        Entry entry{.source = Source::Builtin,
                    .title = formatPresetFileName(preset.name),
                    .tags = tagsOf(preset.tags),
                    .file = textOf(builtin.id),
                    .kind = kind,
                    .table = 0,
                    // Ghostnote's live as long as the program: shared, not owned.
                    .preset = std::shared_ptr<const core::PresetFile>(
                        std::shared_ptr<const core::PresetFile>{}, &preset),
                    .problem = {}};
        if (found(entry, preset.name, preset.tags, words)) {
            list.push_back(std::move(entry));
        }
    }
    std::sort(list.begin() + static_cast<std::ptrdiff_t>(builtinFrom), list.end(), titleBefore);
    for (const Entry& entry : player_) {
        const bool kept = entry.preset ? entry.kind == kind && found(entry, entry.preset->name,
                                                                     entry.preset->tags, words)
                                       : words.empty(); // a file that cannot be read, to delete
        if (kept) {
            list.push_back(entry);
        }
    }
    return list;
}

std::vector<EffectPresetStore::Entry> EffectPresetStore::effectPresets(core::EffectKind kind,
                                                                       const QString& search) {
    return listed(kind, search);
}

std::optional<EffectPresetStore::Entry> EffectPresetStore::defaultOf(core::EffectKind kind) {
    ensureListed();
    for (const Entry& entry : player_) { // by title already
        if (entry.preset && entry.kind == kind &&
            std::ranges::find(entry.preset->tags, std::string(kDefaultTag)) !=
                entry.preset->tags.end()) {
            return entry;
        }
    }
    return std::nullopt;
}

std::optional<EffectPresetStore::Entry>
EffectPresetStore::playersNamed(std::optional<core::EffectKind> kind, const QString& name) {
    ensureListed();
    const auto found = std::ranges::find_if(player_, [&](const Entry& entry) {
        return entry.kind == kind && entry.title.compare(name, Qt::CaseInsensitive) == 0;
    });
    return found != player_.end() ? std::optional<Entry>(*found) : std::nullopt;
}

bool EffectPresetStore::holds(const QString& file) {
    ensureListed();
    return std::ranges::find(player_, file, &Entry::file) != player_.end();
}

std::vector<EffectPresetStore::Entry> EffectPresetStore::chainPresets(const QString& search) {
    return listed(std::nullopt, search);
}

std::vector<double> EffectPresetStore::valuesFor(const Entry& entry, const core::Effect& now) {
    if (entry.kind != now.kind) {
        return {};
    }
    if (entry.source == Source::Table) {
        const std::span<const core::EffectPreset> table = core::effectPresets(now.kind);
        if (entry.table >= table.size()) {
            return {};
        }
        std::vector<double> values = now.values;
        for (const core::ParameterValue& set : table[entry.table].values) {
            if (set.parameter < values.size()) {
                values[set.parameter] = set.value;
            }
        }
        return values;
    }
    if (!entry.preset) {
        return {};
    }
    const std::span<const double> values = core::presetValues(*entry.preset);
    return {values.begin(), values.end()};
}

std::expected<QString, QString> EffectPresetStore::save(const core::PresetFile& preset,
                                                        const QString& replace) {
    const std::string replacing = replace.toStdString();
    auto saved = io::savePresetInFolder(folder_, preset, replace.isEmpty() ? nullptr : &replacing);
    if (!saved) {
        return std::unexpected(failureText(Attempt::SaveFile, saved.error()));
    }
    const QString file = textOf(*saved);
    if (listed_) {
        std::erase_if(player_, [&file](const Entry& entry) { return entry.file == file; });
        player_.push_back({.source = Source::Player,
                           .title = textOf(preset.name),
                           .tags = tagsOf(preset.tags),
                           .file = file,
                           .kind = preset.kind(),
                           .table = 0,
                           .preset = std::make_shared<const core::PresetFile>(preset),
                           .problem = {}});
        std::ranges::sort(player_, titleBefore);
    }
    return file;
}

std::expected<void, QString> EffectPresetStore::remove(const QString& file) {
    auto removed = io::removePresetFromFolder(folder_, file.toStdString());
    if (!removed) {
        return std::unexpected(failureText(Attempt::DeleteFile, removed.error()));
    }
    std::erase_if(player_, [&file](const Entry& entry) { return entry.file == file; });
    return {};
}

} // namespace ghostnote::app
