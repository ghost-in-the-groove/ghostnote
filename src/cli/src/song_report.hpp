// SPDX-License-Identifier: AGPL-3.0-or-later
// How subcommands describe a song: JSON values and a short text summary.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/steps/replies.hpp>

#include "json_writer.hpp"

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::cli {
using steps::handMovesText;
using steps::issueText;
using steps::writeHandMoves;
using steps::writeIssues;

/// `[{"name":"Lead","mix":{...},"tuning":"E2 A2 D3 G3 B3 E4","capo":0,"staves":1,
/// "beats":8,"notes":16}, ...]`: the tuning and capo of the first staff (tuning
/// null without strings).
void writeTracks(JsonWriter& json, const core::Song& song);

/// `[{"time":"4/4","key":"C major"}, ...]`, one entry per measure, with
/// `"signs":["segno","to-coda"]`, `"jump":"dal-segno"`, `"jumpThen":"al-coda"`
/// and `"tripletFeel":"eighth"` where the measure has them, by their names in
/// the model (core::EnumNames).
void writeMeasures(JsonWriter& json, const core::Song& song);

/// `[{"name":"Solo","first":12,"last":15}, ...]`: the song's named loops
/// (ADR-0197), measures counted from 0.
void writeLoops(JsonWriter& json, const core::Song& song);

/// Title, tracks, length and validation issues, a few lines of text.
void printSongText(const core::Song& song);

} // namespace ghostnote::cli
