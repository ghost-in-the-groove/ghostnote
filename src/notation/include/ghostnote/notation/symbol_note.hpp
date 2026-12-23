// SPDX-License-Identifier: AGPL-3.0-or-later
// The note a guitar's symbol is written for (ADR-0476): which symbols the
// notes at a caret carry, which note one drawn near a caret is of, and taking
// one off.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/symbol.hpp>
#include <ghostnote/notation/symbol_colours.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <vector>

namespace ghostnote::core {
class Song;
}

namespace ghostnote::notation {

/// The roles the symbols of a guitar are drawn with (symbolKind()): those
/// symbolAt() looks for to open the menu of one.
inline constexpr std::array kGuitarRoles{
    Role::Vibrato,      Role::Bend,     Role::Whammy,   Role::Slur,     Role::Slide,
    Role::Tie,          Role::Ornament, Role::PalmMute, Role::LetRing,  Role::Harmonic,
    Role::Articulation, Role::Stroke,   Role::Arpeggio, Role::Technique};
static_assert(std::ranges::all_of(kGuitarRoles,
                                  [](Role role) { return symbolKind(role).has_value(); }));

/// Whether a note with these effects, its beat's among them, is written with a
/// symbol of `kind`.
[[nodiscard]] bool carries(const core::NoteEffects& note, const core::BeatEffects& beat,
                           SymbolKind kind) noexcept;

/// The symbols of the notes `caret` is on (as for core::toggleEffect), in the
/// order of kSymbolKinds; none on a rest without marks or the free slot.
[[nodiscard]] std::vector<SymbolKind> symbolsAt(const core::Song& song, const core::Caret& caret);

/// The caret under `point`, where `symbol` is drawn: caretAt() on the staff and
/// in the measures of the symbol, however far over them it stands. Where the
/// symbol starts before its note ("w/bar", a mordent), the caret of that note.
[[nodiscard]] std::optional<core::Caret> caretUnder(const DisplayList& list, const core::Song& song,
                                                    const Symbol& symbol, Point point,
                                                    const core::Caret& current,
                                                    const EngravingFont& font);

/// Where the note is that a symbol of `kind` drawn at `caret` was written for:
/// the caret itself when its note carries one, else another string of its
/// beat, another voice there, the next beat (an arc starts before the note it
/// is written on) or the ones before it (a line runs on after its note). None
/// when no note near it carries one.
[[nodiscard]] std::optional<core::Caret> symbolNote(const core::Song& song,
                                                    const core::Caret& caret, SymbolKind kind);

/// The effect of a symbol that is written once for a passage: palm mute and
/// let ring (core::effectRun()); none for the others.
[[nodiscard]] constexpr std::optional<core::NoteEffect> passageEffect(SymbolKind kind) noexcept {
    switch (kind) {
    case SymbolKind::PalmMute:
        return core::NoteEffect::PalmMute;
    case SymbolKind::LetRing:
        return core::NoteEffect::LetRing;
    default:
        return std::nullopt;
    }
}

/// Takes the symbol of `kind` off the notes `caret` is on, or off its whole
/// passage (passageEffect()), as one undo step; every form of it goes, but a
/// slur stays when a hammer-on or pull-off is what goes. Nothing changes when
/// they carry none.
[[nodiscard]] core::Entry removeSymbol(const core::Song& song, const core::Caret& caret,
                                       SymbolKind kind);

} // namespace ghostnote::notation
