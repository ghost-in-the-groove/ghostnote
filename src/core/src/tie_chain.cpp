// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

namespace ghostnote::core {

bool tieCrossesBarline(const Voice& voice, const TimeSignature& time) {
    return !voice.isEmpty() && voice.length() == time.measureLength();
}

TieChains::TieChains(const Song& song, const Staff& staff, std::size_t voice, TieReading reading)
    : song_(&song), staff_(&staff), voice_(voice), reading_(reading) {
    if (voice >= Measure::kMaxVoices) {
        throw std::out_of_range("TieChains: voice out of range");
    }
}

const Voice* TieChains::voiceIn(std::size_t measure) const {
    if (measure >= staff_->measureCount() || measure >= song_->measureCount()) {
        return nullptr;
    }
    const std::size_t written =
        reading_ == TieReading::Sounding ? repeatSource(*song_, *staff_, measure) : measure;
    return &staff_->measure(written).voices[voice_];
}

bool TieChains::meetsBarline(std::size_t measure) const {
    const Voice* voice = voiceIn(measure);
    return voice != nullptr &&
           tieCrossesBarline(*voice, song_->measureHeader(measure).timeSignature);
}

const Note* TieChains::noteAt(TiePlace place) const noexcept {
    if (place.measure >= staff_->measureCount() || place.measure >= song_->measureCount()) {
        return nullptr;
    }
    // repeatSource() reads only measures in range: it does not throw here.
    const std::size_t written = reading_ == TieReading::Sounding
                                    ? repeatSource(*song_, *staff_, place.measure)
                                    : place.measure;
    const Voice& voice = staff_->measure(written).voices[voice_];
    if (place.beat >= voice.beats.size() || place.note >= voice.beats[place.beat].notes.size()) {
        return nullptr;
    }
    return &voice.beats[place.beat].notes[place.note];
}

const Beat* TieChains::beatBefore(std::size_t measure, std::size_t beat) const {
    const Voice* voice = voiceIn(measure);
    if (voice == nullptr || beat >= voice->beats.size()) {
        return nullptr;
    }
    if (beat > 0) {
        return &voice->beats[beat - 1];
    }
    if (measure == 0 || !meetsBarline(measure - 1)) {
        return nullptr;
    }
    return &voiceIn(measure - 1)->beats.back();
}

const Beat* TieChains::beatAfter(std::size_t measure, std::size_t beat) const {
    const Voice* voice = voiceIn(measure);
    if (voice == nullptr || beat >= voice->beats.size()) {
        return nullptr;
    }
    if (beat + 1 < voice->beats.size()) {
        return &voice->beats[beat + 1];
    }
    if (!meetsBarline(measure)) {
        return nullptr;
    }
    const Voice* next = voiceIn(measure + 1);
    return next == nullptr || next->isEmpty() ? nullptr : &next->beats.front();
}

std::optional<TiePlace> TieChains::previous(TiePlace place) const {
    const Note* note = noteAt(place);
    if (note == nullptr || !note->effects.tiedFromPrevious) {
        return std::nullopt;
    }
    const Beat* before = beatBefore(place.measure, place.beat);
    if (before == nullptr) {
        return std::nullopt;
    }
    const std::optional<std::size_t> found = tiedNoteIn(*before, *note);
    if (!found) {
        return std::nullopt;
    }
    if (place.beat > 0) {
        return TiePlace{.measure = place.measure, .beat = place.beat - 1, .note = *found};
    }
    return TiePlace{.measure = place.measure - 1,
                    .beat = voiceIn(place.measure - 1)->beats.size() - 1,
                    .note = *found};
}

std::optional<TiePlace> TieChains::next(TiePlace place) const {
    if (noteAt(place) == nullptr) {
        return std::nullopt;
    }
    const Beat* after = beatAfter(place.measure, place.beat);
    if (after == nullptr) {
        return std::nullopt;
    }
    const Beat& beat = voiceIn(place.measure)->beats[place.beat];
    for (std::size_t n = 0; n < after->notes.size(); ++n) {
        const Note& candidate = after->notes[n];
        if (candidate.effects.tiedFromPrevious && tiedNoteIn(beat, candidate) == place.note) {
            const bool sameMeasure = place.beat + 1 < voiceIn(place.measure)->beats.size();
            return sameMeasure
                       ? TiePlace{.measure = place.measure, .beat = place.beat + 1, .note = n}
                       : TiePlace{.measure = place.measure + 1, .beat = 0, .note = n};
        }
    }
    return std::nullopt;
}

TiePlace TieChains::head(TiePlace place) const {
    // Each step goes back a beat: the walk ends.
    while (const std::optional<TiePlace> before = previous(place)) {
        place = *before;
    }
    return place;
}

std::vector<TiePlace> TieChains::from(TiePlace place) const {
    std::vector<TiePlace> chain;
    if (noteAt(place) == nullptr) {
        return chain;
    }
    chain.push_back(place);
    while (const std::optional<TiePlace> after = next(chain.back())) {
        chain.push_back(*after);
    }
    return chain;
}

Fraction TieChains::lengthFrom(TiePlace place) const {
    Fraction length;
    if (noteAt(place) == nullptr) {
        return length;
    }
    for (std::optional<TiePlace> at = place; at; at = next(*at)) {
        length += voiceIn(at->measure)->beats[at->beat].duration.length();
    }
    return length;
}

} // namespace ghostnote::core
