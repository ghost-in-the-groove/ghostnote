// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chord_explorer_model.hpp"

#include <QVariantMap>

#include <algorithm>
#include <array>

namespace ghostnote::app {

namespace {

constexpr int clampAlter(int alter) noexcept {
    return std::clamp(alter, -2, 2);
}

core::Step stepFromInt(int step) noexcept {
    constexpr std::array<core::Step, 7> kSteps{{
        core::Step::C,
        core::Step::D,
        core::Step::E,
        core::Step::F,
        core::Step::G,
        core::Step::A,
        core::Step::B,
    }};
    const int clamped = std::clamp(step, 0, static_cast<int>(kSteps.size()) - 1);
    return kSteps[static_cast<std::size_t>(clamped)];
}

core::ChordQuality qualityFromInt(int qualityIndex) noexcept {
    constexpr std::array<core::ChordQuality, 7> kQualities{{
        core::ChordQuality::Major,
        core::ChordQuality::Minor,
        core::ChordQuality::Diminished,
        core::ChordQuality::Augmented,
        core::ChordQuality::Suspended2,
        core::ChordQuality::Suspended4,
        core::ChordQuality::Power,
    }};
    const int clamped = std::clamp(qualityIndex, 0, static_cast<int>(kQualities.size()) - 1);
    return kQualities[static_cast<std::size_t>(clamped)];
}

core::ChordSeventh seventhFromInt(int seventhIndex) noexcept {
    constexpr std::array<core::ChordSeventh, 4> kSevenths{{
        core::ChordSeventh::None,
        core::ChordSeventh::Minor7,
        core::ChordSeventh::Major7,
        core::ChordSeventh::Diminished7,
    }};
    const int clamped = std::clamp(seventhIndex, 0, static_cast<int>(kSevenths.size()) - 1);
    return kSevenths[static_cast<std::size_t>(clamped)];
}

} // namespace

ChordExplorerModel::ChordExplorerModel(QObject* parent) : QObject(parent) {}

QString ChordExplorerModel::query() const {
    return QString::fromStdString(session_.query());
}

QString ChordExplorerModel::status() const {
    const std::string_view name = core::nameOf(session_.queryResult().status);
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

bool ChordExplorerModel::resolved() const noexcept {
    return session_.queryResult().status == core::ChordQueryStatus::Resolved;
}

QString ChordExplorerModel::statusMessage() const {
    return QString::fromStdString(session_.queryResult().message);
}

QString ChordExplorerModel::activeSymbol() const {
    return QString::fromStdString(session_.activeSymbol());
}

QString ChordExplorerModel::originalSymbol() const {
    return QString::fromStdString(session_.originalSymbol());
}

QString ChordExplorerModel::canonicalName() const {
    return QString::fromStdString(session_.analysis().canonicalName);
}

bool ChordExplorerModel::freeTextMode() const noexcept {
    return session_.isFreeTextMode();
}

QString ChordExplorerModel::bassPitch() const {
    return QString::fromStdString(session_.analysis().bassPitch.toString());
}

int ChordExplorerModel::inversion() const noexcept {
    return session_.analysis().inversion.value_or(-1);
}

QVariantList ChordExplorerModel::tones() const {
    QVariantList result;
    const auto& toneList = session_.analysis().tones;
    result.reserve(static_cast<qsizetype>(toneList.size()));
    for (const auto& tone : toneList) {
        QVariantMap entry;
        entry.insert(QStringLiteral("pitch"), QString::fromStdString(tone.pitch.toString()));
        entry.insert(QStringLiteral("interval"), QString::fromStdString(tone.interval.toString()));
        entry.insert(QStringLiteral("pitchClass"), tone.pitchClass);
        entry.insert(QStringLiteral("required"), tone.required);
        entry.insert(QStringLiteral("doubled"), tone.doubled);
        entry.insert(QStringLiteral("isBass"), tone.isBass);
        entry.insert(QStringLiteral("outsideChord"), tone.outsideChord);
        result.append(entry);
    }
    return result;
}

QVariantList ChordExplorerModel::suggestions() const {
    QVariantList result;
    const auto& items = session_.queryResult().suggestions;
    result.reserve(static_cast<qsizetype>(items.size()));
    for (const auto& item : items) {
        QVariantMap entry;
        entry.insert(QStringLiteral("symbol"), QString::fromStdString(item.symbol));
        entry.insert(QStringLiteral("label"), QString::fromStdString(item.label));
        entry.insert(QStringLiteral("family"), QString::fromStdString(item.family));
        entry.insert(QStringLiteral("canonicalName"),
                     QString::fromStdString(item.analysis.canonicalName));
        result.append(entry);
    }
    return result;
}

int ChordExplorerModel::rootStep() const noexcept {
    return static_cast<int>(session_.builderState().root.step);
}

int ChordExplorerModel::rootAlter() const noexcept {
    return session_.builderState().root.alter;
}

int ChordExplorerModel::quality() const noexcept {
    return static_cast<int>(session_.builderState().quality);
}

int ChordExplorerModel::seventh() const noexcept {
    return static_cast<int>(session_.builderState().seventh);
}

bool ChordExplorerModel::hasSixth() const noexcept {
    return session_.builderState().hasSixth;
}

QVariantList ChordExplorerModel::extensions() const {
    QVariantList result;
    for (int degree : session_.builderState().extensions) {
        result.append(degree);
    }
    return result;
}

QVariantList ChordExplorerModel::alterations() const {
    QVariantList result;
    for (const auto& alt : session_.builderState().alterations) {
        QVariantMap entry;
        entry.insert(QStringLiteral("degree"), alt.degree);
        entry.insert(QStringLiteral("alter"), alt.alter);
        entry.insert(QStringLiteral("text"), QString::fromStdString(alt.toString()));
        result.append(entry);
    }
    return result;
}

bool ChordExplorerModel::hasBass() const noexcept {
    return session_.builderState().bass.has_value();
}

int ChordExplorerModel::bassStep() const noexcept {
    const auto& bass = session_.builderState().bass;
    return bass ? static_cast<int>(bass->step) : rootStep();
}

int ChordExplorerModel::bassAlter() const noexcept {
    const auto& bass = session_.builderState().bass;
    return bass ? bass->alter : 0;
}

void ChordExplorerModel::openForSymbol(const QString& existingSymbol) {
    session_.openForSymbol(existingSymbol.toUtf8().toStdString());
    emit stateChanged();
}

void ChordExplorerModel::setQuery(const QString& query) {
    session_.setQuery(query.toUtf8().toStdString());
    emit stateChanged();
}

void ChordExplorerModel::applySuggestion(const QString& symbol) {
    setQuery(symbol);
}

void ChordExplorerModel::setFreeTextMode(bool enabled) {
    if (session_.isFreeTextMode() == enabled) {
        return;
    }
    session_.setFreeTextMode(enabled);
    emit stateChanged();
}

bool ChordExplorerModel::applyFreeText(const QString& symbol) {
    const bool applied = session_.applyFreeTextSymbol(symbol.toUtf8().toStdString());
    if (applied) {
        emit stateChanged();
    }
    return applied;
}

void ChordExplorerModel::setBuilderRoot(int step, int alter) {
    core::ChordBuilderState next = session_.builderState();
    next.root = core::ChordPitch{stepFromInt(step), clampAlter(alter)};
    session_.setBuilderState(next);
    emit stateChanged();
}

void ChordExplorerModel::setBuilderQuality(int qualityIndex) {
    core::ChordBuilderState next = session_.builderState();
    next.quality = qualityFromInt(qualityIndex);
    session_.setBuilderState(next);
    emit stateChanged();
}

void ChordExplorerModel::setBuilderSeventh(int seventhIndex) {
    core::ChordBuilderState next = session_.builderState();
    next.seventh = seventhFromInt(seventhIndex);
    session_.setBuilderState(next);
    emit stateChanged();
}

void ChordExplorerModel::setBuilderHasSixth(bool enabled) {
    core::ChordBuilderState next = session_.builderState();
    next.hasSixth = enabled;
    session_.setBuilderState(next);
    emit stateChanged();
}

void ChordExplorerModel::toggleExtension(int degree) {
    core::ChordBuilderState next = session_.builderState();
    const auto it = std::ranges::find(next.extensions, degree);
    if (it != next.extensions.end()) {
        next.extensions.erase(it);
    } else {
        next.extensions.push_back(degree);
        std::ranges::sort(next.extensions);
    }
    session_.setBuilderState(next);
    emit stateChanged();
}

void ChordExplorerModel::toggleAlteration(int degree, int alter) {
    core::ChordBuilderState next = session_.builderState();
    const core::ChordInterval target{degree, clampAlter(alter)};
    const auto it = std::ranges::find(next.alterations, target);
    if (it != next.alterations.end()) {
        next.alterations.erase(it);
    } else {
        std::erase_if(next.alterations,
                      [degree](const core::ChordInterval& item) { return item.degree == degree; });
        next.alterations.push_back(target);
    }
    session_.setBuilderState(next);
    emit stateChanged();
}

void ChordExplorerModel::clearAlterations() {
    core::ChordBuilderState next = session_.builderState();
    if (next.alterations.empty()) {
        return;
    }
    next.alterations.clear();
    session_.setBuilderState(next);
    emit stateChanged();
}

void ChordExplorerModel::setBuilderBass(bool enabled, int step, int alter) {
    core::ChordBuilderState next = session_.builderState();
    if (enabled) {
        next.bass = core::ChordPitch{stepFromInt(step), clampAlter(alter)};
    } else {
        next.bass.reset();
    }
    session_.setBuilderState(next);
    emit stateChanged();
}

void ChordExplorerModel::cancel() {
    session_.cancel();
    emit stateChanged();
}

} // namespace ghostnote::app
