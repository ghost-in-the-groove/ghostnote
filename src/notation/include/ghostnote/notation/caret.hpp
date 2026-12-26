// SPDX-License-Identifier: AGPL-3.0-or-later
// Where keyboard entry's caret (ADR-0021) shows on a laid-out score, and the
// caret a click on the score picks.
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::notation {

/// Where `caret` shows on `list`, laid out from `song`: on its string, centred
/// over the fret number, on a tablature staff; on its lane, where the drum map
/// places the lane's kit piece, on a percussion staff (ADR-0035); across the
/// staff on other standard notation. When the list shows both views of the
/// staff, the caret goes on the tablature. A beat sits at its column; the free
/// slot after the last beat sits where its time falls between the columns
/// around it, and in a measure without notes near the start. Empty when the
/// list does not show the caret's measure on its staff, or the song has no such
/// track, staff or measure.
[[nodiscard]] std::optional<Rect> caretBox(const DisplayList& list, const core::Song& song,
                                           const core::Caret& caret, const EngravingFont& font);

/// The beat `caret` is on, across the staff it is on: a band as wide as the
/// caret's box and at the same place across, from above the first line to
/// below the last of every view of the caret's staff in its system, the
/// notation and the tablature when the list shows both. It says where in the
/// measure typing goes, as caretBox() says on which string. Empty when
/// caretBox() is.
[[nodiscard]] std::optional<Rect> caretColumn(const DisplayList& list, const core::Song& song,
                                              const core::Caret& caret, const EngravingFont& font);

/// The staff `caret` shows on, as caretBox() picks it: in the system of its
/// measure, the tablature when the list shows both views. Empty when the list
/// does not show the caret's measure on its staff.
[[nodiscard]] std::optional<StaffBox> caretStaff(const DisplayList& list, const core::Caret& caret);

/// The caret a click at `point` on `list` picks: in the measure under the point,
/// the staff nearest to it, on tablature the nearest string, on a percussion
/// staff the nearest lane (of lanes in the same place, the current one when the
/// caret is on it, otherwise the first), and the beat (or free slot) whose caret
/// box is nearest. The voice comes from `current`, and on other standard
/// notation the string too. With `onNotation`, the room over a tablature that
/// has its notation in the system is the notation's, down to its first line: low
/// notes are written there (ADR-0503). Empty when no measure is under the point.
[[nodiscard]] std::optional<core::Caret> caretAt(const DisplayList& list, const core::Song& song,
                                                 Point point, const core::Caret& current,
                                                 const EngravingFont& font,
                                                 bool onNotation = false);

/// Where a click puts a note on standard notation (ADR-0200).
struct NotePlace {
    core::Caret caret;   ///< as caretAt() picks it
    int written = 0;     ///< the note written there, steps from C0 (C4 is 28)
    Point head;          ///< the centre of the notehead it would show, for a preview
    double top = 0.0;    ///< the y of the staff's top line, for the ledger lines
    double bottom = 0.0; ///< the y of its bottom line
    double space = 1.0;  ///< its line space, for the notehead's size
    friend bool operator==(const NotePlace&, const NotePlace&) = default;
};

/// The note a click at `point` on `list` puts on a standard staff (not a
/// percussion staff): the caret caretAt() picks, and the step of the staff
/// under the point, half a staff space a step, read in the clef in force at
/// the measure. The head is at the caret's beat, on that step, and the staff's
/// lines say where ledger lines go between it and the staff. Empty when the
/// point picks no caret, or the staff nearest to it is a tablature or a
/// percussion staff. `onNotation` is as for caretAt().
[[nodiscard]] std::optional<NotePlace> notePlaceAt(const DisplayList& list, const core::Song& song,
                                                   Point point, const core::Caret& current,
                                                   const EngravingFont& font,
                                                   bool onNotation = false);

/// The place of the note `written` steps from C0 at the beat of `caret`, on the
/// standard staff `list` shows of its staff: where a caret on notation marks
/// the note it writes (ADR-0491). Empty when the list shows none, or a
/// percussion staff.
[[nodiscard]] std::optional<NotePlace> writtenPlace(const DisplayList& list, const core::Song& song,
                                                    const core::Caret& caret, int written,
                                                    const EngravingFont& font);

/// Where a short voice's gap shows (ADR-0021): from the free slot after its
/// last beat, as caretColumn() places it, to the end of its measure, across
/// every view of its staff in the system. An editor marks it over the page;
/// it is never drawn into it.
struct GapMark {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    Rect box;
    bool polyphonic = false; ///< more than one voice used in this measure
    double barY = 0.0;       ///< centre of the voice bar in page coordinates
    double barHeight = 0.0;  ///< maximum height including the badge, zero if no bar fits
    friend bool operator==(const GapMark&, const GapMark&) = default;
};

/// The gaps of the short voices among `issues` (core::IssueKind::
/// VoiceIncomplete, as core::voiceLengthIssues() finds them) whose measure
/// `list` shows on their staff, in the order of `issues`. A long voice has no
/// gap, nor has an issue the song has no voice for.
[[nodiscard]] std::vector<GapMark> gapMarks(const DisplayList& list, const core::Song& song,
                                            std::span<const core::Issue> issues,
                                            const EngravingFont& font);

} // namespace ghostnote::notation
