// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/fret_shape.hpp>
#include <ghostnote/core/measure.hpp>

#include "held_bytes.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {

ChordDiagram ChordDiagram::ofFrets(std::vector<std::int8_t> frets) {
    int lowest = Tuning::kMaxFret;
    int highest = 0;
    for (const std::int8_t fret : frets) {
        if (fret > 0) {
            lowest = std::min<int>(lowest, fret);
            highest = std::max<int>(highest, fret);
        }
    }
    const int lowestStopped = highest > 0 ? lowest : 0;
    return {.firstFret = static_cast<std::uint8_t>(diagramBaseFret(lowestStopped, highest)),
            .frets = std::move(frets)};
}

Fraction Voice::length() const {
    Fraction total;
    for (const auto& beat : beats) {
        total += beat.duration.length();
    }
    return total;
}

Fraction Voice::startOf(std::size_t index) const {
    if (index >= beats.size()) {
        throw std::out_of_range("Voice: no such beat");
    }
    Fraction start;
    for (std::size_t i = 0; i < index; ++i) {
        start += beats[i].duration.length();
    }
    return start;
}

namespace {

using detail::heapBytes;
using detail::sharedBytes;

// The points of a bend or whammy curve: the curve itself is in its note or beat.
std::size_t heapBytes(const BendCurve& curve) noexcept {
    return heapBytes(curve.points());
}

// The points of the bends of `notes`.
std::size_t bendBytes(const std::vector<Note>& notes) noexcept {
    std::size_t bytes = 0;
    for (const Note& note : notes) {
        bytes += heapBytes(note.effects.bend);
    }
    return bytes;
}

std::size_t heapBytes(const Beat& beat) noexcept {
    std::size_t bytes = heapBytes(beat.notes) + bendBytes(beat.notes) +
                        heapBytes(beat.effects.whammyBar) + heapBytes(beat.graces);
    for (const Grace& grace : beat.graces) {
        bytes += heapBytes(grace.notes) + bendBytes(grace.notes);
    }
    if (beat.chord) {
        bytes += sharedBytes<ChordSymbol>() + heapBytes(beat.chord->name);
        if (beat.chord->diagram) {
            bytes += heapBytes(beat.chord->diagram->frets);
        }
    }
    if (beat.text) {
        bytes += sharedBytes<std::string>() + heapBytes(*beat.text);
    }
    if (beat.lyrics) {
        bytes += sharedBytes<std::vector<Syllable>>() + heapBytes(*beat.lyrics);
        for (const Syllable& syllable : *beat.lyrics) {
            bytes += heapBytes(syllable.text);
        }
    }
    return bytes;
}

} // namespace

std::size_t approximateBytes(const Measure& measure) noexcept {
    std::size_t bytes = sizeof(Measure) + (measure.tuning ? sharedBytes<Tuning>() : 0);
    for (const Voice& voice : measure.voices) {
        bytes += heapBytes(voice.beats);
        for (const Beat& beat : voice.beats) {
            bytes += heapBytes(beat);
        }
    }
    return bytes;
}

bool Measure::isEmpty() const noexcept {
    return std::ranges::all_of(voices, &Voice::isEmpty);
}

} // namespace ghostnote::core
