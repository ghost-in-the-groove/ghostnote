// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/refusal.hpp>

#include "note_edits.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace ghostnote::core {

namespace {

const std::vector<Beat>& beatsAt(const Song& song, const Caret& at) {
    return song.track(at.track).staff(at.staff).measure(at.measure).voices.at(at.voice).beats;
}

bool isSameVoice(const Caret& a, const Caret& b) {
    return a.track == b.track && a.staff == b.staff && a.voice == b.voice;
}

bool isSameBeat(const Caret& a, const Caret& b) {
    return isSameVoice(a, b) && a.measure == b.measure && a.beat == b.beat;
}

/// The rests from the beat after `from` to `to`, both of one voice; none of
/// them, but nothing, when something else is between the two.
std::optional<std::vector<Caret>> restsBetween(const Song& song, const Caret& from,
                                               const Caret& to) {
    std::vector<Caret> rests;
    Caret at = from;
    at.string = 1;
    while (true) {
        ++at.beat;
        if (at.beat >= beatsAt(song, at).size()) {
            at.beat = 0;
            if (++at.measure > to.measure) {
                return std::nullopt;
            }
        }
        if (isSameBeat(at, to)) {
            return rests;
        }
        const std::vector<Beat>& beats = beatsAt(song, at);
        if (beats.empty() || !beats[at.beat].isRest()) {
            return std::nullopt;
        }
        rests.push_back(at);
    }
}

/// `beats` as lines go over them, or as joins do (EffectScope).
std::vector<Caret> inRuns(const Song& song, std::vector<Caret> beats, bool joins) {
    // The song's order goes from voice to voice within a measure.
    std::ranges::stable_sort(beats, {}, [](const Caret& at) {
        return std::tuple(at.track, at.staff, at.voice, at.measure, at.beat);
    });
    std::vector<Caret> places;
    bool inRun = false; // whether the beat before is of the same run
    for (std::size_t i = 0; i < beats.size(); ++i) {
        const std::optional<std::vector<Caret>> rests =
            i + 1 < beats.size() && isSameVoice(beats[i], beats[i + 1])
                ? restsBetween(song, beats[i], beats[i + 1])
                : std::nullopt;
        if (!joins || rests || !inRun) {
            places.push_back(beats[i]);
        }
        if (rests) {
            places.insert(places.end(), rests->begin(), rests->end());
        }
        inRun = rests.has_value();
    }
    return places;
}

} // namespace

bool caretReaches(const Staff& staff, int string, const Note& note) noexcept {
    if (staff.isFretted()) {
        return note.position && note.position->string == string;
    }
    return staff.clef() != Clef::Percussion || drumLane(note) == string;
}

std::vector<RollNoteRef> notesAtCaret(const Song& song, const Caret& caret) {
    const Caret at = clampCaret(song, caret);
    std::vector<RollNoteRef> found;
    if (onFreeSlot(song, at)) {
        return found;
    }
    const Staff& staff = song.track(at.track).staff(at.staff);
    const std::vector<Note>& notes = beatsAt(song, at)[at.beat].notes;
    for (std::size_t n = 0; n < notes.size(); ++n) {
        if (caretReaches(staff, at.string, notes[n])) {
            found.push_back({.track = at.track,
                             .staff = at.staff,
                             .measure = at.measure,
                             .voice = at.voice,
                             .beat = at.beat,
                             .note = n});
        }
    }
    return found;
}

const Note* noteAtCaret(const Song& song, const Caret& caret) {
    const Caret at = clampCaret(song, caret);
    if (onFreeSlot(song, at)) {
        return nullptr;
    }
    const Staff& staff = song.track(at.track).staff(at.staff);
    const std::vector<Note>& notes = beatsAt(song, at)[at.beat].notes;
    const auto found = std::ranges::find_if(
        notes, [&](const Note& note) { return caretReaches(staff, at.string, note); });
    return found == notes.end() ? nullptr : &*found;
}

std::vector<Caret> effectPlaces(const Song& song, const Caret& caret,
                                std::span<const RollNoteRef> chosen, EffectScope scope) {
    std::vector<Caret> places;
    places.reserve(chosen.size());
    bool any = false;
    for (const RollNoteRef& ref : chosen) {
        const Note* note = noteAt(song, ref);
        if (note == nullptr) {
            continue;
        }
        any = true;
        const Caret at = caretOn(song, ref);
        if (scope == EffectScope::Note &&
            !caretReaches(song.track(at.track).staff(at.staff), at.string, *note)) {
            continue;
        }
        // The notes come in order: those of one beat are beside each other.
        bool there = false;
        for (std::size_t i = places.size(); i-- > 0 && !there && isSameBeat(places[i], at);) {
            there = scope != EffectScope::Note || places[i].string == at.string;
        }
        if (!there) {
            places.push_back(at);
        }
    }
    if (!any) {
        return {clampCaret(song, caret)};
    }
    if (scope == EffectScope::Line || scope == EffectScope::Join) {
        return inRuns(song, std::move(places), scope == EffectScope::Join);
    }
    return places;
}

Entry editPlaces(const Song& song, std::span<const Caret> places, const PlaceEdit& make) {
    if (places.empty()) {
        return detail::refuse({}, Refusal::NothingAtCaret);
    }
    if (places.size() == 1) {
        return make(song, places.front());
    }
    Song working = song; // shares every measure until one is changed
    std::optional<Refusal> refused;
    std::string name;
    bool changed = false;
    for (const Caret& at : places) {
        const Entry entry = make(working, at);
        if (entry.refused) {
            refused = refused ? refused : entry.refused;
        } else if (entry.command) {
            if (!changed) {
                name = std::string(entry.command->name());
                changed = true;
            }
            entry.command->apply(working);
        }
    }
    Entry whole = detail::unchanged(places.front());
    if (changed) {
        whole.command = replaceMeasures(song, working, name);
    } else {
        whole.refused = refused;
    }
    return whole;
}

Entry rampPalmMute(const Song& song, std::span<const Caret> places, PalmMute from, PalmMute to) {
    const auto beatOf = [](const Caret& at) {
        return std::pair(at.measure, at.beat);
    };
    std::vector<std::pair<std::size_t, std::size_t>> beats;
    beats.reserve(places.size());
    for (const Caret& at : places) {
        beats.push_back(beatOf(at));
    }
    std::ranges::sort(beats);
    beats.erase(std::ranges::unique(beats).begin(), beats.end());
    const auto steps = std::max<std::ptrdiff_t>(std::ssize(beats) - 1, 1);
    return editPlaces(song, places, [&](const Song& working, const Caret& at) {
        const auto step = std::ranges::lower_bound(beats, beatOf(at)) - beats.begin();
        const auto percent =
            from.percent + std::lround(static_cast<double>(to.percent - from.percent) *
                                       static_cast<double>(step) / static_cast<double>(steps));
        return setPalmMute(working, at, PalmMute::of(static_cast<int>(percent)));
    });
}

PlaceToggle togglePlaces(const Song& song, std::span<const Caret> places, const PlaceTest& has,
                         const PlaceEdit& put, const PlaceEdit& take) {
    PlaceToggle toggled{.entry = editPlaces(song, places, [&](const Song& at, const Caret& place) {
                            return has(at, place) ? detail::unchanged(place) : put(at, place);
                        })};
    if (toggled.entry.command || !take ||
        std::ranges::none_of(places, [&](const Caret& place) { return has(song, place); })) {
        return toggled;
    }
    return {.entry = editPlaces(song, places,
                                [&](const Song& at, const Caret& place) {
                                    return has(at, place) ? take(at, place)
                                                          : detail::unchanged(place);
                                }),
            .on = false};
}

} // namespace ghostnote::core
