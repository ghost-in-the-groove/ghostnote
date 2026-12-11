// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_chain_editor.hpp"

#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/parameter_text.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_view.hpp"
#include "mix_lane.hpp"
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

// The kinds as the Add menu lists them: what a song built around guitars
// needs most first (docs/effects-study.md, section 10), the utility last.
constexpr std::array kMenuOrder{
    core::EffectKind::Equalizer,       core::EffectKind::Compressor, core::EffectKind::Saturation,
    core::EffectKind::Reverb,          core::EffectKind::Delay,      core::EffectKind::Limiter,
    core::EffectKind::TransientShaper, core::EffectKind::Multiband,  core::EffectKind::Overdrive,
    core::EffectKind::Distortion,      core::EffectKind::Fuzz,       core::EffectKind::Amp,
    core::EffectKind::Chorus,          core::EffectKind::Flanger,    core::EffectKind::Phaser,
    core::EffectKind::Tremolo,         core::EffectKind::Rotary,     core::EffectKind::Wah,
    core::EffectKind::Volume,          core::EffectKind::Utility,
};
// A cabinet, a split, a mix, a capture, a gate, an octaver and a whammy
// pedal sit only in a rig (core::onlyInRig()), never in a chain.
static_assert(kMenuOrder.size() + 7 == core::kEnumCount<core::EffectKind>,
              "every kind of effect a chain takes is offered");

std::optional<core::Bus> busNamed(const QString& chain) {
    if (chain == QLatin1String("reverb")) {
        return core::Bus::Reverb;
    }
    if (chain == QLatin1String("delay")) {
        return core::Bus::Delay;
    }
    if (chain == QLatin1String("master")) {
        return core::Bus::Master;
    }
    return std::nullopt;
}

} // namespace

EffectChainEditor::EffectChainEditor(QObject* parent) : QAbstractListModel(parent) {}

void EffectChainEditor::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        // Every edit, undo and redo, another song, and the caret moving to
        // another track.
        connect(document_, &ScoreDocument::songChanged, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::songReplaced, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::caretChanged, this, &EffectChainEditor::sync);
    }
    emit documentChanged();
    sync();
}

void EffectChainEditor::setChain(const QString& chain) {
    const QString known = busNamed(chain) ? chain : QStringLiteral("track");
    if (chain_ == known) {
        return;
    }
    chain_ = known;
    emit chainChanged();
    if (openId_ != 0) {
        emit viewChanged();
    }
    sync();
}

int EffectChainEditor::track() const noexcept {
    return place_ && place_->track ? static_cast<int>(*place_->track) : -1;
}

void EffectChainEditor::setCurrent(int current) {
    const int chosen = rows_.empty() ? -1 : std::clamp(current, -1, count() - 1);
    currentId_ = chosen < 0 ? 0 : rows_[static_cast<std::size_t>(chosen)].id;
    if (current_ != chosen) {
        current_ = chosen;
        emit currentChanged();
    }
}

bool EffectChainEditor::currentBypassed() const noexcept {
    return current_ >= 0 && current_ < count() &&
           rows_[static_cast<std::size_t>(current_)].bypassed;
}

QString EffectChainEditor::currentName() const {
    const std::optional<Row> row = currentRow();
    return row ? formatEffectName(row->kind) : QString();
}

std::optional<EffectChainEditor::Row> EffectChainEditor::currentRow() const {
    if (current_ < 0 || current_ >= count()) {
        return std::nullopt;
    }
    return rows_[static_cast<std::size_t>(current_)];
}

QVariantList EffectChainEditor::kinds() {
    QVariantList kinds;
    kinds.reserve(static_cast<qsizetype>(kMenuOrder.size()));
    for (const core::EffectKind kind : kMenuOrder) {
        kinds.push_back(QVariantMap{
            {QStringLiteral("kind"), QString::fromUtf8(core::nameOf(kind))},
            {QStringLiteral("name"), formatEffectName(kind)},
        });
    }
    return kinds;
}

std::optional<core::ChainPlace> EffectChainEditor::placeNow() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr) {
        return std::nullopt;
    }
    if (const std::optional<core::Bus> bus = busNamed(chain_)) {
        return core::ChainPlace::ofBus(*bus);
    }
    const int track = document_->caretTrack();
    if (track < 0 || static_cast<std::size_t>(track) >= song->trackCount()) {
        return std::nullopt;
    }
    return core::ChainPlace::ofTrack(static_cast<std::size_t>(track));
}

const std::vector<core::Effect>* EffectChainEditor::effects() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    return song != nullptr && place_ ? &song->effects(*place_) : nullptr;
}

void EffectChainEditor::sync() {
    const std::optional<core::ChainPlace> place = placeNow();
    std::vector<Row> rows;
    if (place) {
        const core::Song& song = *document_->editedSong();
        const std::vector<core::Effect>& chain = song.effects(*place);
        rows.reserve(chain.size());
        for (const core::Effect& effect : chain) {
            Row row{.id = effect.id,
                    .kind = effect.kind,
                    .bypassed = effect.bypassed,
                    .moves = !effect.changes.empty(),
                    .audible = core::changesSound(effect)};
            const core::FaceMacros face = core::faceMacros(effect);
            const std::span<const core::Macro> table = core::effectMacros(effect.kind);
            row.macroCount = static_cast<std::uint8_t>(face.count);
            for (std::size_t m = 0; m < face.count; ++m) {
                row.macros[m] = static_cast<std::uint8_t>(face.places[m]);
                row.positions[m] =
                    static_cast<float>(core::macroPosition(effect, table[face.places[m]]));
            }
            rows.push_back(row);
        }
    }
    const bool placeMoved = place != place_;
    const bool countMoved = rows.size() != rows_.size();
    // The open effect taken out of the chain shown closes its view.
    const bool openGone = !placeMoved && openId_ != 0 &&
                          std::ranges::find(rows_, openId_, &Row::id) != rows_.end() &&
                          std::ranges::find(rows, openId_, &Row::id) == rows.end();
    const std::optional<Row> currentWas = currentRow();
    const int currentAt = current_;
    if (placeMoved) {
        // Another chain: its cards are made afresh.
        beginResetModel();
        place_ = place;
        rows_ = std::move(rows);
        endResetModel();
        current_ = -1;
        currentId_ = 0;
        emit placeChanged();
        emit currentChanged();
    } else if (rows.size() == rows_.size() + 1 || rows.size() + 1 == rows_.size()) {
        // An effect added or taken away, as an edit, an undo or a redo does:
        // the cards on either side stay.
        const bool added = rows.size() > rows_.size();
        const std::vector<Row>& longer = added ? rows : rows_;
        const std::vector<Row>& shorter = added ? rows_ : rows;
        std::size_t at = 0;
        while (at < shorter.size() && shorter[at] == longer[at]) {
            ++at;
        }
        const bool one =
            std::equal(shorter.begin() + static_cast<std::ptrdiff_t>(at), shorter.end(),
                       longer.begin() + static_cast<std::ptrdiff_t>(at) + 1);
        const auto row = static_cast<int>(at);
        if (!one) {
            beginResetModel();
            rows_ = std::move(rows);
            endResetModel();
        } else if (added) {
            beginInsertRows({}, row, row);
            rows_ = std::move(rows);
            endInsertRows();
        } else {
            beginRemoveRows({}, row, row);
            rows_ = std::move(rows);
            endRemoveRows();
        }
    } else if (countMoved) {
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
    } else {
        syncSameCount(std::move(rows));
    }
    if (countMoved) {
        emit countChanged();
    }
    if (openGone) {
        openId_ = 0;
        emit viewChanged();
    }
    syncOpen(placeMoved);
    if (placeMoved) {
        return;
    }
    // The current card stays on its effect wherever it went (ADR-0415); with
    // its effect gone, on the one that took its place, or the last.
    const auto found = std::ranges::find(rows_, currentId_, &Row::id);
    if (currentId_ != 0 && found != rows_.end()) {
        current_ = static_cast<int>(found - rows_.begin());
    } else {
        current_ = std::min(current_, count() - 1);
        currentId_ = current_ < 0 ? 0 : rows_[static_cast<std::size_t>(current_)].id;
    }
    if (current_ != currentAt || currentRow() != currentWas) {
        emit currentChanged(); // it moved, turned off or on, or another took its place
    }
}

void EffectChainEditor::syncSameCount(std::vector<Row> rows) {
    // One effect moved, as a move, its undo or its redo does: the rows
    // between its two places shift by one.
    std::size_t first = 0;
    while (first < rows.size() && rows[first].id == rows_[first].id) {
        ++first;
    }
    if (first < rows.size()) {
        std::size_t last = rows.size() - 1;
        while (rows[last].id == rows_[last].id) {
            --last;
        }
        const auto sameIds = [](auto a, auto b, auto end) {
            return std::equal(a, end, b, [](const Row& x, const Row& y) { return x.id == y.id; });
        };
        const auto begin = rows_.begin();
        const auto at = rows.begin();
        const auto from = static_cast<std::ptrdiff_t>(first);
        const auto to = static_cast<std::ptrdiff_t>(last);
        // Moved later: the old first now last; moved earlier: the old last now first.
        const bool later = rows[last].id == rows_[first].id &&
                           sameIds(begin + from + 1, at + from, begin + to + 1);
        const bool earlier =
            rows[first].id == rows_[last].id && sameIds(begin + from, at + from + 1, begin + to);
        if (later || earlier) {
            const int source = static_cast<int>(later ? first : last);
            const int destination = static_cast<int>(later ? last + 1 : first);
            beginMoveRows({}, source, source, {}, destination);
            if (later) {
                std::rotate(begin + from, begin + from + 1, begin + to + 1);
            } else {
                std::rotate(begin + from, begin + to, begin + to + 1);
            }
            endMoveRows();
        } else {
            beginResetModel();
            rows_ = std::move(rows);
            endResetModel();
            return;
        }
    }
    // The rows that differ otherwise (turned off or on, a value) change alone.
    for (std::size_t r = 0; r < rows.size(); ++r) {
        if (rows[r] != rows_[r]) {
            rows_[r] = rows[r];
            const QModelIndex changed = index(static_cast<int>(r));
            emit dataChanged(changed, changed);
        }
    }
}

template <typename Make>
bool EffectChainEditor::edit(Make make) {
    if (!document_ || !place_ || document_->editedSong() == nullptr) {
        return false;
    }
    std::unique_ptr<core::Command> command;
    try {
        command = make(*document_->editedSong(), *place_);
    } catch (const std::exception& refused) {
        document_->refuse(QString::fromUtf8(refused.what()));
        return false;
    }
    return command && document_->executeEdit(std::move(command));
}

bool EffectChainEditor::add(const QString& kind, int at) {
    const std::optional<core::EffectKind> made =
        core::parseName<core::EffectKind>(kind.toStdString());
    if (!made) {
        return false;
    }
    if (full()) {
        if (document_) {
            document_->refuse(tr("A chain holds %n effects at most.", "", most()));
        }
        return false;
    }
    const std::optional<std::size_t> before =
        at >= 0 && at < count() ? std::optional<std::size_t>(static_cast<std::size_t>(at))
                                : std::nullopt;
    const bool added = edit([&](const core::Song& song, core::ChainPlace place) {
        return core::addEffect(song, place, *made, before);
    });
    if (added) {
        setCurrent(before ? at : count() - 1);
    }
    return added;
}

void EffectChainEditor::remove(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    // The current card stays on its effect (sync()); the one taken out
    // leaves the effect after it current, or the one before at the end.
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::removeEffect(song, place, static_cast<std::size_t>(index));
    });
}

void EffectChainEditor::move(int from, int to) {
    if (from < 0 || from >= count() || to < 0 || to >= count() || from == to) {
        return;
    }
    // The current card stays on its effect, wherever the move leaves it
    // (sync()).
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::moveEffect(song, place, static_cast<std::size_t>(from),
                                static_cast<std::size_t>(to));
    });
}

void EffectChainEditor::setBypassed(int index, bool bypassed) {
    if (index < 0 || index >= count()) {
        return;
    }
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::bypassEffect(song, place, static_cast<std::size_t>(index), bypassed);
    });
}

void EffectChainEditor::setValue(int index, const QString& parameter, double value) {
    if (index < 0 || index >= count()) {
        return;
    }
    const std::optional<std::size_t> found =
        core::parameterIndex(rows_[static_cast<std::size_t>(index)].kind, parameter.toStdString());
    if (!found) {
        return;
    }
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::setEffectParameter(song, place, static_cast<std::size_t>(index), *found,
                                        value);
    });
}

// ---- The full view (ADR-0413) ----------------------------------------------

void EffectChainEditor::setOpenId(int id) {
    const core::EffectId wanted = id > 0 ? static_cast<core::EffectId>(id) : 0;
    if (openId_ == wanted) {
        return;
    }
    openId_ = wanted;
    if (!lit_.isEmpty()) {
        lit_.clear();
        emit litChanged();
    }
    emit viewChanged();
    syncOpen(true);
}

int EffectChainEditor::open() const noexcept {
    if (openId_ == 0) {
        return -1;
    }
    const auto found = std::ranges::find(rows_, openId_, &Row::id);
    return found == rows_.end() ? -1 : static_cast<int>(found - rows_.begin());
}

const core::Effect* EffectChainEditor::openEffect() const {
    const std::vector<core::Effect>* chain = effects();
    const int at = open();
    return chain != nullptr && at >= 0 && static_cast<std::size_t>(at) < chain->size()
               ? &(*chain)[static_cast<std::size_t>(at)]
               : nullptr;
}

bool EffectChainEditor::editOpen(const OpenEdit& make) {
    const int at = open();
    if (at < 0 || openEffect() == nullptr) {
        return false;
    }
    return edit([&](const core::Song& song, core::ChainPlace place) {
        return make(song, place, static_cast<std::size_t>(at));
    });
}

void EffectChainEditor::soloOpen(std::optional<std::size_t> part) {
    if (!document_ || !place_ || openEffect() == nullptr) {
        return;
    }
    document_->soloEffect({.place = *place_, .id = openId_, .part = part});
}

const core::EffectParameter* EffectChainEditor::openParameter(int parameter) const {
    if (!openKind_ || parameter < 0) {
        return nullptr;
    }
    const std::span<const core::EffectParameter> parameters = core::effectParameters(*openKind_);
    return static_cast<std::size_t>(parameter) < parameters.size()
               ? &parameters[static_cast<std::size_t>(parameter)]
               : nullptr;
}

QString EffectChainEditor::openKind() const {
    return openKind_ ? QString::fromUtf8(core::nameOf(*openKind_)) : QString();
}

QString EffectChainEditor::openName() const {
    return openKind_ ? formatEffectName(*openKind_) : QString();
}

bool EffectChainEditor::openBypassed() const {
    return openBypassed_;
}

QVariantList EffectChainEditor::openMacros() const {
    const int at = open();
    return at >= 0 ? macrosOf(rows_[static_cast<std::size_t>(at)]) : QVariantList();
}

bool EffectChainEditor::openAtDefaults() const {
    const core::Effect* effect = openEffect();
    return effect == nullptr || core::effectAtDefaults(*effect);
}

void EffectChainEditor::syncOpen(bool chainShown) {
    const core::Effect* effect = openEffect();
    const std::optional<core::EffectKind> kind =
        effect != nullptr ? std::optional<core::EffectKind>(effect->kind) : std::nullopt;
    bool reopened = chainShown;
    if (kind != openKind_) {
        openKind_ = kind;
        openSections_.clear();
        if (kind) {
            const std::span<const core::EffectParameter> parameters = core::effectParameters(*kind);
            for (const EffectSection& section : effectSections(*kind)) {
                QVariantList shown;
                shown.reserve(static_cast<qsizetype>(section.parameters.size()));
                for (const std::size_t p : section.parameters) {
                    const core::EffectParameter& parameter = parameters[p];
                    QStringList choices;
                    for (std::size_t c = 0; c < parameter.choices.size(); ++c) {
                        choices.push_back(formatEffectValue(parameter, static_cast<double>(c)));
                    }
                    const bool discrete = parameter.unit == core::ParameterUnit::Switch ||
                                          parameter.unit == core::ParameterUnit::Choice;
                    shown.push_back(QVariantMap{
                        {QStringLiteral("place"), static_cast<int>(p)},
                        {QStringLiteral("name"), formatEffectParamName(*kind, p)},
                        {QStringLiteral("unit"), QString::fromUtf8(core::nameOf(parameter.unit))},
                        {QStringLiteral("min"), parameter.min},
                        {QStringLiteral("max"), parameter.max},
                        {QStringLiteral("initial"), parameter.initial},
                        {QStringLiteral("choices"), choices},
                        {QStringLiteral("steps"),
                         discrete ? static_cast<int>(parameter.max - parameter.min) + 1 : 0},
                    });
                }
                openSections_.push_back(QVariantMap{
                    {QStringLiteral("title"), section.title},
                    {QStringLiteral("expert"), section.expert},
                    {QStringLiteral("group"), section.group},
                    {QStringLiteral("parameters"), shown},
                });
            }
        }
        reopened = true;
    }
    QVariantList values;
    if (effect != nullptr) {
        values.reserve(static_cast<qsizetype>(effect->values.size()));
        for (const double value : effect->values) {
            values.push_back(value);
        }
    }
    const bool bypassed = effect != nullptr && effect->bypassed;
    if (reopened) {
        emit openChanged();
    }
    if (reopened || values != openValues_ || bypassed != openBypassed_) {
        openValues_ = std::move(values);
        openBypassed_ = bypassed;
        emit openValuesChanged();
    }
}

QString EffectChainEditor::view() const {
    return openId_ == 0 ? QString() : QStringLiteral("%1:%2").arg(chain_).arg(openId_);
}

void EffectChainEditor::setView(const QString& view) {
    const qsizetype colon = view.lastIndexOf(QLatin1Char(':'));
    bool number = false;
    const uint id = colon > 0 ? view.mid(colon + 1).toUInt(&number) : 0U;
    if (!number || id == 0 || id > core::kMaxEffectId) {
        setOpenId(0);
        return;
    }
    setChain(view.left(colon));
    setOpenId(static_cast<int>(id));
}

QString EffectChainEditor::formatValue(int parameter, double value) const {
    const core::EffectParameter* spec = openParameter(parameter);
    return spec != nullptr ? formatEffectValue(*spec, value) : QString();
}

double EffectChainEditor::parseValue(int parameter, const QString& text) const {
    const core::EffectParameter* spec = openParameter(parameter);
    if (spec == nullptr) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    core::ValueReading reading;
    if (const core::Song* song = document_ ? document_->editedSong() : nullptr;
        song != nullptr && song->measureCount() > 0) {
        const auto measure =
            std::min(static_cast<std::size_t>(std::max(0, document_->caretMeasure())),
                     song->measureCount() - 1);
        reading.secondsPerWhole = song->tempoAt(measure).secondsFor(core::Fraction(1));
    }
    const std::optional<double> read = parseEffectValue(*spec, text, reading);
    return read ? *read : std::numeric_limits<double>::quiet_NaN();
}

double EffectChainEditor::share(int parameter, double value) const {
    const core::EffectParameter* spec = openParameter(parameter);
    return spec != nullptr ? effectShare(*spec, value) : 0.0;
}

double EffectChainEditor::valueAt(int parameter, double share) const {
    const core::EffectParameter* spec = openParameter(parameter);
    return spec != nullptr ? effectValueAt(*spec, share) : 0.0;
}

bool EffectChainEditor::preview(int parameter, double value) {
    const core::EffectParameter* spec = openParameter(parameter);
    if (spec == nullptr || !place_ || !document_ || openEffect() == nullptr) {
        return false;
    }
    document_->previewEffect({.place = *place_,
                              .id = openId_,
                              .parameter = static_cast<std::size_t>(parameter),
                              .value = effectLaneClampValue(*spec, value)});
    return true;
}

void EffectChainEditor::endPreview(int parameter) {
    const core::Effect* effect = openEffect();
    if (effect != nullptr && parameter >= 0 &&
        static_cast<std::size_t>(parameter) < effect->values.size()) {
        preview(parameter, effect->values[static_cast<std::size_t>(parameter)]);
    }
}

void EffectChainEditor::commit(int parameter, double value) {
    const core::EffectParameter* spec = openParameter(parameter);
    const int at = open();
    if (spec == nullptr || at < 0 || std::isnan(value)) {
        return;
    }
    const double kept = effectLaneClampValue(*spec, value);
    if (!edit([&](const core::Song& song, core::ChainPlace place) {
            return core::setEffectParameter(song, place, static_cast<std::size_t>(at),
                                            static_cast<std::size_t>(parameter), kept);
        })) {
        // Nothing changed (the drag came back where it started) or it was
        // refused: playback hears the song's value again.
        endPreview(parameter);
    }
}

// ---- Macros (ADR-0413, ADR-0417) -----------------------------------------------

const core::Effect* EffectChainEditor::effectOf(int effectId) const {
    const std::vector<core::Effect>* chain = effects();
    if (chain == nullptr || effectId <= 0) {
        return nullptr;
    }
    const std::optional<std::size_t> at =
        core::effectIndexOf(*chain, static_cast<core::EffectId>(effectId));
    return at && *at < chain->size() ? &(*chain)[*at] : nullptr;
}

QVariantList EffectChainEditor::macrosOf(const Row& row) const {
    const std::span<const core::Macro> table = core::effectMacros(row.kind);
    const std::span<const core::EffectParameter> parameters = core::effectParameters(row.kind);
    QVariantList list;
    list.reserve(row.macroCount);
    for (std::size_t m = 0; m < row.macroCount; ++m) {
        const std::size_t place = row.macros[m];
        const core::Macro& macro = table[place];
        const core::EffectParameter& lead = parameters[macro.moves.front().parameter];
        const double position = static_cast<double>(row.positions[m]);
        // A knob that goes both ways around nothing starts its arc where its
        // lead is nought.
        const core::MacroMove& first = macro.moves.front();
        const double span = first.to - first.from;
        const double origin =
            first.from < 0.0 && first.to > 0.0 && span != 0.0 ? -first.from / span : 0.0;
        list.push_back(QVariantMap{
            {QStringLiteral("name"), formatEffectMacroName(macro.name)},
            {QStringLiteral("place"), -1},
            {QStringLiteral("macroPlace"), static_cast<int>(place)},
            {QStringLiteral("effectId"), static_cast<int>(row.id)},
            {QStringLiteral("position"), position},
            {QStringLiteral("initial"), core::macroDefaultPosition(row.kind, macro)},
            {QStringLiteral("origin"), origin},
            {QStringLiteral("text"),
             formatEffectValue(lead, core::macroLeadValue(row.kind, macro, position))},
            {QStringLiteral("unit"), QStringLiteral("macro")},
            {QStringLiteral("min"), 0.0},
            {QStringLiteral("max"), 1.0},
            {QStringLiteral("steps"), 0},
            {QStringLiteral("choices"), QStringList()},
        });
    }
    return list;
}

QString EffectChainEditor::macroText(int effectId, int macro, double position) const {
    const core::Effect* effect = effectOf(effectId);
    if (effect == nullptr) {
        return {};
    }
    const std::span<const core::Macro> table = core::effectMacros(effect->kind);
    if (macro < 0 || static_cast<std::size_t>(macro) >= table.size()) {
        return {};
    }
    const core::Macro& chosen = table[static_cast<std::size_t>(macro)];
    return formatEffectValue(core::effectParameters(effect->kind)[chosen.moves.front().parameter],
                             core::macroLeadValue(effect->kind, chosen, position));
}

bool EffectChainEditor::previewMacro(int effectId, int macro, double position) {
    const core::Effect* effect = effectOf(effectId);
    if (effect == nullptr || !place_ || !document_ || macro < 0) {
        return false;
    }
    const std::span<const core::Macro> table = core::effectMacros(effect->kind);
    if (static_cast<std::size_t>(macro) >= table.size() || std::isnan(position)) {
        return false;
    }
    const core::MacroValues set =
        core::macroValues(*effect, table[static_cast<std::size_t>(macro)], position);
    for (const core::ParameterValue& one : set.span()) {
        document_->previewEffect({.place = *place_,
                                  .id = static_cast<core::EffectId>(effectId),
                                  .parameter = one.parameter,
                                  .value = one.value});
    }
    return set.count > 0;
}

void EffectChainEditor::endMacroPreview(int effectId, int macro) {
    const core::Effect* effect = effectOf(effectId);
    if (effect == nullptr || !place_ || !document_ || macro < 0) {
        return;
    }
    const std::span<const core::Macro> table = core::effectMacros(effect->kind);
    if (static_cast<std::size_t>(macro) >= table.size()) {
        return;
    }
    // Every parameter the macro could have set goes back to the song's value.
    const core::Macro& chosen = table[static_cast<std::size_t>(macro)];
    const auto back = [&](std::size_t parameter) {
        if (parameter < effect->values.size()) {
            document_->previewEffect({.place = *place_,
                                      .id = static_cast<core::EffectId>(effectId),
                                      .parameter = parameter,
                                      .value = effect->values[parameter]});
        }
    };
    for (const core::MacroMove& move : chosen.moves) {
        back(move.parameter);
    }
    for (const core::MacroSetting& setting : chosen.setup) {
        back(setting.parameter);
    }
}

void EffectChainEditor::commitMacro(int effectId, int macro, double position) {
    const core::Effect* effect = effectOf(effectId);
    if (effect == nullptr || macro < 0 || std::isnan(position)) {
        return;
    }
    const std::optional<std::size_t> at =
        core::effectIndexOf(*effects(), static_cast<core::EffectId>(effectId));
    const std::span<const core::Macro> table = core::effectMacros(effect->kind);
    if (!at || static_cast<std::size_t>(macro) >= table.size()) {
        return;
    }
    // Let go where it began: the macro is there already, whatever the other
    // parameters it moves say (the position is the lead's).
    constexpr double kSame = 1e-6;
    if (std::abs(core::macroPosition(*effect, table[static_cast<std::size_t>(macro)]) - position) <
        kSame) {
        endMacroPreview(effectId, macro);
        return;
    }
    if (!edit([&](const core::Song& song, core::ChainPlace place) {
            return core::setEffectMacro(song, place, *at, static_cast<std::size_t>(macro),
                                        position);
        })) {
        // Nothing changed (the drag came back where it started), or it was
        // refused: playback hears the song's values again.
        endMacroPreview(effectId, macro);
    }
}

void EffectChainEditor::lightMacro(int effectId, int macro) {
    QVariantList lit;
    if (macro >= 0 && effectId > 0 && static_cast<core::EffectId>(effectId) == openId_) {
        if (const core::Effect* effect = effectOf(effectId)) {
            const std::span<const core::Macro> table = core::effectMacros(effect->kind);
            if (static_cast<std::size_t>(macro) < table.size()) {
                for (const core::MacroMove& move : table[static_cast<std::size_t>(macro)].moves) {
                    lit.push_back(static_cast<int>(move.parameter));
                }
            }
        }
    }
    if (lit != lit_) {
        lit_ = std::move(lit);
        emit litChanged();
    }
}

QVariantList EffectChainEditor::lit() const {
    return lit_;
}

void EffectChainEditor::setOpenBypassed(bool bypassed) {
    if (const int at = open(); at >= 0) {
        setBypassed(at, bypassed);
    }
}

std::vector<std::size_t> EffectChainEditor::sectionPlaces(int section) const {
    std::vector<std::size_t> places;
    if (section < 0 || section >= openSections_.size()) {
        return places;
    }
    const QVariantList parameters =
        openSections_[section].toMap().value(QStringLiteral("parameters")).toList();
    places.reserve(static_cast<std::size_t>(parameters.size()));
    for (const QVariant& parameter : parameters) {
        places.push_back(
            static_cast<std::size_t>(parameter.toMap().value(QStringLiteral("place")).toInt()));
    }
    return places;
}

void EffectChainEditor::resetOpen() {
    if (const int at = open(); at >= 0) {
        edit([&](const core::Song& song, core::ChainPlace place) {
            return core::resetEffect(song, place, static_cast<std::size_t>(at));
        });
    }
}

bool EffectChainEditor::sectionAtDefaults(int section) const {
    const core::Effect* effect = openEffect();
    const std::vector<std::size_t> places = sectionPlaces(section);
    return effect == nullptr || places.empty() || core::effectAtDefaults(*effect, places);
}

void EffectChainEditor::resetSection(int section) {
    const int at = open();
    const std::vector<std::size_t> places = sectionPlaces(section);
    if (at >= 0 && !places.empty()) {
        edit([&](const core::Song& song, core::ChainPlace place) {
            return core::resetEffect(song, place, static_cast<std::size_t>(at), places);
        });
    }
}

int EffectChainEditor::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant EffectChainEditor::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
        return {};
    }
    const Row& row = rows_[static_cast<std::size_t>(index.row())];
    switch (role) {
    case KindRole:
        return QString::fromUtf8(core::nameOf(row.kind));
    case NameRole:
    case Qt::DisplayRole:
        return formatEffectName(row.kind);
    case BypassedRole:
        return row.bypassed;
    case MovesRole:
        return row.moves;
    case AudibleRole:
        return row.audible;
    case EffectIdRole:
        return static_cast<int>(row.id);
    case MacroCountRole:
        return static_cast<int>(row.macroCount);
    case MacrosRole:
        return macrosOf(row);
    default:
        return {};
    }
}

QHash<int, QByteArray> EffectChainEditor::roleNames() const {
    return {
        {KindRole, "kind"},
        {NameRole, "name"},
        {BypassedRole, "bypassed"},
        {MovesRole, "moves"},
        {AudibleRole, "audible"},
        {EffectIdRole, "effectId"},
        {MacroCountRole, "macroCount"},
        {MacrosRole, "macros"},
    };
}

} // namespace ghostnote::app
