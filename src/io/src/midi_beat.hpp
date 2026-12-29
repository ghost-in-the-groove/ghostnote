// SPDX-License-Identifier: AGPL-3.0-or-later
// The beat of a played MIDI file whose ticks do not follow it (ADR-0517).
// Internal to ghostnote_io.
#pragma once

#include "smf.hpp"
#include "warnings.hpp"

namespace ghostnote::io::detail {

/// Lays a performance on the beat it was played on. A recording made without a
/// click, or written in seconds, has a tempo that says nothing of its notes: on
/// the file's own beat they drift across the grid and are written as a shower of
/// short rests, dots and tuplets. When the attacks do not follow the file's beat
/// but do follow another, steady one, every event moves so that this beat is the
/// file's quarter note and the measures start on it, the tempo says how fast it
/// is, and a warning tells it. Any other file is left as it is: one written on a
/// grid, one that has tempo or meter changes or a compound meter, and one with too
/// few notes to tell.
void followPlayedBeat(MidiFile& file, Warnings& warnings);

} // namespace ghostnote::io::detail
