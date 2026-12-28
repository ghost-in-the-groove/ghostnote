// SPDX-License-Identifier: AGPL-3.0-or-later
#include "fret_placement.hpp"

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/pitch.hpp>

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace ghostnote::core::detail {

namespace {

// `ties`: the notes are a beat's own, which ties join from one beat to the
// next; not those of a grace.
void placeBeat(std::vector<Note>& notes, const Tuning& tuning, int capo, Followed& last, bool ties,
               std::size_t measure) {
    auto& followed = last.string;
    std::array<Refretted, Tuning::kMaxStrings + 1> refretted{};
    const auto fretFor = [&](int string, int midi) {
        return tuning.fretFor(string, midi, capo).value_or(-1);
    };
    const auto validString = [&](int string) {
        return string >= 1 && string <= tuning.stringCount();
    };
    // A continuation names the original string, which need not exist in the target tuning.
    const auto sourceString = [](int string) {
        return string >= 1 && string <= Tuning::kMaxStrings;
    };
    std::array<bool, Tuning::kMaxStrings + 1> taken{};
    std::vector<std::size_t> homeless;
    std::vector<int> before(notes.size(), 0); // each note's string as given

    // Each note keeps its string when its fret there is on the neck (a
    // natural harmonic: when it is the same fret), unless it is tied or
    // hammered from a note that moved.
    for (std::size_t i = 0; i < notes.size(); ++i) {
        Note& note = notes[i];
        if (!note.position) {
            continue;
        }
        const int string = note.position->string;
        before[i] = string;
        const bool joined = note.effects.tiedFromPrevious || note.effects.legatoFromPrevious;
        const bool follows = joined && sourceString(string) &&
                             followed[static_cast<std::size_t>(string)] != 0 &&
                             followed[static_cast<std::size_t>(string)] != string;
        const bool natural = note.effects.harmonic.kind == HarmonicKind::Natural;
        if (ties && note.effects.tiedFromPrevious && !natural && sourceString(string)) {
            // A tie repeats the key and the fret of its note, not always its
            // harmonic: it goes where that went.
            const Refretted& struck = last.refretted[static_cast<std::size_t>(string)];
            if (struck.key == note.pitch.midiNumber()) {
                refretted[static_cast<std::size_t>(string)] = struck;
                note.pitch = struck.pitch;
            }
        }
        const int fret = validString(string) ? fretFor(string, note.pitch.midiNumber()) : -1;
        if (!follows && fret >= 0 && (!natural || fret == note.position->fret) &&
            !taken[static_cast<std::size_t>(string)]) {
            note.position->fret = static_cast<std::int8_t>(fret);
            taken[static_cast<std::size_t>(string)] = true;
        } else {
            homeless.push_back(i);
        }
    }

    // The others take the nearest free string that can play them, of two as
    // near the higher; a tied or hammered note first tries its note's string.
    for (const std::size_t i : homeless) {
        Note& note = notes[i];
        const int string = note.position->string;
        const int node = note.position->fret;
        const bool joined = note.effects.tiedFromPrevious || note.effects.legatoFromPrevious;
        const int preferred =
            joined && sourceString(string) ? followed[static_cast<std::size_t>(string)] : 0;
        const auto place = [&](bool keepFret) {
            const auto fits = [&](int candidate) {
                if (!validString(candidate) || taken[static_cast<std::size_t>(candidate)]) {
                    return false;
                }
                const int fret = fretFor(candidate, note.pitch.midiNumber());
                if (fret < 0 || (keepFret && fret != node)) {
                    return false;
                }
                note.position = FretPosition{.string = static_cast<std::int8_t>(candidate),
                                             .fret = static_cast<std::int8_t>(fret)};
                taken[static_cast<std::size_t>(candidate)] = true;
                return true;
            };
            if (preferred != 0 && fits(preferred)) {
                return true;
            }
            for (int distance = 0; distance <= Tuning::kMaxStrings; ++distance) {
                if (fits(string - distance) || fits(string + distance)) {
                    return true;
                }
            }
            return false;
        };
        if (note.effects.harmonic.kind == HarmonicKind::Natural) {
            // The same node on a string tuned that much higher or lower rings
            // the same harmonic; otherwise the node goes over a fretted note.
            if (place(true)) {
                continue;
            }
            const int key = note.pitch.midiNumber();
            note.pitch =
                Pitch::fromMidi(key - node, note.pitch.alter() < 0 ? SpellingPreference::Flats
                                                                   : SpellingPreference::Sharps);
            if (sourceString(string)) {
                refretted[static_cast<std::size_t>(string)] = {.key = key, .pitch = note.pitch};
            }
            note.effects.harmonic.kind = HarmonicKind::Artificial;
        }
        if (!place(false)) {
            throw UnplayableNote(NoteMisfit{.measure = measure, .pitch = note.pitch});
        }
    }

    for (std::size_t i = 0; i < notes.size(); ++i) {
        if (sourceString(before[i])) {
            followed[static_cast<std::size_t>(before[i])] = notes[i].position->string;
        }
    }
    if (ties) {
        last.refretted = refretted;
    }
}

} // namespace

void placeOnStrings(Measure& content, const Tuning& tuning, int capo, FollowedByVoice& followed,
                    std::size_t measure) {
    for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
        if (content.voices[v].beats.empty()) {
            followed[v].refretted = {}; // no tie reaches over a measure rest
        }
        for (Beat& beat : content.voices[v].beats) {
            for (Grace& grace : beat.graces) {
                placeBeat(grace.notes, tuning, capo, followed[v], false, measure);
            }
            placeBeat(beat.notes, tuning, capo, followed[v], true, measure);
        }
    }
}

KeysHeldByVoice keysHeldAtEnd(const Measure& content) {
    KeysHeldByVoice held{};
    for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
        if (content.voices[v].beats.empty()) {
            continue; // no tie reaches over a measure rest
        }
        for (const Note& note : content.voices[v].beats.back().notes) {
            if (note.position) {
                held[v][static_cast<std::size_t>(note.position->string)] = note.pitch.midiNumber();
            }
        }
    }
    return held;
}

std::vector<Pitch> giveStrings(Measure& content, const Tuning& tuning, int capo,
                               KeysHeldByVoice& held) {
    using Strings = std::array<bool, Tuning::kMaxStrings + 1>;
    std::vector<Pitch> lost;
    const auto give = [&](std::vector<Note>& notes, Strings& taken, const KeysHeld& before) {
        std::vector<Note*> loose;
        for (Note& note : notes) {
            if (!note.position && note.effects.harmonic.kind != HarmonicKind::Natural) {
                loose.push_back(&note);
            }
        }
        std::ranges::stable_sort(loose, std::ranges::greater{}, [](const Note* note) {
            return std::pair(note->effects.tiedFromPrevious, note->pitch.midiNumber());
        });
        for (Note* note : loose) {
            const int key = note->pitch.midiNumber();
            std::optional<FretPosition> best;
            for (const FretPosition& place : tuning.positionsFor(note->pitch, capo)) {
                const auto string = static_cast<std::size_t>(place.string);
                if (taken[string]) {
                    continue;
                }
                if (note->effects.tiedFromPrevious && before[string] == key) {
                    best = place;
                    break;
                }
                if (!best || place.fret < best->fret) {
                    best = place;
                }
            }
            if (!best) {
                lost.push_back(note->pitch);
                continue;
            }
            note->position = best;
            taken[static_cast<std::size_t>(best->string)] = true;
        }
    };

    std::map<Fraction, Strings> taken; // by the moment in the measure
    for (const bool giving : {false, true}) {
        for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
            Fraction at;
            for (Beat& beat : content.voices[v].beats) {
                Strings& here = taken[at];
                at += beat.duration.length();
                if (giving) {
                    for (Grace& grace : beat.graces) {
                        Strings own{};
                        for (const Note& note : grace.notes) {
                            if (note.position) {
                                own[static_cast<std::size_t>(note.position->string)] = true;
                            }
                        }
                        give(grace.notes, own, {});
                    }
                    give(beat.notes, here, held[v]);
                    held[v] = {};
                }
                for (const Note& note : beat.notes) {
                    if (note.position) {
                        const auto string = static_cast<std::size_t>(note.position->string);
                        here[string] = true;
                        if (giving) {
                            held[v][string] = note.pitch.midiNumber();
                        }
                    }
                }
            }
            if (content.voices[v].beats.empty()) {
                held[v] = {}; // no tie reaches over a measure rest
            }
        }
    }
    return lost;
}

} // namespace ghostnote::core::detail

namespace ghostnote::core {

void placeWrittenFrets(Measure& measure, const Tuning& tuning, int capo, std::size_t index) {
    detail::FollowedByVoice followed{};
    detail::placeOnStrings(measure, tuning, capo, followed, index);
}

} // namespace ghostnote::core
