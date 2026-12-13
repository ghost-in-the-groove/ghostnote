// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <array>
#include <stdexcept>

namespace ghostnote::core {

namespace {

constexpr int kKeyboardMinMidi = 21;  // A0
constexpr int kKeyboardMaxMidi = 108; // C8

constexpr bool isBlackKeyPitchClass(int pitchClass) noexcept {
    switch (pitchClass) {
    case 1:
    case 3:
    case 6:
    case 8:
    case 10:
        return true;
    default:
        return false;
    }
}

std::array<bool, kSemitonesPerOctave> chordPitchClassMask(const ChordAnalysis& chord) noexcept {
    std::array<bool, kSemitonesPerOctave> mask{};
    for (const ChordTone& tone : chord.tones) {
        if (tone.pitchClass >= 0 && tone.pitchClass < kSemitonesPerOctave) {
            mask[static_cast<std::size_t>(tone.pitchClass)] = true;
        }
    }
    return mask;
}

} // namespace

std::vector<StringPosition>
ResolvedInstrument::positionsForChord(const ChordAnalysis& chord) const {
    std::vector<StringPosition> result;
    const auto mask = chordPitchClassMask(chord);
    for (const ResolvedString& resolvedString : strings) {
        for (const StringPosition& pos : resolvedString.positions) {
            if (mask[static_cast<std::size_t>(pos.pitchClass)]) {
                result.push_back(pos);
            }
        }
    }
    return result;
}

std::vector<KeyboardPosition>
ResolvedInstrument::keyboardPositionsForChord(const ChordAnalysis& chord, int minMidi,
                                              int maxMidi) const {
    std::vector<KeyboardPosition> result;
    if (minMidi > maxMidi) {
        return result;
    }
    const auto mask = chordPitchClassMask(chord);
    for (const KeyboardPosition& key : keyboardPositions) {
        if (key.midi >= minMidi && key.midi <= maxMidi &&
            mask[static_cast<std::size_t>(key.pitchClass)]) {
            result.push_back(key);
        }
    }
    return result;
}

ResolvedInstrument resolveChordInstrument(const Song& song, std::size_t track, std::size_t measure,
                                          std::size_t staff, int maxPhysicalFret,
                                          SpellingPreference spelling) {
    if (maxPhysicalFret < 0) {
        throw std::out_of_range("resolveChordInstrument: maxPhysicalFret must be non-negative");
    }
    const Track& targetTrack = song.track(track);
    const Staff& targetStaff = targetTrack.staff(staff);
    if (measure >= song.measureCount()) {
        throw std::out_of_range("resolveChordInstrument: measure out of range");
    }

    ResolvedInstrument resolved;
    resolved.track = track;
    resolved.staff = staff;
    resolved.measure = measure;
    resolved.trackName = targetTrack.name();
    resolved.kind = targetTrack.instrument().kind;
    resolved.maxPhysicalFret = maxPhysicalFret;

    if (resolved.kind == InstrumentKind::Percussion) {
        resolved.showFrettingControls = false;
        resolved.supportsHarmony = false;
        resolved.limitation =
            "Percussion tracks map notes to drum-kit pieces and do not support pitched chords.";
        return resolved;
    }

    if (resolved.kind == InstrumentKind::Keyboard) {
        resolved.showFrettingControls = false;
        resolved.supportsHarmony = true;
        resolved.keyboardPositions.reserve(
            static_cast<std::size_t>(kKeyboardMaxMidi - kKeyboardMinMidi + 1));
        for (int midi = kKeyboardMinMidi; midi <= kKeyboardMaxMidi; ++midi) {
            const int pitchClass = midi % kSemitonesPerOctave;
            resolved.keyboardPositions.push_back(KeyboardPosition{
                .midi = midi,
                .pitch = Pitch::fromMidi(midi, spelling),
                .pitchClass = pitchClass,
                .blackKey = isBlackKeyPitchClass(pitchClass),
            });
        }
        resolved.lowestSoundingMidi = kKeyboardMinMidi;
        resolved.lowestSoundingPitch = Pitch::fromMidi(kKeyboardMinMidi, spelling);
        return resolved;
    }

    if (resolved.kind == InstrumentKind::Fretted) {
        if (const Tuning* effectiveTuning = targetStaff.tuningAt(measure)) {
            resolved.tuning = *effectiveTuning;
            resolved.capo = targetStaff.capo();
            const int neckLimit = std::min(maxPhysicalFret, Tuning::kMaxFret);
            resolved.availableFrets = std::max(0, neckLimit - resolved.capo);
            resolved.showFrettingControls = true;

            const int count = effectiveTuning->stringCount();
            resolved.strings.reserve(static_cast<std::size_t>(count));
            for (int str = 1; str <= count; ++str) {
                ResolvedString resolvedStr;
                resolvedStr.string = str;
                resolvedStr.openPitch = effectiveTuning->openString(str);
                resolvedStr.openMidi = effectiveTuning->midiAt(str, 0, resolved.capo);
                resolvedStr.soundingOpenPitch = Pitch::fromMidi(resolvedStr.openMidi, spelling);
                for (int rel = 0; rel <= resolved.availableFrets; ++rel) {
                    const int midi = resolvedStr.openMidi + rel;
                    if (midi > kMidiMax) {
                        break;
                    }
                    resolvedStr.positions.push_back(StringPosition{
                        .string = str,
                        .relativeFret = rel,
                        .physicalFret = resolved.capo + rel,
                        .midi = midi,
                        .pitch = Pitch::fromMidi(midi, spelling),
                        .pitchClass = midi % kSemitonesPerOctave,
                    });
                }
                if (!resolved.lowestSoundingMidi ||
                    resolvedStr.openMidi < *resolved.lowestSoundingMidi) {
                    resolved.lowestSoundingMidi = resolvedStr.openMidi;
                    resolved.lowestSoundingPitch = resolvedStr.soundingOpenPitch;
                }
                resolved.strings.push_back(std::move(resolvedStr));
            }

            for (std::size_t i = 0; i + 1 < resolved.strings.size(); ++i) {
                if (resolved.strings[i].openMidi < resolved.strings[i + 1].openMidi) {
                    resolved.reentrant = true;
                    break;
                }
            }
        }
        return resolved;
    }

    // Pitched (non-fretted, non-keyboard)
    resolved.showFrettingControls = false;
    resolved.supportsHarmony = true;
    return resolved;
}

std::optional<int> lowestSoundingMidi(const Tuning& tuning, int capo,
                                      std::span<const int> relativeFrets) {
    if (relativeFrets.size() > static_cast<std::size_t>(tuning.stringCount())) {
        throw std::out_of_range("lowestSoundingMidi: too many strings");
    }
    std::optional<int> lowest;
    for (std::size_t i = 0; i < relativeFrets.size(); ++i) {
        const int fret = relativeFrets[i];
        if (fret < 0) {
            continue;
        }
        const int midi = tuning.midiAt(static_cast<int>(i + 1), fret, capo);
        if (!lowest || midi < *lowest) {
            lowest = midi;
        }
    }
    return lowest;
}

} // namespace ghostnote::core
