// SPDX-License-Identifier: AGPL-3.0-or-later
#include "lost_ties.hpp"

#include <ghostnote/core/tie_chain.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <tuple>
#include <utility>

namespace ghostnote::core::detail {

namespace {

/// Calls `visit(track, staff, voice)` for each voice of `song` that `seam` is of.
template <typename Visit>
void forVoices(const Song& song, const Seam& seam, const Visit& visit) {
    const auto in = [](std::size_t one, std::size_t each) {
        return one == Seam::kEvery || one == each;
    };
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        if (!in(seam.track, t)) {
            continue;
        }
        for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
            for (std::size_t v = 0; in(seam.staff, s) && v < Measure::kMaxVoices; ++v) {
                if (in(seam.voice, v)) {
                    visit(t, s, v);
                }
            }
        }
    }
}

/// The beat of `staff` at `place`; null when there is none.
const Beat* beatAt(const Staff& staff, std::size_t voice, const Seam::Place& place) {
    if (place.measure >= staff.measureCount()) {
        return nullptr;
    }
    const std::vector<Beat>& beats = staff.measure(place.measure).voices.at(voice).beats;
    return place.beat < beats.size() ? &beats[place.beat] : nullptr;
}

bool startsTied(const Song& song, const Seam& seam) {
    bool tied = false;
    forVoices(song, seam, [&](std::size_t t, std::size_t s, std::size_t v) {
        const Beat* beat = beatAt(song.track(t).staff(s), v, *seam.before);
        tied = tied || (beat != nullptr && std::ranges::any_of(beat->notes, [](const Note& note) {
                            return note.effects.tiedFromPrevious;
                        }));
    });
    return tied;
}

} // namespace

std::unique_ptr<Command> strikeLostTies(const Song& song, std::unique_ptr<Command> edit,
                                        std::vector<Seam> seams) {
    if (edit == nullptr) {
        return edit;
    }
    // Most edits meet no tie: those cost no copy of the song.
    std::erase_if(seams, [&](const Seam& seam) { return seam.before && !startsTied(song, seam); });
    if (seams.empty()) {
        return edit;
    }
    Song after = song; // its measures are shared with `song`
    edit->apply(after);
    std::map<std::tuple<std::size_t, std::size_t, std::size_t>, Measure> struck;
    for (const Seam& seam : seams) {
        forVoices(after, seam, [&](std::size_t t, std::size_t s, std::size_t v) {
            const Staff& staff = std::as_const(after).track(t).staff(s);
            const Beat* beat = beatAt(staff, v, seam.after);
            if (beat == nullptr) {
                return;
            }
            // As they sound: a note after a measure repeat is held from the music it repeats.
            const TieChains now(after, staff, v, TieReading::Sounding);
            for (std::size_t n = 0; n < beat->notes.size(); ++n) {
                if (!beat->notes[n].effects.tiedFromPrevious ||
                    now.previous(
                        {.measure = seam.after.measure, .beat = seam.after.beat, .note = n})) {
                    continue;
                }
                const Note* head = nullptr;
                if (seam.before) {
                    const TieChains was(song, song.track(t).staff(s), v, TieReading::Sounding);
                    const TiePlace place{
                        .measure = seam.before->measure, .beat = seam.before->beat, .note = n};
                    if (!was.previous(place)) {
                        continue; // it was tied to nothing already
                    }
                    head = was.noteAt(was.head(place));
                }
                const std::size_t m = seam.after.measure;
                NoteEffects& effects = struck.try_emplace({t, s, m}, staff.measure(m))
                                           .first->second.voices.at(v)
                                           .beats[seam.after.beat]
                                           .notes[n]
                                           .effects;
                effects.tiedFromPrevious = false;
                if (head != nullptr) {
                    effects.dynamic = head->effects.dynamic;
                    effects.velocity = head->effects.velocity;
                    effects.harmonic = head->effects.harmonic;
                }
            }
        });
    }
    edit->revert(after);
    if (struck.empty()) {
        return edit;
    }
    const std::string name(edit->name());
    std::vector<std::unique_ptr<Command>> commands;
    commands.push_back(std::move(edit));
    for (auto& [place, content] : struck) {
        const auto& [t, s, m] = place;
        commands.push_back(std::make_unique<ReplaceMeasure>(t, s, m, std::move(content), name));
    }
    return std::make_unique<CommandGroup>(name, std::move(commands));
}

} // namespace ghostnote::core::detail
