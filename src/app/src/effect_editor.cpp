// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_editor.hpp"

#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/parameter_text.hpp>

#include "effect_pages.hpp"
#include "effect_view.hpp"
#include "failure_text.hpp"
#include "mix_lane.hpp"
#include "score_document.hpp"
#include "song_memory.hpp"
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

EffectEditor::EffectEditor(QObject* parent) : QAbstractListModel(parent) {}

EffectEditor::Row EffectEditor::rowOf(const core::Effect& effect) {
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
        row.positions[m] = static_cast<float>(core::macroPosition(effect, table[face.places[m]]));
    }
    return row;
}

void EffectEditor::hearPart(core::EffectId /*id*/, std::optional<std::size_t> /*part*/) {}

core::ValueReading EffectEditor::valueReading() const {
    return {};
}

bool EffectEditor::editOpen(const OpenEdit& /*make*/) {
    return false;
}

bool EffectEditor::editBand(const BandEdit& edit) {
    using Kind = BandEdit::Kind;
    return editOpen([&edit](const core::Song& song, core::ChainPlace place, std::size_t index) {
        switch (edit.kind) {
        case Kind::Add:
            return core::addEqBand(song, place, index, edit.value);
        case Kind::Change:
            return core::changeEqBand(song, place, index, edit.band, edit.value);
        case Kind::Remove:
            break;
        }
        return core::removeEqBand(song, place, index, edit.band);
    });
}

void EffectEditor::hearEnd(core::EffectId id, std::size_t parameter, bool edited) {
    if (edited) {
        return; // the edited song replaces what was heard
    }
    const core::Effect* effect = effectWithId(id);
    if (effect == nullptr || parameter >= effect->values.size()) {
        return;
    }
    const std::span<const core::EffectParameter> parameters = core::effectParameters(effect->kind);
    if (parameter < parameters.size()) {
        hearValue(id, parameter,
                  effectLaneClampValue(parameters[parameter], effect->values[parameter]));
    }
}

void EffectEditor::setCurrent(int current) {
    const int chosen = rows_.empty() ? -1 : std::clamp(current, -1, count() - 1);
    currentId_ = chosen < 0 ? 0 : rows_[static_cast<std::size_t>(chosen)].id;
    if (current_ != chosen) {
        current_ = chosen;
        emit currentChanged();
    }
}

bool EffectEditor::currentBypassed() const noexcept {
    return current_ >= 0 && current_ < count() &&
           rows_[static_cast<std::size_t>(current_)].bypassed;
}

QString EffectEditor::currentName() const {
    const std::optional<Row> row = currentRow();
    return row ? formatEffectName(row->kind) : QString();
}

std::optional<EffectEditor::Row> EffectEditor::currentRow() const {
    if (current_ < 0 || current_ >= count()) {
        return std::nullopt;
    }
    return rows_[static_cast<std::size_t>(current_)];
}

int EffectEditor::rowOfId(core::EffectId id) const noexcept {
    if (id == 0) {
        return -1;
    }
    const auto found = std::ranges::find(rows_, id, &Row::id);
    return found == rows_.end() ? -1 : static_cast<int>(found - rows_.begin());
}

// ---- The rows ------------------------------------------------------------------

void EffectEditor::showRows(std::vector<Row> rows, bool placeMoved,
                            const std::function<void()>& placeShown) {
    const bool countMoved = rows.size() != rows_.size();
    // The open effect taken out of the list shown closes its view.
    const bool openGone = !placeMoved && openId_ != 0 && rowOfId(openId_) >= 0 &&
                          std::ranges::find(rows, openId_, &Row::id) == rows.end();
    const std::optional<Row> currentWas = currentRow();
    const int currentAt = current_;
    if (placeMoved) {
        // Another place: its cards are made afresh.
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
        current_ = -1;
        currentId_ = 0;
        if (placeShown) {
            placeShown();
        }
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
            renumbered(row + 1, count() - 1);
        } else {
            beginRemoveRows({}, row, row);
            rows_ = std::move(rows);
            endRemoveRows();
            renumbered(row, count() - 1);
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

void EffectEditor::syncSameCount(std::vector<Row> rows) {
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
            renumbered(static_cast<int>(first), static_cast<int>(last));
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

void EffectEditor::renumbered(int first, int last) {
    if (first <= last) {
        emit dataChanged(index(first), index(last), {RowRole});
    }
}

void EffectEditor::setBypassed(int index, bool bypassed) {
    if (index < 0 || index >= count()) {
        return;
    }
    writeBypass(rows_[static_cast<std::size_t>(index)].id, bypassed);
}

void EffectEditor::setValue(int index, const QString& parameter, double value) {
    if (index < 0 || index >= count()) {
        return;
    }
    const Row& row = rows_[static_cast<std::size_t>(index)];
    const std::optional<std::size_t> found =
        core::parameterIndex(row.kind, parameter.toStdString());
    if (!found) {
        return;
    }
    writeValue(row.id, *found, value);
}

// ---- The full view (ADR-0413) ----------------------------------------------

void EffectEditor::setOpenId(int id) {
    const core::EffectId wanted = id > 0 ? static_cast<core::EffectId>(id) : 0;
    if (openId_ == wanted) {
        return;
    }
    // What a hand holds is of the effect that shows: kept or let go before
    // another does, or playback would go on with it.
    if (openEffect() != nullptr) {
        emit historyStepping();
    }
    openAs(wanted);
}

void EffectEditor::openAs(core::EffectId wanted) {
    if (openId_ == wanted) {
        return;
    }
    endPresetPreview();
    openId_ = wanted;
    if (!lit_.isEmpty()) {
        lit_.clear();
        emit litChanged();
    }
    emit viewChanged();
    syncOpen(true);
}

int EffectEditor::open() const noexcept {
    return rowOfId(openId_);
}

const core::Effect* EffectEditor::openEffect() const {
    return open() >= 0 ? effectWithId(openId_) : nullptr;
}

void EffectEditor::soloOpen(std::optional<std::size_t> part) {
    if (openEffect() == nullptr) {
        return;
    }
    hearPart(openId_, part);
}

const core::EffectParameter* EffectEditor::openParameter(int parameter) const {
    if (!openKind_ || parameter < 0) {
        return nullptr;
    }
    const std::span<const core::EffectParameter> parameters = core::effectParameters(*openKind_);
    return static_cast<std::size_t>(parameter) < parameters.size()
               ? &parameters[static_cast<std::size_t>(parameter)]
               : nullptr;
}

QString EffectEditor::openKind() const {
    return openKind_ ? QString::fromUtf8(core::nameOf(*openKind_)) : QString();
}

QString EffectEditor::openName() const {
    return openKind_ ? formatEffectName(*openKind_) : QString();
}

bool EffectEditor::openBypassed() const {
    return openBypassed_;
}

QVariantList EffectEditor::openMacros() const {
    const int at = open();
    return at >= 0 ? macrosOf(rows_[static_cast<std::size_t>(at)]) : QVariantList();
}

bool EffectEditor::openAtDefaults() const {
    const core::Effect* effect = openEffect();
    return effect == nullptr || core::effectAtDefaults(*effect, {}, ownStart(effect->kind));
}

std::vector<double> EffectEditor::ownStart(core::EffectKind kind) const {
    if (!defaultsOffered()) {
        return {};
    }
    const std::optional<EffectPresetStore::Entry> own = store_->defaultOf(kind);
    if (!own || !own->preset) {
        return {};
    }
    const std::span<const double> values = core::presetValues(*own->preset);
    if (values.size() != core::effectParameters(kind).size()) {
        return {};
    }
    return {values.begin(), values.end()};
}

namespace {

// A parameter as the window's knobs, switches and choices need it.
// `own`: its name without the band it is of, for a page that says which.
QVariantMap shownParameter(core::EffectKind kind, std::size_t place, bool own = false) {
    const core::EffectParameter& parameter = core::effectParameters(kind)[place];
    QStringList choices;
    for (std::size_t c = 0; c < parameter.choices.size(); ++c) {
        choices.push_back(formatEffectValue(parameter, static_cast<double>(c)));
    }
    const bool discrete = parameter.unit == core::ParameterUnit::Switch ||
                          parameter.unit == core::ParameterUnit::Choice;
    QVariantMap shown{
        {QStringLiteral("place"), static_cast<int>(place)},
        {QStringLiteral("name"),
         own ? formatEffectFieldName(kind, place) : formatEffectParamName(kind, place)},
        {QStringLiteral("unit"), QString::fromUtf8(core::nameOf(parameter.unit))},
        {QStringLiteral("min"), parameter.min},
        {QStringLiteral("max"), parameter.max},
        {QStringLiteral("initial"), parameter.initial},
        {QStringLiteral("choices"), choices},
        {QStringLiteral("steps"),
         discrete ? static_cast<int>(parameter.max - parameter.min) + 1 : 0},
    };
    // An equaliser band's shape is drawn: by its native name.
    if (kind == core::EffectKind::Equalizer && parameter.name.ends_with("-shape")) {
        QStringList shapes;
        for (const std::string_view name : parameter.choices) {
            shapes.push_back(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())));
        }
        shown.insert(QStringLiteral("shapes"), shapes);
    }
    return shown;
}

} // namespace

QVariantList EffectEditor::openPages() const {
    if (!openKind_) {
        return {};
    }
    if (openPages_.isEmpty()) {
        for (const EffectPage& page : effectPages(*openKind_)) {
            openPages_.push_back(QVariantMap{
                {QStringLiteral("title"), page.title},
                {QStringLiteral("group"), page.group},
                {QStringLiteral("rows"), static_cast<int>(page.rows.size())},
            });
        }
    }
    return openPages_;
}

QVariantList EffectEditor::pageRows(int page) const {
    QVariantList rows;
    if (!openKind_) {
        return rows;
    }
    if (page < 0) {
        // An equaliser without a band chosen: what is of all of them.
        if (openKind_ == core::EffectKind::Equalizer) {
            using P = core::EqParameter;
            rows.push_back(QVariant(QVariantList{shownParameter(*openKind_, P::kOutput),
                                                 shownParameter(*openKind_, P::kWarmth),
                                                 shownParameter(*openKind_, P::kAutoGain)}));
        }
        return rows;
    }
    const std::vector<EffectPage> pages = effectPages(*openKind_);
    if (static_cast<std::size_t>(page) >= pages.size()) {
        return rows;
    }
    for (const auto& places : pages[static_cast<std::size_t>(page)].rows) {
        QVariantList row;
        row.reserve(static_cast<qsizetype>(places.size()));
        for (const std::size_t place : places) {
            row.push_back(
                shownParameter(*openKind_, place, openKind_ == core::EffectKind::Equalizer));
        }
        rows.push_back(QVariant(row));
    }
    return rows;
}

bool EffectEditor::pageAtDefaults(int page) const {
    const core::Effect* effect = openEffect();
    if (!openKind_ || effect == nullptr || page < 0) {
        return true;
    }
    const std::vector<EffectPage> pages = effectPages(*openKind_);
    if (static_cast<std::size_t>(page) >= pages.size()) {
        return true;
    }
    std::vector<std::size_t> places;
    for (const auto& row : pages[static_cast<std::size_t>(page)].rows) {
        places.insert(places.end(), row.begin(), row.end());
    }
    return core::effectAtDefaults(*effect, places, ownStart(effect->kind));
}

void EffectEditor::syncOpen(bool placeShown) {
    const core::Effect* effect = openEffect();
    const std::optional<core::EffectKind> kind =
        effect != nullptr ? std::optional<core::EffectKind>(effect->kind) : std::nullopt;
    bool reopened = placeShown;
    if (kind != openKind_) {
        openKind_ = kind;
        openSections_.clear();
        openPages_.clear();
        if (kind) {
            for (const EffectSection& section : effectSections(*kind)) {
                QVariantList shown;
                shown.reserve(static_cast<qsizetype>(section.parameters.size()));
                for (const std::size_t p : section.parameters) {
                    shown.push_back(shownParameter(*kind, p));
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
    // A delay's or a reverb's time in note values moves with the tempo where
    // the caret is, which its view draws.
    double whole = 0.0;
    if (kind == core::EffectKind::Delay || kind == core::EffectKind::Reverb) {
        whole = secondsPerWhole();
    }
    const bool tempoMoved = whole != openWhole_;
    openWhole_ = whole;
    // Another effect, with the same values or not, has its own preset and A/B.
    QString key = effect != nullptr ? keptKey(openId_) : QString{};
    const bool other = key != openKey_;
    openKey_ = std::move(key);
    if (reopened) {
        emit openChanged();
    }
    if (reopened || tempoMoved || other || values != openValues_ || bypassed != openBypassed_) {
        openValues_ = std::move(values);
        openBypassed_ = bypassed;
        emit openValuesChanged();
        emit presetChanged();
    }
}

QString EffectEditor::formatValue(int parameter, double value) const {
    const core::EffectParameter* spec = openParameter(parameter);
    return spec != nullptr ? withLocalDecimals(formatEffectValue(*spec, value)) : QString();
}

double EffectEditor::parseValue(int parameter, const QString& text) const {
    const core::EffectParameter* spec = openParameter(parameter);
    if (spec == nullptr) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const std::optional<double> read = parseEffectValue(*spec, text, valueReading());
    return read ? *read : std::numeric_limits<double>::quiet_NaN();
}

double EffectEditor::share(int parameter, double value) const {
    const core::EffectParameter* spec = openParameter(parameter);
    return spec != nullptr ? effectShare(*spec, value) : 0.0;
}

double EffectEditor::valueAt(int parameter, double share) const {
    const core::EffectParameter* spec = openParameter(parameter);
    return spec != nullptr ? effectValueAt(*spec, share) : 0.0;
}

bool EffectEditor::preview(int parameter, double value) {
    const core::EffectParameter* spec = openParameter(parameter);
    if (spec == nullptr || openEffect() == nullptr) {
        return false;
    }
    return hearValue(openId_, static_cast<std::size_t>(parameter),
                     effectLaneClampValue(*spec, value));
}

void EffectEditor::endPreview(int parameter) {
    if (parameter >= 0 && openEffect() != nullptr) {
        hearEnd(openId_, static_cast<std::size_t>(parameter), false);
    }
}

void EffectEditor::gestureDone(int parameter) {
    if (parameter >= 0 && openEffect() != nullptr) {
        hearEnd(openId_, static_cast<std::size_t>(parameter), true);
    }
}

void EffectEditor::commit(int parameter, double value) {
    const core::EffectParameter* spec = openParameter(parameter);
    if (spec == nullptr || open() < 0 || std::isnan(value)) {
        return;
    }
    const double kept = effectLaneClampValue(*spec, value);
    // The edit first, then what was heard is over: nothing changed (the drag
    // came back where it started) or it was refused, and playback hears the
    // song's value again.
    const bool changed = writeValue(openId_, static_cast<std::size_t>(parameter), kept);
    hearEnd(openId_, static_cast<std::size_t>(parameter), changed);
}

// ---- Macros (ADR-0413, ADR-0417) -----------------------------------------------

QVariantList EffectEditor::macrosOf(const Row& row) {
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
            {QStringLiteral("text"), withLocalDecimals(formatEffectValue(
                                         lead, core::macroLeadValue(row.kind, macro, position)))},
            {QStringLiteral("unit"), QStringLiteral("macro")},
            {QStringLiteral("min"), 0.0},
            {QStringLiteral("max"), 1.0},
            {QStringLiteral("steps"), 0},
            {QStringLiteral("choices"), QStringList()},
        });
    }
    return list;
}

QString EffectEditor::macroText(int effectId, int macro, double position) const {
    const core::Effect* effect =
        effectId > 0 ? effectWithId(static_cast<core::EffectId>(effectId)) : nullptr;
    if (effect == nullptr) {
        return {};
    }
    const std::span<const core::Macro> table = core::effectMacros(effect->kind);
    if (macro < 0 || static_cast<std::size_t>(macro) >= table.size()) {
        return {};
    }
    const core::Macro& chosen = table[static_cast<std::size_t>(macro)];
    return withLocalDecimals(
        formatEffectValue(core::effectParameters(effect->kind)[chosen.moves.front().parameter],
                          core::macroLeadValue(effect->kind, chosen, position)));
}

bool EffectEditor::previewMacro(int effectId, int macro, double position) {
    const core::Effect* effect =
        effectId > 0 ? effectWithId(static_cast<core::EffectId>(effectId)) : nullptr;
    if (effect == nullptr || macro < 0) {
        return false;
    }
    const std::span<const core::Macro> table = core::effectMacros(effect->kind);
    if (static_cast<std::size_t>(macro) >= table.size() || std::isnan(position)) {
        return false;
    }
    const core::MacroValues set =
        core::macroValues(*effect, table[static_cast<std::size_t>(macro)], position);
    bool heard = false;
    for (const core::ParameterValue& one : set.span()) {
        heard = hearValue(static_cast<core::EffectId>(effectId), one.parameter, one.value) || heard;
    }
    return heard && set.count > 0;
}

void EffectEditor::endMacroPreview(int effectId, int macro) {
    const core::Effect* effect =
        effectId > 0 ? effectWithId(static_cast<core::EffectId>(effectId)) : nullptr;
    if (effect == nullptr || macro < 0) {
        return;
    }
    const std::span<const core::Macro> table = core::effectMacros(effect->kind);
    if (static_cast<std::size_t>(macro) >= table.size()) {
        return;
    }
    // Every parameter the macro could have set goes back to the song's value.
    endMacroHearing(static_cast<core::EffectId>(effectId), table[static_cast<std::size_t>(macro)],
                    false);
}

void EffectEditor::endMacroHearing(core::EffectId id, const core::Macro& macro, bool edited) {
    for (const core::MacroMove& move : macro.moves) {
        hearEnd(id, move.parameter, edited);
    }
    for (const core::MacroSetting& setting : macro.setup) {
        hearEnd(id, setting.parameter, edited);
    }
}

void EffectEditor::commitMacro(int effectId, int macro, double position) {
    const core::Effect* effect =
        effectId > 0 ? effectWithId(static_cast<core::EffectId>(effectId)) : nullptr;
    if (effect == nullptr || macro < 0 || std::isnan(position)) {
        return;
    }
    const std::span<const core::Macro> table = core::effectMacros(effect->kind);
    if (static_cast<std::size_t>(macro) >= table.size()) {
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
    // The edit first, then what was heard is over (nothing changed, or it was
    // refused: playback hears the song's values again).
    const bool changed = writeMacro(static_cast<core::EffectId>(effectId),
                                    static_cast<std::size_t>(macro), position);
    endMacroHearing(static_cast<core::EffectId>(effectId), table[static_cast<std::size_t>(macro)],
                    changed);
}

void EffectEditor::lightMacro(int effectId, int macro) {
    QVariantList lit;
    if (macro >= 0 && effectId > 0 && static_cast<core::EffectId>(effectId) == openId_) {
        if (const core::Effect* effect = effectWithId(static_cast<core::EffectId>(effectId))) {
            const std::span<const core::Macro> table = core::effectMacros(effect->kind);
            if (static_cast<std::size_t>(macro) < table.size()) {
                for (const core::MacroMove& move : table[static_cast<std::size_t>(macro)].moves) {
                    lit.push_back(static_cast<int>(move.parameter));
                }
            }
        }
    }
    setLit(std::move(lit));
}

QVariantList EffectEditor::lit() const {
    return lit_;
}

void EffectEditor::setLit(QVariantList lit) {
    if (lit != lit_) {
        lit_ = std::move(lit);
        emit litChanged();
    }
}

void EffectEditor::setMarks(QVariantList marks) {
    if (marks != openMarks_) {
        openMarks_ = std::move(marks);
        emit marksChanged();
    }
}

QString EffectEditor::meterPoint(const QString& chainPoint, const QString& side) const {
    return !chainPoint.isEmpty() && openId_ > 0
               ? chainPoint + QLatin1Char(':') + side + QLatin1Char(':') + QString::number(openId_)
               : QString();
}

QString EffectEditor::reductionPoint(const QString& chainPoint) const {
    return chainPoint;
}

QString EffectEditor::rigKnobText(const QString& /*knob*/, int /*which*/, double /*value*/) const {
    return {};
}

bool EffectEditor::previewRigKnob(const QString& /*knob*/, int /*which*/, double /*value*/) {
    return false;
}

void EffectEditor::endRigKnob(const QString& /*knob*/, int /*which*/) {}

void EffectEditor::commitRigKnob(const QString& /*knob*/, int /*which*/, double /*value*/) {}

void EffectEditor::takeBack(const QString& /*knob*/, int /*which*/) {}

void EffectEditor::giveToRig(const QString& /*knob*/, int /*which*/) {}

void EffectEditor::touchKnob(const QString& /*knob*/, int /*which*/) {}

void EffectEditor::setOpenBypassed(bool bypassed) {
    if (const int at = open(); at >= 0) {
        setBypassed(at, bypassed);
    }
}

std::vector<std::size_t> EffectEditor::sectionPlaces(int section) const {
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

void EffectEditor::resetOpen() {
    const core::Effect* effect = openEffect();
    if (open() >= 0 && effect != nullptr) {
        writeReset(openId_, {}, ownStart(effect->kind));
    }
}

bool EffectEditor::sectionAtDefaults(int section) const {
    const core::Effect* effect = openEffect();
    const std::vector<std::size_t> places = sectionPlaces(section);
    return effect == nullptr || places.empty() ||
           core::effectAtDefaults(*effect, places, ownStart(effect->kind));
}

void EffectEditor::resetSection(int section) {
    const std::vector<std::size_t> places = sectionPlaces(section);
    const core::Effect* effect = openEffect();
    if (open() >= 0 && effect != nullptr && !places.empty()) {
        writeReset(openId_, places, ownStart(effect->kind));
    }
}

int EffectEditor::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant EffectEditor::data(const QModelIndex& index, int role) const {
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
    case RowRole:
        return index.row();
    default:
        return {};
    }
}

QHash<int, QByteArray> EffectEditor::roleNames() const {
    return {
        {KindRole, "kind"},
        {NameRole, "name"},
        {BypassedRole, "bypassed"},
        {MovesRole, "moves"},
        {AudibleRole, "audible"},
        {EffectIdRole, "effectId"},
        {MacroCountRole, "macroCount"},
        {MacrosRole, "macros"},
        {RowRole, "row"},
    };
}

// ---- Presets and A/B (ADR-0413, sections 6 and 7; ADR-0457) ---------------------------

bool EffectEditor::writeValues(core::EffectId /*id*/,
                               std::span<const core::ParameterValue> /*values*/,
                               std::string_view /*name*/) {
    return false;
}

ScoreDocument* EffectEditor::songDocument() const {
    return property("document").value<ScoreDocument*>();
}

QString EffectEditor::keptKey(core::EffectId id) const {
    const QString place = presetPlace();
    return place.isEmpty() ? QString{} : QStringLiteral("%1:%2").arg(place).arg(id);
}

const KeptEffect* EffectEditor::keptOf(core::EffectId id) const {
    const core::Effect* effect = effectWithId(id);
    const QString key = effect != nullptr ? keptKey(id) : QString{};
    ScoreDocument* document = songDocument();
    if (key.isEmpty() || document == nullptr) {
        return nullptr;
    }
    const auto& kept = SongMemory::of(*document).effects;
    const auto found = kept.find(key.toStdString());
    return found != kept.end() && found->second->kind == effect->kind ? found->second.get()
                                                                      : nullptr;
}

std::shared_ptr<KeptEffect> EffectEditor::openKept(bool make) {
    const core::Effect* effect = openEffect();
    const QString key = effect != nullptr ? keptKey(openId_) : QString{};
    ScoreDocument* document = songDocument();
    if (key.isEmpty() || document == nullptr) {
        return nullptr;
    }
    auto& kept = SongMemory::of(*document).effects;
    const auto found = kept.find(key.toStdString());
    if (found != kept.end() && found->second->kind == effect->kind) {
        return found->second;
    }
    if (!make) {
        return nullptr;
    }
    // A new effect, or another kind under an identifier used before.
    auto made = std::make_shared<KeptEffect>();
    made->kind = effect->kind;
    kept[key.toStdString()] = made;
    return made;
}

QString EffectEditor::openPreset() const {
    const KeptEffect* kept = openKept();
    return kept != nullptr ? kept->preset : QString{};
}

bool EffectEditor::openPresetMine() const {
    const KeptEffect* kept = openKept();
    // Deleted from another song's window, it is no file to write over.
    return kept != nullptr && !kept->presetFile.isEmpty() && store_->holds(kept->presetFile);
}

bool EffectEditor::openPresetEdited() const {
    const KeptEffect* kept = openKept();
    const core::Effect* effect = openEffect();
    return kept != nullptr && effect != nullptr && !kept->preset.isEmpty() &&
           effect->values != kept->presetValues;
}

QString EffectEditor::abSide() const {
    return onB(openId_) ? QStringLiteral("B") : QStringLiteral("A");
}

bool EffectEditor::onB(core::EffectId id) const {
    const KeptEffect* kept = keptOf(id);
    return kept != nullptr && kept->onB;
}

EffectSetting EffectEditor::openSetting() const {
    const core::Effect* effect = openEffect();
    return {.values = effect != nullptr ? effect->values : std::vector<double>{},
            .macros = {},
            .circuit = {}};
}

bool EffectEditor::writeOpenSetting(const EffectSetting& setting) {
    return writeOpenValues(setting.values, core::edit_names::kChangeEffect);
}

void EffectEditor::forgetPresets() {
    endPresetPreview();
    presetList_.clear();
    emit presetChanged();
}

bool EffectEditor::changeOpen(std::span<const core::ParameterValue> values) {
    return openId_ != 0 && !values.empty() && writeValues(openId_, values, "Change effect");
}

bool EffectEditor::writeOpenValues(std::span<const double> values, std::string_view name) {
    std::vector<core::ParameterValue> set;
    set.reserve(values.size());
    for (std::size_t p = 0; p < values.size(); ++p) {
        set.push_back({.parameter = p, .value = values[p]});
    }
    return writeValues(openId_, set, name);
}

void EffectEditor::hearValues(core::EffectId id, std::span<const double> values,
                              std::vector<bool>& heard) {
    const core::Effect* effect = effectWithId(id);
    if (effect == nullptr) {
        return;
    }
    const std::size_t count = std::min(values.size(), effect->values.size());
    if (heard.size() < count) {
        heard.resize(count, false);
    }
    for (std::size_t p = 0; p < count; ++p) {
        // What the song has already sounds; only what differs, or was handed
        // over by the preset heard before, is handed now.
        if ((values[p] != effect->values[p] || heard[p]) && hearValue(id, p, values[p])) {
            heard[p] = true;
        }
    }
}

void EffectEditor::endHearing(core::EffectId id, std::vector<bool>& heard, bool edited) {
    for (std::size_t p = 0; p < heard.size(); ++p) {
        if (heard[p]) {
            hearEnd(id, p, edited);
        }
    }
    heard.clear();
}

QVariantList EffectEditor::presetList(const QString& search) {
    endPresetPreview();
    presetList_.clear();
    QVariantList rows;
    const core::Effect* effect = openEffect();
    if (effect == nullptr || !presetsOffered()) {
        return rows;
    }
    presetList_ = store_->effectPresets(effect->kind, search);
    rows.reserve(static_cast<qsizetype>(presetList_.size()));
    for (std::size_t r = 0; r < presetList_.size(); ++r) {
        const EffectPresetStore::Entry& entry = presetList_[r];
        rows.push_back(QVariantMap{
            {QStringLiteral("row"), static_cast<int>(r)},
            {QStringLiteral("title"), entry.title},
            {QStringLiteral("tags"), entry.tags.join(QStringLiteral(", "))},
            {QStringLiteral("mine"), entry.source == EffectPresetStore::Source::Player},
            {QStringLiteral("usable"), entry.usable()},
            {QStringLiteral("problem"), entry.problem},
        });
    }
    return rows;
}

bool EffectEditor::previewPreset(int row) {
    const core::Effect* effect = openEffect();
    if (effect == nullptr || row < 0 || static_cast<std::size_t>(row) >= presetList_.size()) {
        return false;
    }
    const std::vector<double> values =
        EffectPresetStore::valuesFor(presetList_[static_cast<std::size_t>(row)], *effect);
    if (values.empty()) {
        return false;
    }
    if (presetHeardId_ != openId_) {
        endPresetPreview();
        presetHeardId_ = openId_;
    }
    hearValues(openId_, values, presetHeard_);
    return true;
}

void EffectEditor::endPresetPreview() {
    if (presetHeardId_ != 0) {
        endHearing(presetHeardId_, presetHeard_, false);
        presetHeardId_ = 0;
    }
}

bool EffectEditor::choosePreset(int row) {
    const core::Effect* effect = openEffect();
    if (effect == nullptr || row < 0 || static_cast<std::size_t>(row) >= presetList_.size()) {
        return false;
    }
    const EffectPresetStore::Entry entry = presetList_[static_cast<std::size_t>(row)];
    const std::vector<double> values = EffectPresetStore::valuesFor(entry, *effect);
    if (values.empty()) {
        return false;
    }
    const core::EffectId id = openId_;
    const bool changed = writeOpenValues(values, core::edit_names::kApplyPreset);
    if (presetHeardId_ == id) {
        endHearing(id, presetHeard_, changed);
        presetHeardId_ = 0;
    }
    effect = openEffect();
    const std::shared_ptr<KeptEffect> kept = openKept(true);
    if (effect == nullptr || kept == nullptr) {
        return changed;
    }
    kept->preset = entry.title;
    kept->presetFile = entry.source == EffectPresetStore::Source::Player ? entry.file : QString{};
    kept->presetValues = effect->values;
    kept->presetTags = entry.preset ? entry.preset->tags : std::vector<std::string>{};
    emit presetChanged();
    return true;
}

bool EffectEditor::savePreset() {
    const std::shared_ptr<KeptEffect> kept = openKept(false);
    const core::Effect* effect = openEffect();
    if (kept == nullptr || effect == nullptr || !openPresetMine()) {
        return false;
    }
    try {
        const core::PresetFile preset =
            core::effectPresetOf(*effect, kept->preset.toStdString(), kept->presetTags);
        auto saved = store_->save(preset, kept->presetFile);
        if (!saved) {
            emit presetFailed(saved.error());
            return false;
        }
    } catch (const std::invalid_argument& refused) {
        emit presetFailed(failureText(refused));
        return false;
    }
    kept->presetValues = effect->values;
    emit presetChanged();
    return true;
}

bool EffectEditor::hasPreset(const QString& name) {
    const core::Effect* effect = openEffect();
    return effect != nullptr && presetsOffered() &&
           store_->playersNamed(effect->kind, name.trimmed()).has_value();
}

bool EffectEditor::savePresetAs(const QString& name, const QString& tags) {
    const core::Effect* effect = openEffect();
    const QString title = name.trimmed();
    if (effect == nullptr) {
        return false;
    }
    if (title.isEmpty() || title.toUtf8().size() > static_cast<qsizetype>(core::kMaxPresetName)) {
        emit presetFailed(tr("A preset needs a name of 1 to %1 characters.")
                              .arg(static_cast<int>(core::kMaxPresetName)));
        return false;
    }
    const std::optional<EffectPresetStore::Entry> had = store_->playersNamed(effect->kind, title);
    core::PresetFile preset;
    try {
        std::vector<std::string> words = core::presetTags(tags.toStdString());
        // The player's default stays their default when it is written over.
        const std::string mine(EffectPresetStore::kDefaultTag);
        if (had && had->preset &&
            std::ranges::find(had->preset->tags, mine) != had->preset->tags.end() &&
            std::ranges::find(words, mine) == words.end()) {
            words.push_back(mine);
        }
        preset = core::effectPresetOf(*effect, title.toStdString(), std::move(words));
    } catch (const std::invalid_argument& refused) {
        emit presetFailed(failureText(refused));
        return false;
    }
    auto saved = store_->save(preset, had ? had->file : QString{});
    if (!saved) {
        emit presetFailed(saved.error());
        return false;
    }
    const std::shared_ptr<KeptEffect> kept = openKept(true);
    if (kept != nullptr) {
        kept->preset = title;
        kept->presetFile = *saved;
        kept->presetValues = effect->values;
        kept->presetTags = preset.tags;
    }
    emit presetChanged();
    return true;
}

bool EffectEditor::removePreset(int row) {
    if (row < 0 || static_cast<std::size_t>(row) >= presetList_.size()) {
        return false;
    }
    const EffectPresetStore::Entry& entry = presetList_[static_cast<std::size_t>(row)];
    if (entry.source != EffectPresetStore::Source::Player) {
        return false;
    }
    const QString file = entry.file;
    if (auto removed = store_->remove(file); !removed) {
        emit presetFailed(removed.error());
        return false;
    }
    forgetFile(file);
    presetList_.clear();
    emit presetChanged();
    return true;
}

void EffectEditor::forgetFile(const QString& file) {
    ScoreDocument* document = songDocument();
    if (document == nullptr) {
        return;
    }
    for (auto& each : SongMemory::of(*document).effects) {
        if (each.second->presetFile == file) {
            each.second->presetFile.clear(); // no longer a file Save writes over
        }
    }
}

bool EffectEditor::openHasDefault() const {
    const core::Effect* effect = openEffect();
    return effect != nullptr && defaultsOffered() && store_->defaultOf(effect->kind).has_value();
}

bool EffectEditor::saveDefault() {
    const core::Effect* effect = openEffect();
    if (effect == nullptr || !defaultsOffered()) {
        return false;
    }
    const std::optional<EffectPresetStore::Entry> had = store_->defaultOf(effect->kind);
    try {
        const std::string title = had ? had->preset->name : tr("My default").toStdString();
        const core::PresetFile preset = core::effectPresetOf(
            *effect, title, std::vector<std::string>{std::string(EffectPresetStore::kDefaultTag)});
        auto saved = store_->save(preset, had ? had->file : QString{});
        if (!saved) {
            emit presetFailed(saved.error());
            return false;
        }
    } catch (const std::invalid_argument& refused) {
        emit presetFailed(failureText(refused));
        return false;
    }
    presetList_.clear();
    emit presetChanged();
    // What Reset goes back to is this now.
    emit openValuesChanged();
    return true;
}

bool EffectEditor::clearDefault() {
    const core::Effect* effect = openEffect();
    if (effect == nullptr || !defaultsOffered()) {
        return false;
    }
    const std::optional<EffectPresetStore::Entry> had = store_->defaultOf(effect->kind);
    if (!had) {
        return false;
    }
    if (auto removed = store_->remove(had->file); !removed) {
        emit presetFailed(removed.error());
        return false;
    }
    forgetFile(had->file);
    presetList_.clear();
    emit presetChanged();
    emit openValuesChanged();
    return true;
}

void EffectEditor::switchAB() {
    const core::Effect* effect = openEffect();
    const std::shared_ptr<KeptEffect> kept = openKept(true);
    if (effect == nullptr || kept == nullptr) {
        return;
    }
    const bool toB = !kept->onB;
    EffectSetting shown = openSetting();
    if (kept->other.values.empty()) {
        // The first switch: both settings start as the one shown.
        kept->onB = toB;
        kept->other = std::move(shown);
        emit presetChanged();
        return;
    }
    const EffectSetting target = kept->other;
    ScoreDocument* document = songDocument();
    // The side shown goes with the values, through undo and redo.
    document->followNextEdit([kept, toB, shown, target](bool done) {
        kept->onB = done ? toB : !toB;
        kept->other = done ? shown : target;
    });
    const bool changed = writeOpenSetting(target);
    document->followNextEdit({});
    if (!changed) {
        kept->onB = toB;
        kept->other = std::move(shown);
    }
    emit presetChanged();
}

void EffectEditor::copyAB() {
    const core::Effect* effect = openEffect();
    const std::shared_ptr<KeptEffect> kept = openKept(true);
    if (effect == nullptr || kept == nullptr) {
        return;
    }
    kept->other = openSetting();
    emit presetChanged();
}

} // namespace ghostnote::app
