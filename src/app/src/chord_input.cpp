// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chord_input.hpp"

#include <ghostnote/core/chord_reverse.hpp>

#include <vector>

namespace ghostnote::app {
namespace {
QVariantList names(const core::ChordMomentIdentification& moment) {
    QVariantList result;
    for (const auto& candidate : moment.candidates) {
        result.append(QVariantMap{{QStringLiteral("name"), QString::fromStdString(candidate.name)},
                                  {QStringLiteral("exact"), candidate.exact}});
    }
    return result;
}
} // namespace

QVariantMap ChordInput::begin(ScoreDocument* document) {
    instrument_ = {};
    if (!document || !document->editedSong()) {
        return {};
    }
    const auto& song = *document->editedSong();
    const auto caret = document->session().caret();
    instrument_ = core::resolveChordInstrument(song, caret.track, caret.measure, caret.staff);
    QVariantList atBeat;
    const auto& measure = song.track(caret.track).staff(caret.staff).measure(caret.measure);
    // The caret can also occupy the empty slot after the last beat.
    if (caret.beat < measure.voices[caret.voice].beats.size()) {
        atBeat = names(core::identifyChordAtBeat(song, caret.track, caret.staff, caret.measure,
                                                 caret.beat, {.voice = caret.voice}));
    }
    const auto& tuning = instrument_.tuning;
    return {
        {QStringLiteral("strings"), tuning ? tuning->stringCount() : 0},
        {QStringLiteral("tuning"), tuning ? QString::fromStdString(tuning->toString()) : QString{}},
        {QStringLiteral("capo"), instrument_.capo},
        {QStringLiteral("frets"), instrument_.availableFrets},
        {QStringLiteral("atBeat"), atBeat}};
}

QVariantList ChordInput::fromStrings(const QList<int>& frets) const {
    if (!instrument_.tuning) {
        return {};
    }
    // ChordBoard keeps frets low-to-high; core expects string 1 first.
    const std::vector<int> stringFirst(frets.rbegin(), frets.rend());
    const auto result = core::searchChordFromFretShape(
        *instrument_.tuning, stringFirst, instrument_.capo, instrument_.maxPhysicalFret);
    return result ? names(result->identification) : QVariantList{};
}

QVariantList ChordInput::fromKeys(const QList<int>& keys) const {
    const auto result = core::searchChordFromKeyboardMidi(std::span<const int>(keys));
    return result ? names(result->identification) : QVariantList{};
}

QList<int> ChordInput::soundingKeys(const QString& text) const {
    if (!instrument_.tuning) {
        return {};
    }
    const auto result = core::searchChordFromFretShape(
        *instrument_.tuning, text.toStdString(), instrument_.capo, instrument_.maxPhysicalFret);
    if (!result) {
        return {};
    }
    QList<int> keys;
    keys.reserve(static_cast<qsizetype>(result->strings.size()));
    for (const core::ShapeStringPitch& str : result->strings) {
        if (str.midi) {
            keys.append(*str.midi);
        }
    }
    return keys;
}

QList<int> ChordInput::parse(const QString& text) const {
    if (!instrument_.tuning) {
        return {};
    }
    const auto parsed =
        core::parseCanonicalFretShape(text.toStdString(), instrument_.tuning->stringCount());
    if (!parsed) {
        return {};
    }
    QList<int> frets;
    frets.reserve(static_cast<qsizetype>(parsed->relativeFrets.size()));
    // Return low-to-high order for ChordBoard.
    for (auto it = parsed->relativeFrets.rbegin(); it != parsed->relativeFrets.rend(); ++it) {
        if (*it > instrument_.availableFrets) {
            return {};
        }
        frets.append(*it);
    }
    return frets;
}
} // namespace ghostnote::app
