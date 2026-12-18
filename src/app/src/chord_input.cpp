// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chord_input.hpp"

#include <ghostnote/core/chord_reverse.hpp>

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
    const auto result =
        core::searchChordFromFretShape(*instrument_.tuning, std::span<const int>(frets),
                                       instrument_.capo, instrument_.maxPhysicalFret);
    return result ? names(result->identification) : QVariantList{};
}

QVariantList ChordInput::fromKeys(const QList<int>& keys) const {
    const auto result = core::searchChordFromKeyboardMidi(std::span<const int>(keys));
    return result ? names(result->identification) : QVariantList{};
}

QList<int> ChordInput::soundingKeys(const QString& text) const {
    const auto frets = parse(text);
    QList<int> keys;
    int string = static_cast<int>(frets.size());
    for (const int fret : frets) {
        if (fret >= 0) {
            keys.append(instrument_.tuning->midiAt(string, fret, instrument_.capo));
        }
        --string;
    }
    return keys;
}

QList<int> ChordInput::parse(const QString& text) const {
    if (!instrument_.tuning) {
        return {};
    }
    const auto parsed = core::parseFretShape(
        text.toStdString(), static_cast<std::size_t>(instrument_.tuning->stringCount()));
    if (!parsed) {
        return {};
    }
    QList<int> frets;
    for (int fret : parsed->relativeFrets) {
        if (fret > instrument_.availableFrets) {
            return {};
        }
        frets.append(fret);
    }
    return frets;
}
} // namespace ghostnote::app
