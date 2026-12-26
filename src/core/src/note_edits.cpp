// SPDX-License-Identifier: AGPL-3.0-or-later
#include "note_edits.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

namespace ghostnote::core::detail {

namespace {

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

std::optional<int> naturalPartial(const Harmonic& harmonic) {
    return harmonic.kind == HarmonicKind::Natural
               ? naturalHarmonicSemitones(static_cast<double>(harmonic.fretTenths) / 10.0)
               : std::nullopt;
}

std::optional<Touched> sameHarmonicOn(const Tuning& tuning, int capo, int string, const Note& note,
                                      int partial) {
    const int fret = note.position->fret;
    const int open = note.pitch.midiNumber() - fret; // of its string, with the capo
    const Harmonic& harmonic = note.effects.harmonic;
    const int above = open + partial - tuning.openString(string).midiNumber() - capo;
    std::optional<int> node;
    for (int f = 1; capo + f <= Tuning::kMaxFret; ++f) {
        if (naturalHarmonicSemitones(f) == above &&
            (!node || std::abs(f - fret) < std::abs(*node - fret))) {
            node = f;
        }
    }
    if (node) {
        return Touched{.fret = *node,
                       .harmonic = harmonicAt(HarmonicKind::Natural, *node).value_or(harmonic)};
    }
    if (const std::optional<int> stopped = tuning.fretFor(string, open, capo)) {
        return Touched{
            .fret = *stopped,
            .harmonic = {.kind = HarmonicKind::Artificial, .fretTenths = harmonic.fretTenths}};
    }
    return std::nullopt;
}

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

namespace {

// `strings` counted from the caret's or, when set, the string `exact`.
Entry moveChain(const Song& song, const Caret& caret, int strings, std::optional<int> exact,
                std::string_view name) {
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
    // The chain sounds as the note struck: a natural harmonic of it is a
    // partial of its open string, which another string rings elsewhere.
    const int midi = note->pitch.midiNumber();
    Note struck = *note;
    struck.effects.harmonic = chains.noteAt(chain.front())->effects.harmonic;
    const std::optional<int> partial = naturalPartial(struck.effects.harmonic);
    const auto reach = [&](int s) -> std::optional<Touched> {
        if (partial) {
            return sameHarmonicOn(*tuning, staff.capo(), s, struck, *partial);
        }
        const std::optional<int> fret = tuning->fretFor(s, midi, staff.capo());
        return fret ? std::optional(Touched{.fret = *fret, .harmonic = {}}) : std::nullopt;
    };
    const int step = strings < 0 ? -1 : 1;
    int remaining = std::abs(strings);
    int string = 0;
    Touched touched;
    for (int s = caret.string + step; s >= 1 && s <= tuning->stringCount(); s += step) {
        const std::optional<Touched> there = reach(s);
        const bool free = std::ranges::none_of(chain, [&](const TiePlace& at) {
            return noteOnString(staff.measure(at.measure).voices[caret.voice].beats[at.beat], s) !=
                   nullptr;
        });
        if (s == exact && there && !free) {
            return refuse(caret, Refusal::Occupied);
        }
        if (there && free && (exact ? s == *exact : --remaining == 0)) {
            string = s;
            touched = *there;
            break;
        }
    }
    if (string == 0) {
        return refuse(caret, Refusal::NoString);
    }

    const FretPosition place{.string = static_cast<std::int8_t>(string),
                             .fret = static_cast<std::int8_t>(touched.fret)};
    std::vector<std::unique_ptr<Command>> commands;
    for (auto first = chain.begin(); first != chain.end();) {
        const std::size_t m = first->measure;
        Measure content = staff.measure(m);
        for (; first != chain.end() && first->measure == m; ++first) {
            std::vector<Note>& chord = content.voices[caret.voice].beats[first->beat].notes;
            Note& moved = chord[first->note];
            moved.position = place;
            if (partial) {
                moved.pitch = song.measureHeader(m).keySignature.spell(
                    tuning->openString(string).midiNumber() + staff.capo() + touched.fret);
                if (moved.effects.harmonic.kind == HarmonicKind::Natural) {
                    moved.effects.harmonic = touched.harmonic;
                }
            } else {
                // Not heard under a plain note, but it is written, and heard once
                // the tie is cut: its node goes along with the fret.
                const std::optional<Harmonic> own =
                    movedHarmonic(moved.effects.harmonic, note->position->fret, touched.fret);
                if (!own) {
                    return refuse(caret, Refusal::NoNaturalHarmonic);
                }
                moved.effects.harmonic = *own;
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

} // namespace

Entry moveChainToString(const Song& song, const Caret& caret, int strings, std::string_view name) {
    return strings == 0 ? unchanged(caret) : moveChain(song, caret, strings, std::nullopt, name);
}

Entry moveChainOnString(const Song& song, const Caret& caret, int string, std::string_view name) {
    return string == caret.string ? unchanged(caret)
                                  : moveChain(song, caret, string - caret.string, string, name);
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

} // namespace ghostnote::core::detail
