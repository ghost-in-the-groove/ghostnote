// SPDX-License-Identifier: AGPL-3.0-or-later
// How loud and how long written notes play, for the window's reading of them:
// the note sheet, the velocity commands and the length edits (ADR-0303,
// ADR-0306). A tied chain plays as the note struck (ADR-0394).
#pragma once

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::app {

struct PlayedAs {
    int velocity = 0;
    int lengthTicks = 0; ///< in core::NoteTiming ticks
};

/// The note struck for the note at `ref`: the head of its tie chain as written,
/// in the measure whose music it sounds; `ref` itself when it names no note.
inline core::RollNoteRef findRollAttackRef(const core::Song& song, const core::RollNoteRef& ref) {
    if (ref.track >= song.trackCount() || ref.voice >= core::Measure::kMaxVoices) {
        return ref;
    }
    const core::Track& track = song.track(ref.track);
    if (ref.staff >= track.staffCount()) {
        return ref;
    }
    const core::Staff& staff = track.staff(ref.staff);
    if (ref.measure >= staff.measureCount()) {
        return ref;
    }
    core::RollNoteRef head = ref;
    head.measure = core::repeatSource(song, staff, ref.measure);
    if (core::noteAt(song, head) == nullptr) {
        return ref;
    }
    const core::TiePlace place =
        core::TieChains(song, staff, head.voice)
            .head({.measure = head.measure, .beat = head.beat, .note = head.note});
    head.measure = place.measure;
    head.beat = place.beat;
    head.note = place.note;
    return head;
}

/// How each of `refs` plays, in their order: as `played`, the notes of a
/// sequence with the `measures` it plays them in, has it the first time; as
/// written for a note it has not. `played` is walked once, however many notes
/// are asked.
template <std::ranges::input_range Notes>
std::vector<PlayedAs> playedAs(const core::Song& song, Notes&& played,
                               std::span<const audio::PlayedMeasure> measures,
                               std::span<const core::RollNoteRef> refs) {
    struct Asked {
        core::RollNoteRef head{};
        std::size_t index = 0;
        bool heard = false;
    };
    std::vector<PlayedAs> out(refs.size());
    std::vector<Asked> asked;
    asked.reserve(refs.size());
    for (std::size_t i = 0; i < refs.size(); ++i) {
        const core::RollNoteRef head = findRollAttackRef(song, refs[i]);
        asked.push_back({.head = head, .index = i});
        const core::Note* note = core::noteAt(song, head);
        out[i].velocity = note != nullptr
                              ? core::writtenNoteVelocity(
                                    core::dynamicVelocity(note->effects.dynamic), note->effects)
                              : core::dynamicVelocity(core::Dynamic::MF);
        if (note != nullptr && note->effects.timing.hasPlayedLength()) {
            out[i].lengthTicks = static_cast<int>(note->effects.timing.playedLength);
        }
    }
    std::ranges::sort(asked, {}, &Asked::head);

    if (!asked.empty()) {
        for (const audio::PlayedNote& pn : played) {
            if (pn.grace != 0) {
                continue;
            }
            const core::RollNoteRef key{.track = pn.track,
                                        .staff = pn.staff,
                                        .measure = pn.measure,
                                        .voice = pn.voice,
                                        .beat = pn.beat,
                                        .note = pn.note};
            for (auto it = std::ranges::lower_bound(asked, key, {}, &Asked::head);
                 it != asked.end() && it->head == key && !it->heard; ++it) {
                it->heard = true;
                PlayedAs& as = out[it->index];
                as.velocity = core::clampVelocity(pn.velocity);
                if (as.lengthTicks != 0 || pn.pass >= measures.size()) {
                    continue;
                }
                const audio::PlayedMeasure& measure = measures[pn.pass];
                const double seconds = measure.end - measure.start;
                if (seconds > 0.0 && measure.measure < song.measureCount()) {
                    const double ticks = song.measureHeader(measure.measure)
                                             .timeSignature.measureLength()
                                             .toDouble() *
                                         static_cast<double>(core::NoteTiming::kTicksPerWhole);
                    as.lengthTicks = std::clamp(
                        static_cast<int>(std::lround((pn.end - pn.start) * ticks / seconds)), 1,
                        core::NoteTiming::kMaxLength);
                }
            }
        }
    }

    // The written length of the chain, for a note not heard.
    for (const Asked& note : asked) {
        if (out[note.index].lengthTicks != 0) {
            continue;
        }
        core::Fraction length;
        if (core::noteAt(song, note.head) != nullptr) {
            length = core::TieChains(song, song.track(note.head.track).staff(note.head.staff),
                                     note.head.voice)
                         .lengthFrom({.measure = note.head.measure,
                                      .beat = note.head.beat,
                                      .note = note.head.note});
        }
        const double ticks =
            length.toDouble() * static_cast<double>(core::NoteTiming::kTicksPerWhole);
        out[note.index].lengthTicks =
            std::clamp(static_cast<int>(std::lround(ticks)), 1, core::NoteTiming::kMaxLength);
    }
    return out;
}

/// The same from `current`, the sequence of `song`; as written when null.
inline std::vector<PlayedAs> playedAs(const core::Song& song, const audio::Sequence* current,
                                      std::span<const core::RollNoteRef> refs) {
    std::span<const audio::PlayedNote> played;
    std::span<const audio::PlayedMeasure> measures;
    if (current != nullptr) {
        played = current->notes();
        measures = current->measures();
    }
    return playedAs(song, played, measures, refs);
}

} // namespace ghostnote::app
