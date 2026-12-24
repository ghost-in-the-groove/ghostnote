// SPDX-License-Identifier: AGPL-3.0-or-later
// Random edits of the kinds an editor makes, for the tests that check what an
// edit does to the pages and that a song of any edit survives a round trip.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>

#include "portable_random.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::test {

/// The first note of `measure`, or null.
inline core::Note* firstNote(core::Measure& measure) {
    for (auto& voice : measure.voices) {
        for (auto& beat : voice.beats) {
            if (!beat.notes.empty()) {
                return &beat.notes.front();
            }
        }
    }
    return nullptr;
}

/// The beats of the first voice of `measure` that has notes, or none.
inline std::vector<core::Beat>* firstVoiceWithNotes(core::Measure& measure) {
    for (auto& voice : measure.voices) {
        for (const auto& beat : voice.beats) {
            if (!beat.notes.empty()) {
                return &voice.beats;
            }
        }
    }
    return nullptr;
}

/// `note` a whole step lower on `staff`, or null when it cannot go there. On a
/// fretted staff, on a string `taken` does not hold, as a guitarist plays two
/// voices; never on a drum staff, whose notes are kit pieces.
inline std::optional<core::Note> stepBelow(const core::Staff& staff, const core::Note& note,
                                           std::vector<int>& taken) {
    if (staff.clef() == core::Clef::Percussion || note.pitch.midiNumber() < 2) {
        return std::nullopt;
    }
    const core::Pitch lower = core::Pitch::fromMidi(note.pitch.midiNumber() - 2);
    if (!staff.isFretted()) {
        return core::Note{.pitch = lower};
    }
    for (const core::FretPosition at : staff.tuning()->positionsFor(lower, staff.capo())) {
        if (std::ranges::find(taken, at.string) == taken.end()) {
            taken.push_back(at.string);
            return staff.frettedNote(at.string, at.fret);
        }
    }
    return std::nullopt;
}

/// One edit of the kinds an editor makes, at a random place: a measure's
/// notes, a note's or beat's effects, lyrics, chord symbols, a second voice, a
/// measure's header, a staff's clef or tuning or a track's sound changes. Returns what it did,
/// to name it when a check fails.
inline std::string edit(core::Song& song, std::mt19937& random) {
    using namespace ghostnote::core;
    const std::size_t m = pick(random, song.measureCount());
    const std::size_t t = pick(random, song.trackCount());
    Track& track = song.track(t);
    const std::size_t s = pick(random, track.staffCount());
    Staff& staff = track.staff(s);
    MeasureHeader& header = song.measureHeader(m);
    const std::size_t which = pick(random, 24);
    // What the edit did, at measure m of track t, staff s (from 0).
    const auto did = [&](std::string_view what) {
        return std::format("{} at measure {} of track {}, staff {}", what, m, t, s);
    };
    switch (which) {
    case 0: { // another measure's notes, as paste does
        const std::size_t from = pick(random, song.measureCount());
        staff.measure(m) = staff.measure(from);
        return did(std::format("the notes of measure {}", from));
    }
    case 1:
        staff.measure(m) = Measure{};
        return did("the notes cleared");
    case 2:
        if (Note* note = firstNote(staff.measure(m))) {
            note->effects.tiedFromPrevious = !note->effects.tiedFromPrevious;
        }
        return did("a tie toggled");
    case 3:
        if (Note* note = firstNote(staff.measure(m))) {
            note->effects.palmMute = !note->effects.palmMute;
            note->effects.letRing = pick(random, 2) == 0;
        }
        return did("palm mute and let ring");
    case 4: {
        constexpr std::array kDynamics{Dynamic::P, Dynamic::MF, Dynamic::FF};
        if (Note* note = firstNote(staff.measure(m))) {
            note->effects.dynamic = kDynamics[pick(random, kDynamics.size())];
        }
        return did("a dynamic");
    }
    case 5:
        if (header.tempoChanges.empty()) {
            header.tempoChanges.push_back(TempoChange{
                .offset = {}, .tempo = Tempo(60.0 + static_cast<double>(pick(random, 120)))});
            return did("a tempo change");
        }
        header.tempoChanges.clear();
        return did("the tempo changes removed");
    case 6:
        header.repeatStart = !header.repeatStart;
        return did("a repeat start toggled");
    case 7:
        header.repeatTimes =
            header.repeatEnd() ? 0 : static_cast<std::uint8_t>(2 + pick(random, 3));
        header.alternateEndings = static_cast<std::uint8_t>(pick(random, 4));
        return did("a repeat end and endings");
    case 8:
        song.setStartTempo(Tempo(60.0 + static_cast<double>(pick(random, 120))));
        return did("the start tempo");
    case 9: { // a clef change, or none (ADR-0087)
        constexpr std::array kClefs{Clef::Treble, Clef::Bass, Clef::Alto};
        const std::size_t clef = pick(random, kClefs.size() + 1);
        staff.measure(m).clef = clef < kClefs.size() ? std::optional(kClefs[clef]) : std::nullopt;
        return did("a clef change");
    }
    case 10: { // an octave line over the whole measure, running on into its neighbours
        constexpr std::array kOttavas{Ottava::None, Ottava::Alta, Ottava::Bassa};
        const Ottava ottava = kOttavas[pick(random, kOttavas.size())];
        for (auto& voice : staff.measure(m).voices) {
            for (auto& beat : voice.beats) {
                beat.effects.ottava = ottava;
            }
        }
        return did("an octave line");
    }
    case 11: { // the pedal over the whole measure, changed on its first beat or not
        constexpr std::array kPedals{Pedal::None, Pedal::Down, Pedal::Change};
        const Pedal pedal = kPedals[pick(random, kPedals.size())];
        for (auto& voice : staff.measure(m).voices) {
            for (auto& beat : voice.beats) {
                beat.effects.pedal = &beat == &voice.beats.front() ? pedal
                                     : pedal == Pedal::None        ? Pedal::None
                                                                   : Pedal::Down;
            }
        }
        return did("a pedal");
    }
    case 12: // a hammer-on from the measure before, slurred on it (ADR-0097)
        if (Note* note = firstNote(staff.measure(m))) {
            note->effects.legatoFromPrevious = !note->effects.legatoFromPrevious;
        }
        return did("a hammer-on toggled");
    case 13: // a slide to the next note, drawn on to it (ADR-0098)
        if (Note* note = firstNote(staff.measure(m))) {
            note->effects.slideOut =
                note->effects.slideOut == SlideOut::None ? SlideOut::Shift : SlideOut::None;
        }
        return did("a slide toggled");
    case 14: { // a syllable on every note of the first voice, one held over them
               // and the notes after, or none (ADR-0084)
        constexpr std::array<std::string_view, 4> kWords{"la", "Hal", "le", "lujah"};
        const std::size_t kind = pick(random, 3); // none, words, held
        const bool sung = kind != 0;
        if (std::vector<Beat>* beats = firstVoiceWithNotes(staff.measure(m))) {
            std::size_t word = pick(random, kWords.size());
            bool first = true;
            for (Beat& beat : *beats) {
                if (beat.notes.empty() || !sung || (kind == 2 && !first)) {
                    beat.lyrics = {};
                    continue;
                }
                beat.lyrics = SharedOptional(
                    std::vector<Syllable>{Syllable{.text = std::string(kWords[word]),
                                                   .hyphen = kind == 1 && word % 2 == 0,
                                                   .extend = kind == 2,
                                                   .lineEnd = word == 3}});
                word = (word + 1) % kWords.size();
                first = false;
            }
        }
        return did(kind == 2 ? "a held syllable" : sung ? "lyrics" : "the lyrics removed");
    }
    case 15: { // a chord symbol on every other beat, or none
        constexpr std::array<std::string_view, 4> kNames{"Cmaj7", "F#m7b5", "G7sus4", "Bb"};
        const bool named = pick(random, 3) != 0;
        std::vector<Beat>& beats = staff.measure(m).voices[0].beats;
        for (std::size_t b = 0; b < beats.size(); ++b) {
            beats[b].chord = named && b % 2 == 0
                                 ? SharedOptional(ChordSymbol{
                                       .name = std::string(kNames[(b / 2 + m) % kNames.size()])})
                                 : SharedOptional<ChordSymbol>{};
        }
        return did(named ? "chord symbols" : "the chord symbols removed");
    }
    case 16: { // a second voice a whole step under the first, or none (ADR-0151)
        Measure& measure = staff.measure(m);
        if (pick(random, 3) == 0) {
            measure.voices[1] = {};
            return did("the second voice removed");
        }
        Voice second;
        for (const Beat& beat : measure.voices[0].beats) {
            Beat lower{.duration = beat.duration};
            std::vector<int> taken; // the strings the first voice's notes are on
            for (const Note& note : beat.notes) {
                if (note.position) {
                    taken.push_back(note.position->string);
                }
            }
            for (const Note& note : beat.notes) {
                if (const std::optional<Note> below = stepBelow(staff, note, taken)) {
                    lower.notes.push_back(*below);
                }
            }
            second.beats.push_back(std::move(lower));
        }
        measure.voices[1] = std::move(second);
        return did("a second voice");
    }
    case 17: { // room before a beat, or none (ADR-0152)
        std::vector<Beat>& beats = staff.measure(m).voices[0].beats;
        if (beats.empty()) {
            return did("no beat to give room");
        }
        const std::size_t b = pick(random, beats.size());
        beats[b].room = static_cast<std::int8_t>(static_cast<int>(pick(random, 49)) - 8);
        return did(std::format("room {} before beat {}", static_cast<int>(beats[b].room), b));
    }
    case 18: { // a stored break or keep, or a measure's spacing, in the song's or the
               // track's layouts (ADR-0152)
        const LayoutScope scope =
            pick(random, 2) == 0 ? LayoutScope::song() : LayoutScope::ofTrack(t);
        const std::string_view whose = scope.track ? "track's" : "song's";
        const MeasureLayouts& stored = song.measureLayouts(scope);
        std::vector<MeasureLayout> layouts =
            stored ? *stored : std::vector<MeasureLayout>(song.measureCount());
        std::string what;
        if (pick(random, 2) == 0) {
            const auto kind = static_cast<Break>(pick(random, 4));
            layouts[m].breakBefore = kind;
            what = std::format("a {} break in the {} layouts", nameOf(kind), whose);
        } else {
            constexpr std::array<std::uint8_t, 5> kSpacings{50, 80, 100, 150, 200};
            layouts[m].spacing = kSpacings[pick(random, kSpacings.size())];
            what = std::format("spacing {} in the {} layouts", static_cast<int>(layouts[m].spacing),
                               whose);
        }
        song.setMeasureLayouts(scope, MeasureLayouts(std::move(layouts)));
        return did(what);
    }
    case 19: { // a sound change on a beat of the measure, or none (ADR-0208)
        std::vector<MixChange> changes = track.mixChanges();
        std::erase_if(changes, [m](const MixChange& change) {
            return change.measure == m && change.parameter == MixParameter::Program;
        });
        std::string what = "no sound change";
        const std::vector<Beat>& beats = track.staff(0).measure(m).voices[0].beats;
        if (track.instrument().kind != InstrumentKind::Percussion && pick(random, 3) != 0) {
            const std::size_t b = beats.empty() ? 0 : pick(random, beats.size());
            Fraction at;
            for (std::size_t i = 0; i < b; ++i) {
                at += beats[i].duration.length();
            }
            if (at >= header.timeSignature.measureLength()) {
                at = Fraction();
            }
            const auto program = static_cast<int>(pick(random, 128));
            changes.push_back(MixChange{.measure = m,
                                        .offset = at,
                                        .parameter = MixParameter::Program,
                                        .value = static_cast<double>(program)});
            what = std::format("a sound change to program {} at beat {}", program, b);
        }
        song.setMixChanges(t, std::move(changes));
        return did(what);
    }
    case 20: { // a tuning change on a fretted staff, or none (ADR-0201)
        std::string what = "no tuning change";
        staff.measure(m).tuning = SharedOptional<Tuning>();
        if (staff.isFretted() && pick(random, 3) != 0) {
            const Tuning& from = *staff.tuning();
            std::vector<Pitch> strings;
            for (int string = 1; string <= from.stringCount(); ++string) {
                strings.push_back(from.openString(string));
            }
            const int down = 1 + static_cast<int>(pick(random, 2));
            strings.back() = Pitch::fromMidi(strings.back().midiNumber() - down);
            const Tuning tuning{std::span<const Pitch>(strings)};
            // At the first measure, the staff's own tuning changes instead, as
            // core's makeTuningChange() does it (ADR-0201).
            if (m == 0) {
                staff.setTuning(tuning, staff.capo());
            } else {
                staff.measure(m).tuning = SharedOptional<Tuning>(tuning);
            }
            what = std::format("a tuning change, the lowest string {} semitones down", down);
        }
        return did(what);
    }
    case 21: { // the marks of a beat, several at once, or none (ADR-0478)
        std::vector<Beat>* beats = firstVoiceWithNotes(staff.measure(m));
        if (beats == nullptr) {
            return did("no beat to mark");
        }
        Beat& beat = (*beats)[pick(random, beats->size())];
        BeatEffects& effects = beat.effects;
        const auto some = [&random] {
            return pick(random, 3) == 0;
        };
        effects.pickStroke = some() ? PickStroke::Down : PickStroke::None;
        effects.strum = some() ? Strum::Down : some() ? Strum::Up : Strum::None;
        effects.strumStyle = static_cast<StrumStyle>(pick(random, 3));
        effects.fade = static_cast<Fade>(pick(random, 4));
        effects.stress = some() ? Stress::Sforzato : Stress::None;
        effects.fermata = some() ? Fermata::Normal : Fermata::None;
        effects.wah = some() ? Wah::Open : Wah::None;
        effects.golpe = some();
        effects.bassTechnique = some() ? BassTechnique::LeftTap : BassTechnique::None;
        effects.pickScrape = some() ? PickScrape::Down : PickScrape::None;
        effects.barVibrato = some() ? Vibrato::Wide : Vibrato::None;
        return did("the marks of a beat");
    }
    case 22: { // the marks of a note, several at once, or none
        Note* note = firstNote(staff.measure(m));
        if (note == nullptr) {
            return did("no note to mark");
        }
        NoteEffects& effects = note->effects;
        const auto some = [&random] {
            return pick(random, 3) == 0;
        };
        effects.staccato = some();
        effects.accent = some() ? Accent::Marcato : Accent::None;
        effects.vibrato = some() ? Vibrato::Slight : Vibrato::None;
        effects.ornament = some() ? Ornament::Turn : Ornament::None;
        effects.fingering = some() ? Finger::Ring : Finger::None;
        effects.pluck = some() ? Finger::Index : Finger::None;
        return did("the marks of a note");
    }
    default:
        header.keySignature = KeySignature(static_cast<int>(pick(random, 15)) - 7, KeyMode::Major);
        return did("a key signature");
    }
}

} // namespace ghostnote::test
