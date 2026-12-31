// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/playing_style.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::core {

namespace {

using enum PlayingStyle;

// The usual style first, then the rest as a player would look for them.
constexpr std::array kPickedGuitar{Pick,    PickAlternate,    PickDown,
                                   Fingers, FingersAlternate, Hybrid};
constexpr std::array kPluckedGuitar{Fingers,       FingersAlternate, Pick,
                                    PickAlternate, PickDown,         Hybrid};
constexpr std::array kFingeredBass{FingersAlternate, Fingers, Pick, PickAlternate, PickDown, Slap};
constexpr std::array kPickedBass{Pick, PickAlternate, PickDown, FingersAlternate, Fingers, Slap};
constexpr std::array kSlappedBass{Slap, FingersAlternate, Fingers, Pick, PickAlternate, PickDown};
constexpr std::array kBanjo{ThreeFinger, Clawhammer, Pick, PickAlternate, PickDown};
constexpr std::array kUkulele{Fingers, FingersAlternate, Thumb, Pick, PickAlternate, PickDown};

// General MIDI programs, from 0.
constexpr int kNylonGuitar = 24;
constexpr int kFirstBass = 32;
constexpr int kPickedBassProgram = 34;
constexpr int kFirstSlapBass = 36;
constexpr int kLastSlapBass = 37;
constexpr int kLastBass = 39;
constexpr int kBanjoProgram = 105;

// Voices of measures from which the tracks are read on several cores.
constexpr std::size_t kParallelVoices = 4096;

// Whether a style gives turns, instead of going by the string alone.
constexpr bool hasTurns(PlayingStyle style) noexcept {
    return style == Pick || style == PickAlternate || style == FingersAlternate ||
           style == ThreeFinger;
}

// The stroke written at `beat`: a pick stroke, else the way its strum goes.
HandStroke writtenPick(const Beat& beat) noexcept {
    if (beat.effects.pickStroke != PickStroke::None) {
        return beat.effects.pickStroke == PickStroke::Up ? HandStroke::Up : HandStroke::Down;
    }
    if (beat.effects.strum != Strum::None) {
        return beat.effects.strum == Strum::Up ? HandStroke::Up : HandStroke::Down;
    }
    return HandStroke::None;
}

HandStroke fingerStroke(Finger finger) noexcept {
    switch (finger) {
    case Finger::Thumb:
        return HandStroke::Thumb;
    case Finger::Index:
        return HandStroke::Index;
    case Finger::Middle:
        return HandStroke::Middle;
    case Finger::Ring:
    case Finger::Little:
        return HandStroke::Ring;
    case Finger::None:
        break;
    }
    return HandStroke::None;
}

// Down on the beat: within each quarter note the hand goes down and up at the
// pace of its shortest note, an eighth at most, whether it strikes or not.
void pickOnBeat(std::span<const Beat> beats, std::span<HandStroke> turns) {
    Fraction at; // where beat `first` starts
    for (std::size_t first = 0; first < beats.size();) {
        const Fraction from(4 * at.numerator() / at.denominator(), 4);
        const Fraction to = from + Fraction(1, 4);
        Fraction step(1, 8);
        std::size_t last = first;
        for (Fraction end = at; last < beats.size() && end < to; ++last) {
            const Fraction length = beats[last].duration.length();
            step = std::min(step, length);
            end += length;
        }
        for (; first < last; ++first) {
            const Fraction steps = (at - from) / step;
            turns[first] = steps.numerator() / steps.denominator() % 2 == 0 ? HandStroke::Down
                                                                            : HandStroke::Up;
            at += beats[first].duration.length();
        }
    }
}

void pickByTurns(std::span<const Beat> beats, std::span<HandStroke> turns) {
    HandStroke last = HandStroke::Up;
    for (std::size_t i = 0; i < turns.size(); ++i) {
        const Beat& beat = beats[i];
        if (const HandStroke written = writtenPick(beat); written != HandStroke::None) {
            last = written;
        } else if (isPlucked(beat)) {
            last = last == HandStroke::Down ? HandStroke::Up : HandStroke::Down;
        }
        turns[i] = last;
    }
}

// The finger of each note alone; a chord takes one for each string.
void fingersByTurns(PlayingStyle style, std::span<const Beat> beats, std::span<HandStroke> turns) {
    HandStroke last = HandStroke::None;
    for (std::size_t i = 0; i < turns.size(); ++i) {
        const Beat& beat = beats[i];
        if (beat.notes.size() != 1 || !isPlucked(beat)) {
            continue;
        }
        const Note& note = beat.notes.front();
        HandStroke finger = fingerStroke(note.effects.pluck);
        if (finger == HandStroke::None && style == FingersAlternate) {
            finger = last == HandStroke::Index ? HandStroke::Middle : HandStroke::Index;
        } else if (finger == HandStroke::None) {
            finger = strokeOn(style, HandStroke::None, note.position ? note.position->string : 0);
            if (finger != HandStroke::None && finger == last) {
                finger = finger == HandStroke::Thumb ? HandStroke::Index : HandStroke::Thumb;
            }
        }
        turns[i] = last = finger;
    }
}

} // namespace

std::span<const PlayingStyle> playingStyles(const Track& track) noexcept {
    const Instrument& instrument = track.instrument();
    if (instrument.kind != InstrumentKind::Fretted) {
        return {};
    }
    const int program = instrument.midiProgram;
    if (program == kBanjoProgram) {
        return kBanjo;
    }
    if (program >= kFirstBass && program <= kLastBass) {
        return program == kPickedBassProgram ? std::span<const PlayingStyle>(kPickedBass)
               : program >= kFirstSlapBass && program <= kLastSlapBass
                   ? std::span<const PlayingStyle>(kSlappedBass)
                   : std::span<const PlayingStyle>(kFingeredBass);
    }
    if (program == kNylonGuitar) {
        const std::optional<Tuning>& tuning = track.staff(0).tuning();
        return tuning && tuning->stringCount() == 4 ? std::span<const PlayingStyle>(kUkulele)
                                                    : std::span<const PlayingStyle>(kPluckedGuitar);
    }
    return kPickedGuitar;
}

PlayingStyle playingStyleOf(const Track& track) noexcept {
    const std::span<const PlayingStyle> styles = playingStyles(track);
    if (styles.empty()) {
        return Auto;
    }
    return std::ranges::contains(styles, track.playingStyle()) ? track.playingStyle()
                                                               : styles.front();
}

HandStroke strokeOn(PlayingStyle style, HandStroke turn, int string) noexcept {
    if (turn != HandStroke::None) {
        return turn;
    }
    if (style == Pick || style == PickAlternate || style == PickDown) {
        return HandStroke::Down;
    }
    if (style == Thumb) {
        return HandStroke::Thumb;
    }
    if (string < 1) {
        return HandStroke::None;
    }
    switch (style) {
    case Fingers:
    case FingersAlternate:
        return string == 1   ? HandStroke::Ring
               : string == 2 ? HandStroke::Middle
               : string == 3 ? HandStroke::Index
                             : HandStroke::Thumb;
    case Hybrid:
        return string > 3 ? HandStroke::Down : string == 3 ? HandStroke::Middle : HandStroke::Ring;
    case Slap:
        return string > 2 ? HandStroke::Slap : HandStroke::Pop;
    case ThreeFinger:
        return string > 2    ? HandStroke::Thumb
               : string == 2 ? HandStroke::Index
                             : HandStroke::Middle;
    case Clawhammer:
        return string == 5 ? HandStroke::Thumb : HandStroke::Index;
    default:
        return HandStroke::None;
    }
}

HandStroke strokeOf(const BeatEffects& beat, const NoteEffects& effects,
                    HandStroke styled) noexcept {
    if (beat.pickStroke != PickStroke::None) {
        return beat.pickStroke == PickStroke::Up ? HandStroke::Up : HandStroke::Down;
    }
    if (effects.pluck != Finger::None) {
        return fingerStroke(effects.pluck);
    }
    if (beat.strum != Strum::None) {
        return beat.strum == Strum::Up ? HandStroke::Up : HandStroke::Down;
    }
    return styled;
}

bool isPlucked(const Beat& beat) noexcept {
    const auto plucked = [](const Note& note) {
        return !note.effects.tiedFromPrevious && !note.effects.legatoFromPrevious;
    };
    return beat.effects.bassTechnique == BassTechnique::None &&
           (std::ranges::any_of(beat.notes, plucked) ||
            std::ranges::any_of(beat.graces, [&](const Grace& grace) {
                return std::ranges::any_of(grace.notes, plucked);
            }));
}

void addBeatTurns(PlayingStyle style, const Voice& voice, std::vector<HandStroke>& turns) {
    const std::size_t before = turns.size();
    turns.resize(before + voice.beats.size(), HandStroke::None);
    const std::span<HandStroke> added = std::span(turns).subspan(before);
    if (style == Pick) {
        pickOnBeat(voice.beats, added);
    } else if (style == PickAlternate) {
        pickByTurns(voice.beats, added);
    } else if (hasTurns(style)) {
        fingersByTurns(style, voice.beats, added);
    }
}

PlayedStrokes::PlayedStrokes(const Song& song)
    : tracks_(song.trackCount()), measures_(song.measureCount()) {
    const std::size_t voices = tracks_.size() * measures_ * Measure::kMaxVoices;
    forEachIndex(0, tracks_.size(), threadsFor(0, voices, kParallelVoices, tracks_.size()),
                 [&](std::size_t t) {
                     const Track& track = song.track(t);
                     Part& part = tracks_[t];
                     part.style = playingStyleOf(track);
                     if (!hasTurns(part.style)) {
                         return;
                     }
                     part.starts.reserve(track.staffCount() * measures_ * Measure::kMaxVoices);
                     for (std::size_t s = 0; s < track.staffCount(); ++s) {
                         for (std::size_t m = 0; m < measures_; ++m) {
                             for (const Voice& voice : track.staff(s).measure(m).voices) {
                                 part.starts.push_back(
                                     static_cast<std::uint32_t>(part.turns.size()));
                                 addBeatTurns(part.style, voice, part.turns);
                             }
                         }
                     }
                 });
}

HandStroke PlayedStrokes::of(const SoundingNote& note, std::size_t measure,
                             int string) const noexcept {
    const Part& part = tracks_[note.track];
    if (part.starts.empty()) {
        return strokeOn(part.style, HandStroke::None, string);
    }
    const std::size_t voice = (note.staff * measures_ + measure) * Measure::kMaxVoices + note.voice;
    return strokeOn(part.style, part.turns[part.starts[voice] + note.beat], string);
}

} // namespace ghostnote::core
