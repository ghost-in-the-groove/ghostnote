// SPDX-License-Identifier: AGPL-3.0-or-later
#include "note_edits.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

namespace ghostnote::core::detail {

namespace {

template <typename... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

/// What `edit` makes of a note of a chain: `head` for the note struck.
bool takes(const Note& note, bool head, const NoteEdit& edit) {
    return std::visit(
        Overloaded{[&](const NoteVelocity& velocity) { return note.effects.velocity == velocity; },
                   [&](const NoteTiming& timing) {
                       return note.effects.timing == (head ? timing : NoteTiming{});
                   }},
        edit);
}

void apply(Note& note, bool head, const NoteEdit& edit) {
    std::visit(Overloaded{[&](const NoteVelocity& velocity) { note.effects.velocity = velocity; },
                          [&](const NoteTiming& timing) {
                              note.effects.timing = head ? timing : NoteTiming{};
                          }},
               edit);
}

/// A note of a chain to edit, and whether it is the note struck.
struct ChainNote {
    TiePlace place;
    bool head = false;
};

/// The entry of `commands`, the measures an edit named `name` changed.
Entry entryOf(std::vector<std::unique_ptr<Command>> commands, std::string_view name,
              const Caret& caret) {
    if (commands.empty()) {
        return unchanged(caret);
    }
    if (commands.size() == 1) {
        return Entry{.command = std::move(commands.front()), .caret = caret};
    }
    return Entry{.command = std::make_unique<CommandGroup>(std::string(name), std::move(commands)),
                 .caret = caret};
}

/// Puts the note at `index` of a chord back where a chord keeps it: from the
/// highest string (1) down, as entering a fret does.
void keepStringOrder(std::vector<Note>& notes, std::size_t index) {
    const auto at = notes.begin() + static_cast<std::ptrdiff_t>(index);
    const int string = at->position->string;
    const auto place = std::ranges::find_if(notes, [&](const Note& other) {
        return &other != &*at && other.position && other.position->string > string;
    });
    if (place < at) {
        std::rotate(place, at, at + 1);
    } else if (place > at + 1) {
        std::rotate(at, at + 1, place);
    }
}

} // namespace

std::string_view undoName(const NoteEdit& edit) noexcept {
    return std::holds_alternative<NoteVelocity>(edit) ? edit_names::kChangeNoteVelocity
                                                      : edit_names::kChangeNoteTiming;
}

Entry editChains(const Song& song, NoteVoice where, std::span<const TiePlace> notes,
                 const NoteEdit& edit, const Caret& caret) {
    if (notes.empty()) {
        return refuse(caret, Refusal::NothingAtCaret);
    }
    const Staff& staff = song.track(where.track).staff(where.staff);
    const TieChains chains(song, staff, where.voice);
    std::vector<ChainNote> chain;
    for (const TiePlace& note : notes) {
        const TiePlace head = chains.head(note);
        if (chains.noteAt(head) == nullptr) {
            continue;
        }
        bool struck = true;
        for (std::optional<TiePlace> at = head; at; at = chains.next(*at)) {
            chain.push_back({.place = *at, .head = struck});
            struck = false;
        }
    }
    // In the order of the song, each note once: two notes of one chain name it twice.
    std::ranges::sort(chain, [](const ChainNote& a, const ChainNote& b) {
        return std::tie(a.place, b.head) < std::tie(b.place, a.head);
    });
    const auto twice = std::ranges::unique(chain, {}, &ChainNote::place);
    chain.erase(twice.begin(), twice.end());

    const std::string_view name = undoName(edit);
    std::vector<std::unique_ptr<Command>> commands;
    for (auto first = chain.begin(); first != chain.end();) {
        const std::size_t m = first->place.measure;
        const auto last = std::ranges::find_if(
            first, chain.end(), [m](const ChainNote& item) { return item.place.measure != m; });
        const bool changes = std::any_of(first, last, [&](const ChainNote& item) {
            return !takes(*chains.noteAt(item.place), item.head, edit);
        });
        if (changes) {
            Measure content = staff.measure(m);
            for (auto item = first; item != last; ++item) {
                apply(content.voices[where.voice].beats[item->place.beat].notes[item->place.note],
                      item->head, edit);
            }
            commands.push_back(std::make_unique<ReplaceMeasure>(
                where.track, where.staff, m, std::move(content), std::string(name),
                ReplaceMeasure::SoundChange::Changed, ReplaceMeasure::LayoutChange::Unchanged));
        }
        first = last;
    }
    return entryOf(std::move(commands), name, caret);
}

Entry moveChainToString(const Song& song, const Caret& caret, int strings, std::string_view name) {
    if (strings == 0) {
        return unchanged(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (!staff.isFretted()) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    if (onFreeSlot(song, caret)) {
        return refuse(caret, Refusal::NothingAtCaret);
    }
    const Beat& beat = staff.measure(caret.measure).voices.at(caret.voice).beats[caret.beat];
    const Note* note = noteOnString(beat, caret.string);
    if (note == nullptr) {
        return refuse(caret, Refusal::NothingAtCaret);
    }
    const TieChains chains(song, staff, caret.voice);
    const std::vector<TiePlace> chain =
        chains.from(chains.head({.measure = caret.measure,
                                 .beat = caret.beat,
                                 .note = static_cast<std::size_t>(note - beat.notes.data())}));
    // A tie into a measure under another tuning (ADR-0201) holds no string
    // the note could move to on every beat.
    const Tuning* tuning = staff.tuningAt(caret.measure);
    if (tuning == nullptr || std::ranges::any_of(chain, [&](const TiePlace& at) {
            const Tuning* there = staff.tuningAt(at.measure);
            return there == nullptr || *there != *tuning;
        })) {
        return refuse(caret, Refusal::NoString);
    }

    // The strings-th string that way that reaches the note and is free on
    // every beat the chain holds; a re-entrant tuning may skip one that does not.
    const int midi = note->pitch.midiNumber();
    const int step = strings < 0 ? -1 : 1;
    int remaining = std::abs(strings);
    int string = 0;
    int fret = 0;
    for (int s = caret.string + step; s >= 1 && s <= tuning->stringCount(); s += step) {
        const std::optional<int> f = tuning->fretFor(s, midi, staff.capo());
        const bool free = std::ranges::none_of(chain, [&](const TiePlace& at) {
            return noteOnString(staff.measure(at.measure).voices[caret.voice].beats[at.beat], s) !=
                   nullptr;
        });
        if (f && free && --remaining == 0) {
            string = s;
            fret = *f;
            break;
        }
    }
    if (string == 0) {
        return refuse(caret, Refusal::NoString);
    }
    const std::optional<Harmonic> shiftedHarmonic =
        movedHarmonic(note->effects.harmonic, note->position->fret, fret);
    if (!shiftedHarmonic) {
        return refuse(caret, Refusal::NoNaturalHarmonic);
    }
    const Harmonic harmonic = *shiftedHarmonic;

    const FretPosition place{.string = static_cast<std::int8_t>(string),
                             .fret = static_cast<std::int8_t>(fret)};
    std::vector<std::unique_ptr<Command>> commands;
    for (auto first = chain.begin(); first != chain.end();) {
        const std::size_t m = first->measure;
        Measure content = staff.measure(m);
        for (; first != chain.end() && first->measure == m; ++first) {
            std::vector<Note>& chord = content.voices[caret.voice].beats[first->beat].notes;
            Note& moved = chord[first->note];
            moved.position = place;
            if (moved.effects.harmonic.kind == HarmonicKind::Natural) {
                moved.effects.harmonic.fretTenths = harmonic.fretTenths;
            }
            keepStringOrder(chord, first->note);
        }
        commands.push_back(std::make_unique<ReplaceMeasure>(caret.track, caret.staff, m,
                                                            std::move(content), std::string(name)));
    }
    Caret moved = caret;
    moved.string = string;
    return entryOf(std::move(commands), name, moved);
}

std::optional<Harmonic> movedHarmonic(Harmonic harmonic, int fromFret, int toFret) {
    if (harmonic.kind != HarmonicKind::Natural) {
        return harmonic;
    }
    constexpr int kTenths = 10;
    const int shifted = static_cast<int>(harmonic.fretTenths) + (toFret - fromFret) * kTenths;
    if (shifted < 0 || shifted > Tuning::kMaxFret * kTenths) {
        return std::nullopt;
    }
    if (!naturalHarmonicSemitones(static_cast<double>(shifted) / static_cast<double>(kTenths))) {
        return std::nullopt;
    }
    harmonic.fretTenths = static_cast<std::int16_t>(shifted);
    return harmonic;
}

const Note* noteOnString(const Beat& beat, int string) noexcept {
    const auto found = std::ranges::find_if(beat.notes, [string](const Note& note) {
        return note.position && note.position->string == string;
    });
    return found == beat.notes.end() ? nullptr : &*found;
}

std::optional<Dynamic> struckDynamic(const std::vector<Note>& notes) noexcept {
    std::optional<Dynamic> loudest;
    for (const Note& note : notes) {
        if (!note.effects.tiedFromPrevious && (!loudest || note.effects.dynamic > *loudest)) {
            loudest = note.effects.dynamic;
        }
    }
    return loudest;
}

Dynamic dynamicInForce(const Staff& staff, std::size_t measure, const Fraction& until) {
    for (std::size_t m = measure + 1; m-- > 0;) {
        std::optional<Fraction> latest;
        std::optional<Dynamic> loudest;
        for (const Voice& voice : staff.measure(m).voices) {
            Fraction start;
            for (const Beat& beat : voice.beats) {
                if (m == measure && until < start) {
                    break;
                }
                if (const std::optional<Dynamic> struck = struckDynamic(beat.notes)) {
                    if (!latest || *latest < start) {
                        latest = start;
                        loudest = struck;
                    } else if (*latest == start && *struck > *loudest) {
                        loudest = struck;
                    }
                }
                start += beat.duration.length();
            }
        }
        if (loudest) {
            return *loudest;
        }
    }
    return Dynamic::MF;
}

Interval writtenInterval(int offset) noexcept {
    const int octaves = floorDiv(offset, kSemitonesPerOctave);
    const int chromatic = offset - kSemitonesPerOctave * octaves;
    return Interval{.steps = static_cast<int>(std::lround(chromatic * 7.0 / 12.0)) + 7 * octaves,
                    .semitones = offset};
}

BeatEffects restEffects(const BeatEffects& effects) {
    return BeatEffects{.hairpin = effects.hairpin,
                       .fermata = effects.fermata,
                       .slur = effects.slur,
                       .ottava = effects.ottava,
                       .pedal = effects.pedal,
                       .wah = effects.wah,
                       .pizzicato = effects.pizzicato};
}

} // namespace ghostnote::core::detail
