// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/retune.hpp>
#include <ghostnote/core/signature.hpp>

#include "fret_placement.hpp"
#include "lost_ties.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

// Gives every note with a fret position in `content` the pitch its fret plays
// on `tuning` above `capo`, spelled in `key` when it changes.
void soundFrets(Measure& content, const Tuning& tuning, int capo, const KeySignature& key,
                std::size_t measure) {
    const auto sound = [&](Note& note) {
        if (!note.position) {
            return;
        }
        const int string = note.position->string;
        const int fret = note.position->fret;
        if (string < 1 || string > tuning.stringCount()) {
            throw UnplayableNote(
                NoteMisfit{.why = NoteMisfit::Why::NoString, .measure = measure, .string = string});
        }
        if (fret < 0 || capo + fret > Tuning::kMaxFret) {
            throw UnplayableNote(
                NoteMisfit{.why = NoteMisfit::Why::PastNeck, .measure = measure, .fret = fret});
        }
        const int midi = tuning.openString(string).midiNumber() + capo + fret;
        if (midi > kMidiMax) {
            throw UnplayableNote(NoteMisfit{.why = NoteMisfit::Why::AboveMidi,
                                            .measure = measure,
                                            .string = string,
                                            .fret = fret});
        }
        if (midi != note.pitch.midiNumber()) {
            note.pitch = key.spell(midi);
        }
    };
    for (Voice& voice : content.voices) {
        for (Beat& beat : voice.beats) {
            std::ranges::for_each(beat.notes, sound);
            // The grace notes leading into the beat (ADR-0079).
            for (Grace& grace : beat.graces) {
                std::ranges::for_each(grace.notes, sound);
            }
        }
    }
}

// Retuning preserves beat, grace and note order. Only previews need a count.
int changedIn(const Measure& before, const Measure& after) {
    int count = 0;
    const auto compare = [&](const auto& a, const auto& b) {
        for (std::size_t n = 0; n < a.size(); ++n) {
            if (a[n].pitch != b[n].pitch || a[n].position != b[n].position) {
                ++count;
            }
        }
    };
    for (std::size_t v = 0; v < before.voices.size(); ++v) {
        const auto& beats = before.voices[v].beats;
        for (std::size_t i = 0; i < beats.size(); ++i) {
            const auto& next = after.voices[v].beats[i];
            compare(beats[i].notes, next.notes);
            for (std::size_t g = 0; g < next.graces.size(); ++g) {
                compare(beats[i].graces[g].notes, next.graces[g].notes);
            }
        }
    }
    return count;
}

// Moves the notes of measure `m`, in `content`, onto `tuning` above `capo`,
// keeping what `keep` says.
void retune(Measure& content, const Tuning& tuning, int capo, Retune keep, const Song& song,
            detail::FollowedByVoice& followed, std::size_t m) {
    if (keep == Retune::Frets) {
        soundFrets(content, tuning, capo, song.measureHeader(m).keySignature, m);
    } else {
        detail::placeOnStrings(content, tuning, capo, followed, m);
    }
}

} // namespace

std::unique_ptr<Command> makeRetune(const Song& song, const Retuning& what, int* changedNotes) {
    if (changedNotes) {
        *changedNotes = 0;
    }
    if (what.track >= song.trackCount()) {
        throw std::out_of_range("Retune: no such track");
    }
    const Track& track = song.track(what.track);
    if (what.staff >= track.staffCount()) {
        throw std::out_of_range("Retune: no such staff");
    }
    const Staff& staff = track.staff(what.staff);
    if (!staff.tuning()) {
        throw std::invalid_argument("Retune: the staff has no strings");
    }
    if (what.capo < 0 || what.capo > Tuning::kMaxFret) {
        throw std::invalid_argument("Retune: capo outside the neck");
    }
    if (*staff.tuning() == what.tuning && staff.capo() == what.capo) {
        return nullptr;
    }

    std::vector<std::unique_ptr<Command>> commands;
    commands.push_back(
        std::make_unique<SetStaffTuning>(what.track, what.staff, what.tuning, what.capo));
    // The staff's own tuning holds until its first change (ADR-0201); one of
    // another number of strings drops the changes, which no longer match.
    const bool drops = what.tuning.stringCount() != staff.tuning()->stringCount();
    const bool capo = what.capo != staff.capo();
    const Tuning* tuning = &what.tuning;
    std::vector<detail::Seam> seams; // a tied note may lose the string or the key it was held on
    detail::FollowedByVoice followed{};
    for (std::size_t m = 0; m < staff.measureCount(); ++m) {
        const Measure& old = staff.measure(m);
        if (old.tuning && !drops) {
            if (!capo) {
                seams.push_back(detail::seamAt(m, what.track, what.staff));
                break; // the changes keep their tunings, and the capo is the same
            }
            tuning = &*old.tuning;
        }
        detail::addTiedBeats(seams, old, m, what.track, what.staff);
        Measure content = old;
        if (drops) {
            content.tuning.reset();
        }
        retune(content, *tuning, what.capo, what.keep, song, followed, m);
        if (content != old) {
            if (changedNotes) {
                *changedNotes += changedIn(old, content);
            }
            commands.push_back(
                std::make_unique<ReplaceMeasure>(what.track, what.staff, m, std::move(content)));
        }
    }
    return detail::strikeLostTies(
        song,
        std::make_unique<CommandGroup>(std::string(edit_names::kChangeTuning), std::move(commands)),
        std::move(seams));
}

std::unique_ptr<Command> makeTuningChange(const Song& song, const TuningChange& what,
                                          int* changedNotes) {
    if (changedNotes) {
        *changedNotes = 0;
    }
    if (what.track >= song.trackCount()) {
        throw std::out_of_range("Change tuning: no such track");
    }
    const Track& track = song.track(what.track);
    if (what.staff >= track.staffCount()) {
        throw std::out_of_range("Change tuning: no such staff");
    }
    const Staff& staff = track.staff(what.staff);
    if (what.measure >= staff.measureCount()) {
        throw std::out_of_range("Change tuning: no such measure");
    }
    if (!staff.tuning()) {
        throw std::invalid_argument("Change tuning: the staff has no strings");
    }
    if (what.tuning && what.tuning->stringCount() != staff.tuning()->stringCount()) {
        throw std::invalid_argument(
            std::format("Change tuning: the staff has {} strings, the tuning {}",
                        staff.tuning()->stringCount(), what.tuning->stringCount()));
    }
    if (what.measure == 0) {
        if (!what.tuning) {
            return nullptr;
        }
        return makeRetune(song,
                          Retuning{.track = what.track,
                                   .staff = what.staff,
                                   .tuning = *what.tuning,
                                   .capo = staff.capo(),
                                   .keep = what.keep},
                          changedNotes);
    }

    // The tuning in force before the measure needs no change to hold there.
    const Tuning& before = *staff.tuningAt(what.measure - 1);
    const bool changes = what.tuning && *what.tuning != before;
    const Measure& first = staff.measure(what.measure);
    if (changes ? first.tuning && *first.tuning == *what.tuning : !first.tuning) {
        return nullptr;
    }
    const Tuning& was = *staff.tuningAt(what.measure);
    const Tuning& tuning = changes ? *what.tuning : before;

    std::vector<std::unique_ptr<Command>> commands;
    std::vector<detail::Seam> seams{detail::seamAt(what.measure, what.track, what.staff)};
    detail::FollowedByVoice followed{};
    std::size_t m = what.measure;
    for (; m < staff.measureCount(); ++m) {
        const Measure& old = staff.measure(m);
        if (m > what.measure && (old.tuning || was == tuning)) {
            break; // the next change, or nothing for the notes to move to
        }
        Measure content = old;
        if (m == what.measure) {
            content.tuning =
                changes ? SharedOptional<Tuning>(*what.tuning) : SharedOptional<Tuning>{};
        }
        if (was != tuning) {
            detail::addTiedBeats(seams, old, m, what.track, what.staff);
            retune(content, tuning, staff.capo(), what.keep, song, followed, m);
        }
        if (m == what.measure || content != old) {
            if (changedNotes) {
                *changedNotes += changedIn(old, content);
            }
            commands.push_back(
                std::make_unique<ReplaceMeasure>(what.track, what.staff, m, std::move(content)));
        }
    }
    seams.push_back(detail::seamAt(m, what.track, what.staff));
    return detail::strikeLostTies(
        song,
        std::make_unique<CommandGroup>(std::string(edit_names::kChangeTuning), std::move(commands)),
        std::move(seams));
}

std::unique_ptr<Command> replaceWrittenMeasure(const Song& song, std::size_t track, std::size_t s,
                                               std::size_t m, Measure content) {
    const Staff& staff = song.track(track).staff(s);
    const Measure& prior = staff.measure(m);
    if (content.tuning &&
        (!staff.tuning() || content.tuning->stringCount() != staff.tuning()->stringCount())) {
        throw std::invalid_argument("Write measure: its tuning must match the staff's strings");
    }
    std::optional<Tuning> initial;
    if (m == 0 && content.tuning) {
        if (*content.tuning != *staff.tuning()) {
            initial = *content.tuning;
        }
        content.tuning.reset();
    }
    if (!initial && content == prior) {
        return nullptr;
    }
    // The ties written are what is asked for; those of the measure after may be cut.
    std::vector<detail::Seam> seams{detail::seamAt(m + 1, track, s)};
    if (!initial && (content.tuning == prior.tuning || !staff.tuning())) {
        return detail::strikeLostTies(
            song,
            std::make_unique<ReplaceMeasure>(track, s, m, std::move(content),
                                             std::string(edit_names::kWriteMeasure)),
            std::move(seams));
    }

    const Tuning& oldTuning = *staff.tuningAt(m);
    const Tuning tuning = initial          ? *initial
                          : content.tuning ? *content.tuning
                          : m > 0          ? *staff.tuningAt(m - 1)
                                           : *staff.tuning();
    std::vector<std::unique_ptr<Command>> commands;
    if (initial) {
        commands.push_back(std::make_unique<SetStaffTuning>(track, s, tuning, staff.capo()));
    }
    commands.push_back(std::make_unique<ReplaceMeasure>(track, s, m, std::move(content),
                                                        std::string(edit_names::kWriteMeasure)));
    if (oldTuning != tuning) {
        detail::FollowedByVoice followed{};
        std::size_t next = m + 1;
        for (; next < staff.measureCount(); ++next) {
            const Measure& old = staff.measure(next);
            if (old.tuning) {
                break;
            }
            if (old.isEmpty()) {
                continue;
            }
            Measure moved = old;
            detail::addTiedBeats(seams, old, next, track, s);
            detail::placeOnStrings(moved, tuning, staff.capo(), followed, next);
            if (moved != old) {
                commands.push_back(
                    std::make_unique<ReplaceMeasure>(track, s, next, std::move(moved)));
            }
        }
        seams.push_back(detail::seamAt(next, track, s));
    }
    return detail::strikeLostTies(
        song,
        std::make_unique<CommandGroup>(std::string(edit_names::kWriteMeasure), std::move(commands)),
        std::move(seams));
}

} // namespace ghostnote::core
