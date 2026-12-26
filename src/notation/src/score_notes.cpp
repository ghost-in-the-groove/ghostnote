// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/notation/score_notes.hpp>

#include "layout_common.hpp"

#include <algorithm>

namespace ghostnote::notation {

double detail::noteDepth(const core::Note& note, const core::Beat& beat, core::Clef clef,
                         int offset) {
    if (clef == core::Clef::Percussion) {
        return core::drumSound(core::drumId(note)).step / 2.0;
    }
    // The diatonic interval used for a transposing instrument, with the
    // octave line applied before converting pitch to staff steps.
    const int steps = core::writtenInterval(offset).steps;
    const int octave = note.pitch.octave() - core::ottavaOctaves(beat.effects.ottava);
    return (detail::topLineIndex(clef) - 7 * octave - static_cast<int>(note.pitch.step()) - steps) /
           2.0;
}

namespace {
// Appends the notes of the measure in `box`.
void collect(const DisplayList& page, const core::Song& song, const MeasureBox& box,
             std::vector<ScoreNote>& result) {
    const auto first = std::ranges::lower_bound(page.columns, box.index, {}, &ColumnBox::measure);
    for (const auto& row : page.staves) {
        if (row.y < box.y - 1e-9 || row.y > box.y + box.height + 1e-9 ||
            row.track >= song.trackCount()) {
            continue;
        }
        const auto& track = song.track(row.track);
        if (row.staff >= track.staffCount()) {
            continue;
        }
        const auto& staff = track.staff(row.staff);
        const auto& measure = staff.measure(box.index);
        const double space = row.lines > 1 ? row.height / static_cast<double>(row.lines - 1) : 1.0;
        const bool tab = row.view == StaffView::Tablature;
        for (std::size_t v = 0; v < measure.voices.size(); ++v) {
            auto column = first;
            core::Fraction start;
            const auto& beats = measure.voices[v].beats;
            for (std::size_t b = 0; b < beats.size(); ++b) {
                const auto& beat = beats[b];
                while (column != page.columns.end() && column->measure == box.index &&
                       column->start < start) {
                    ++column;
                }
                if (column == page.columns.end() || column->measure != box.index) {
                    break;
                }
                if (column->start == start) {
                    for (std::size_t n = 0; n < beat.notes.size(); ++n) {
                        const auto& note = beat.notes[n];
                        if (tab && !note.position) {
                            continue;
                        }
                        const double y =
                            tab ? static_cast<double>(note.position->string) - 1.0
                                : detail::noteDepth(note, beat, staff.clefAt(box.index),
                                                    track.instrument().writtenOffset);
                        result.push_back({.ref = {row.track, row.staff, box.index, v, b, n},
                                          .centre = {column->x + 0.6, row.y + y * space},
                                          .space = space,
                                          .key = note.pitch.midiNumber(),
                                          .offset = start,
                                          .length = beat.duration.length(),
                                          .tablature = tab});
                    }
                }
                start += beat.duration.length();
            }
        }
    }
}
} // namespace

std::vector<ScoreNote> scoreNotes(const DisplayList& page, const core::Song& song) {
    std::vector<ScoreNote> result;
    for (const auto& box : page.measures) {
        if (box.index < song.measureCount()) {
            collect(page, song, box, result);
        }
    }
    return result;
}

std::vector<ScoreNote> scoreNotes(const DisplayList& page, const core::Song& song,
                                  std::size_t measure) {
    std::vector<ScoreNote> result;
    const auto box = std::ranges::find(page.measures, measure, &MeasureBox::index);
    if (box != page.measures.end() && measure < song.measureCount()) {
        collect(page, song, *box, result);
    }
    return result;
}

std::optional<int> writtenStep(const core::Song& song, const core::RollNoteRef& ref) {
    const core::Note* note = core::noteAt(song, ref);
    if (note == nullptr) {
        return std::nullopt;
    }
    const core::Track& track = song.track(ref.track);
    const core::Staff& staff = track.staff(ref.staff);
    const core::Clef clef = staff.clefAt(ref.measure);
    if (staff.clef() == core::Clef::Percussion) {
        return std::nullopt;
    }
    const core::Beat& beat = staff.measure(ref.measure).voices[ref.voice].beats[ref.beat];
    const double depth = detail::noteDepth(*note, beat, clef, track.instrument().writtenOffset);
    return detail::topLineIndex(clef) - static_cast<int>(std::lround(2 * depth));
}

bool soundsAt(const ScoreNote& note, double offset) noexcept {
    // A cursor put right on a beat may come a rounding short of it.
    constexpr double kSlack = 1e-6;
    const double start = note.offset.toDouble();
    return offset >= start - kSlack && offset < start + note.length.toDouble() - kSlack;
}
} // namespace ghostnote::notation
