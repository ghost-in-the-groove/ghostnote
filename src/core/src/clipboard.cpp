// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/well_formed.hpp>

#include "fret_placement.hpp"
#include "lost_ties.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>

namespace ghostnote::core {

namespace {

/// Whether a note of `measure` has a string and a fret.
bool hasFrets(const Measure& measure) {
    const auto fretted = [](const std::vector<Note>& notes) {
        return std::ranges::any_of(notes,
                                   [](const Note& note) { return note.position.has_value(); });
    };
    return std::ranges::any_of(measure.voices, [&](const Voice& voice) {
        return std::ranges::any_of(voice.beats, [&](const Beat& beat) {
            return fretted(beat.notes) || std::ranges::any_of(beat.graces, [&](const Grace& grace) {
                       return fretted(grace.notes);
                   });
        });
    });
}

/// Whether a voice of the copied staff starts with a note tied to one before,
/// after its measure repeats when it starts with them.
bool startsTied(const ClipStaff& staff) {
    const auto first = std::ranges::find(staff.measures, MeasureRepeat::None,
                                         [](const auto& measure) { return measure.get().repeat; });
    return first != staff.measures.end() &&
           std::ranges::any_of(first->get().voices, [](const Voice& voice) {
               return !voice.beats.empty() &&
                      std::ranges::any_of(voice.beats.front().notes, [](const Note& note) {
                          return note.effects.tiedFromPrevious;
                      });
           });
}

} // namespace

MeasureClip copyMeasures(const Song& song, std::size_t first, std::size_t count, std::size_t track,
                         std::size_t trackCount) {
    if (count == 0 || first >= song.measureCount() || count > song.measureCount() - first) {
        throw std::out_of_range("Copy: no such measures");
    }
    if (track >= song.trackCount()) {
        throw std::out_of_range("Copy: no such track");
    }
    const std::size_t tracks = trackCount == 0 ? song.trackCount() - track : trackCount;
    if (tracks > song.trackCount() - track) {
        throw std::out_of_range("Copy: no such track");
    }
    MeasureClip clip;
    for (std::size_t m = first; m < first + count; ++m) {
        clip.headers.push_back(song.measureHeader(m));
    }
    for (std::size_t t = track; t < track + tracks; ++t) {
        const Track& from = song.track(t);
        ClipTrack part{.kind = from.instrument().kind};
        for (std::size_t s = 0; s < from.staffCount(); ++s) {
            const Staff& staff = from.staff(s);
            ClipStaff copied{.capo = staff.capo()};
            if (const Tuning* tuning = staff.tuningAt(first)) {
                copied.tuning = *tuning;
            }
            copied.measures.reserve(count);
            for (std::size_t m = first; m < first + count; ++m) {
                copied.measures.push_back(staff.sharedMeasure(m)); // a reference count
            }
            part.staves.push_back(std::move(copied));
        }
        clip.tracks.push_back(std::move(part));
    }
    return clip;
}

std::unique_ptr<Command> makePaste(const Song& song, const MeasureClip& clip, std::size_t at,
                                   std::size_t track, PasteMode mode,
                                   std::span<const std::size_t> inView) {
    if (clip.isEmpty()) {
        throw std::out_of_range("Paste: nothing to paste");
    }
    if (at > song.measureCount()) {
        throw std::out_of_range("Paste: past the end of the song");
    }
    if (track >= song.trackCount() || clip.tracks.size() > song.trackCount() - track) {
        throw std::out_of_range("Paste: not a track for every copied track");
    }
    const std::size_t count = clip.measureCount();
    const std::size_t kept = song.measureCount() - at; // those the paste may write over
    const std::size_t added = mode == PasteMode::Insert ? count : count - std::min(count, kept);
    if (!hasRoomForMeasures(song, added)) {
        throw std::length_error("Paste: the song cannot hold that many measures");
    }
    std::vector<std::unique_ptr<Command>> commands;
    std::vector<std::unique_ptr<Command>> placed; // after them, the notes that find strings again
    std::vector<detail::Seam> parted;             // where those may lose the note they are tied to
    if (mode == PasteMode::Insert) {
        commands.push_back(std::make_unique<InsertMeasures>(at, count));
        // Music copied with repeats keeps its own; other music goes into the
        // endings it lands in.
        const bool repeats = std::ranges::any_of(clip.headers, [](const MeasureHeader& header) {
            return header.repeatStart || header.repeatEnd() || header.alternateEndings != 0;
        });
        for (std::size_t i = 0; i < count; ++i) {
            MeasureHeader header = clip.headers[i];
            if (!repeats) {
                header.alternateEndings = song.endingsAt(at);
            }
            commands.push_back(std::make_unique<SetMeasureHeader>(at + i, std::move(header)));
        }
    } else if (at + count > song.measureCount()) {
        commands.push_back(std::make_unique<InsertMeasures>(song.measureCount(),
                                                            at + count - song.measureCount()));
    }

    const auto writes = [&](std::size_t i) {
        return mode == PasteMode::Insert || inView.empty() ||
               std::ranges::contains(inView, track + i);
    };
    bool written = false;
    for (std::size_t i = 0; i < clip.tracks.size(); ++i) {
        if (!writes(i)) {
            continue;
        }
        written = true;
        const ClipTrack& part = clip.tracks[i];
        const Track& target = song.track(track + i);
        const bool drums = target.instrument().kind == InstrumentKind::Percussion;
        if (drums != (part.kind == InstrumentKind::Percussion)) {
            throw std::invalid_argument("Paste: drums go to drum tracks only");
        }
        for (std::size_t s = 0; s < std::min(part.staves.size(), target.staffCount()); ++s) {
            const ClipStaff& from = part.staves[s];
            const Staff& to = target.staff(s);
            // The tunings in force (ADR-0201): the copied music's, as its
            // measures change it, and the target's where it lands, whose
            // changes stay on their measures.
            const Tuning* source = from.tuning ? &*from.tuning : nullptr;
            const Tuning* landing = nullptr;
            if (to.tuning()) {
                landing = mode == PasteMode::Insert
                              ? (at == 0 ? &*to.tuning() : to.tuningAt(at - 1))
                          : at < song.measureCount() ? to.tuningAt(at)
                          : song.measureCount() == 0 ? &*to.tuning()
                                                     : to.tuningAt(song.measureCount() - 1);
            }
            detail::FollowedByVoice followed{};
            detail::KeysHeldByVoice held{};
            for (std::size_t m = 0; m < count; ++m) {
                const SharedValue<Measure>& copied = from.measures[m];
                const bool over = mode == PasteMode::Replace && at + m < song.measureCount();
                const SharedOptional<Tuning> change = over && landing != nullptr
                                                          ? to.measure(at + m).tuning
                                                          : SharedOptional<Tuning>{};
                if (m > 0 && copied.get().tuning && source != nullptr) {
                    source = &*copied.get().tuning;
                }
                if (m > 0 && change) {
                    landing = &*change;
                }
                if (m > 0 && (copied.get().tuning || change)) {
                    // A note held over it may find another string there.
                    parted.push_back(detail::seamAt(at + m, track + i, s));
                }
                // A clef change keeps the octave of the staff it lands on
                // (ADR-0087).
                std::optional<Clef> clef = copied.get().clef;
                if (clef) {
                    clef = writtenClef(to.clef(), *clef);
                }
                // Frets mean nothing without a tuning, and something else on
                // another tuning or capo: there the notes find strings again.
                const bool place =
                    landing != nullptr &&
                    (source == nullptr || *landing != *source || to.capo() != from.capo);
                if (!place && (landing != nullptr || !hasFrets(copied.get())) &&
                    copied.get().tuning == change && copied.get().clef == clef) {
                    // Its frets stay as they are: the measure is shared, not copied.
                    commands.push_back(
                        std::make_unique<ReplaceMeasure>(track + i, s, at + m, copied));
                    continue;
                }
                Measure content = copied.get();
                content.tuning = change;
                content.clef = clef;
                if (landing == nullptr) {
                    for (Voice& voice : content.voices) {
                        for (Beat& beat : voice.beats) {
                            for (Note& note : beat.notes) {
                                note.position.reset();
                            }
                            for (Grace& grace : beat.graces) {
                                for (Note& note : grace.notes) {
                                    note.position.reset();
                                }
                            }
                        }
                    }
                } else if (place) {
                    commands.push_back(
                        std::make_unique<ReplaceMeasure>(track + i, s, at + m, copied));
                    detail::addTiedBeats(parted, content, at + m, track + i, s);
                    if (source == nullptr) { // from a staff without strings
                        const std::vector<Pitch> lost =
                            detail::giveStrings(content, *landing, to.capo(), held);
                        if (!lost.empty()) {
                            throw UnplayableNote(
                                NoteMisfit{.measure = at + m, .pitch = lost.front()});
                        }
                    }
                    detail::placeOnStrings(content, *landing, to.capo(), followed, at + m);
                    placed.push_back(
                        std::make_unique<ReplaceMeasure>(track + i, s, at + m, std::move(content)));
                    continue;
                }
                commands.push_back(
                    std::make_unique<ReplaceMeasure>(track + i, s, at + m, std::move(content)));
            }
        }
    }
    if (!written) {
        return nullptr;
    }
    const std::string name(edit_names::kPaste);
    if (!placed.empty()) {
        // The ties are whole on the strings copied: a note that loses its own
        // is struck as the one it was held from there.
        auto paste = std::make_unique<CommandGroup>(name, std::move(commands));
        Song pasted = song; // its measures are shared with `song`
        paste->apply(pasted);
        auto strings = detail::strikeLostTies(
            pasted, std::make_unique<CommandGroup>(name, std::move(placed)), std::move(parted));
        paste->revert(pasted);
        commands.clear();
        commands.push_back(std::move(paste));
        commands.push_back(std::move(strings));
    }
    // What the first notes pasted were tied to stays behind, and so does what
    // the notes after them were.
    std::vector<detail::Seam> seams;
    for (std::size_t i = 0; i < clip.tracks.size(); ++i) {
        if (writes(i) && std::ranges::any_of(clip.tracks[i].staves, startsTied)) {
            seams.push_back({.after = {.measure = at}, .track = track + i});
        }
    }
    seams.push_back(
        {.after = {.measure = at + count},
         .before = detail::Seam::Place{.measure = mode == PasteMode::Insert ? at : at + count}});
    return detail::strikeLostTies(song, std::make_unique<CommandGroup>(name, std::move(commands)),
                                  std::move(seams));
}

} // namespace ghostnote::core
