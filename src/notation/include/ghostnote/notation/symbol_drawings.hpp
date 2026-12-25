// SPDX-License-Identifier: AGPL-3.0-or-later
// How the symbols of a guitar's score are drawn, as the reader chooses
// (ADR-0476).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ghostnote::notation {

/// Vibrato: the string itself waves, or a wave over the tablature. A wave on the
/// string goes over it where the note leaves no room for it.
enum class VibratoDrawing : std::uint8_t { String, Above };
/// Bends: an arrow the higher the farther the string is bent, or arrows that all
/// end level.
enum class BendDrawing : std::uint8_t { Height, Level };
/// Hammer-ons and pull-offs: "h" or "p" between the numbers and an arc, or the
/// arc alone.
enum class LegatoDrawing : std::uint8_t { Letter, Arc };
/// Slides into and out of a note: straight, or curved to tell them from those
/// that join two notes.
enum class SlideDrawing : std::uint8_t { Straight, Curved };
/// Tied notes: their number, small, and the tie, or the tie alone.
enum class TieDrawing : std::uint8_t { Number, Arc };
/// Mordents and turns alone on tablature: with the frets they go to over the
/// sign, or the sign alone.
enum class OrnamentDrawing : std::uint8_t { Fret, Sign };
/// Palm mutes: "P.M." once and a bar over the muted notes, a dashed line, or a
/// sleeve round their numbers.
enum class PalmMuteDrawing : std::uint8_t { Bar, Dashes, Sleeve };
/// Let ring: its words and a line that opens at the end, or an open arc from
/// each note.
enum class LetRingDrawing : std::uint8_t { Line, Arcs };
/// Pick strokes: the signs of a bow, or arrows.
enum class StrokeDrawing : std::uint8_t { Signs, Arrows };

/// One drawing for each symbol that has several. The values it starts with are
/// those of a reader who chose nothing.
struct SymbolDrawings {
    VibratoDrawing vibrato = VibratoDrawing::String;
    BendDrawing bend = BendDrawing::Height;
    LegatoDrawing legato = LegatoDrawing::Letter;
    SlideDrawing slide = SlideDrawing::Straight;
    TieDrawing tie = TieDrawing::Number;
    OrnamentDrawing ornament = OrnamentDrawing::Fret;
    PalmMuteDrawing palmMute = PalmMuteDrawing::Bar;
    LetRingDrawing letRing = LetRingDrawing::Line;
    StrokeDrawing stroke = StrokeDrawing::Signs;
    /// Whether the strokes a track's playing style decides are drawn, faint
    /// (ADR-0495). Not one of the symbols below: a look at what sounds, which
    /// no export takes.
    bool playedStrokes = false;

    /// Chooses the drawing called `drawing` for the symbol called `symbol`
    /// ("vibrato", "above"); false, changing nothing, for an unknown name.
    [[nodiscard]] bool choose(std::string_view symbol, std::string_view drawing) noexcept;
    /// The name of the drawing of `symbol`; empty for an unknown symbol.
    [[nodiscard]] std::string_view chosen(std::string_view symbol) const noexcept;

    /// "vibrato=above,bend=level": the choices that are not the first of their
    /// symbol, in the order of kSymbolChoices; empty when all are.
    [[nodiscard]] std::string toString() const;
    /// Reads toString()'s text, the symbols it leaves out drawn as at first;
    /// nullopt for an unknown name.
    [[nodiscard]] static std::optional<SymbolDrawings> parse(std::string_view text);

    friend constexpr bool operator==(const SymbolDrawings&,
                                     const SymbolDrawings&) noexcept = default;
};

/// A symbol with several drawings and their names, the first the one a reader
/// who chose nothing sees.
struct SymbolChoice {
    std::string_view symbol;
    std::array<std::string_view, 3> names; ///< an empty name ends a shorter list

    [[nodiscard]] constexpr std::span<const std::string_view> drawings() const noexcept {
        std::size_t count = 0;
        while (count < names.size() && !names[count].empty()) {
            ++count;
        }
        return std::span(names).first(count);
    }
};

inline constexpr std::array<SymbolChoice, 9> kSymbolChoices{
    {{.symbol = "vibrato", .names = {"string", "above"}},
     {.symbol = "bend", .names = {"height", "level"}},
     {.symbol = "legato", .names = {"letter", "arc"}},
     {.symbol = "slide", .names = {"straight", "curved"}},
     {.symbol = "tie", .names = {"number", "arc"}},
     {.symbol = "ornament", .names = {"fret", "sign"}},
     {.symbol = "palm-mute", .names = {"bar", "dashes", "sleeve"}},
     {.symbol = "let-ring", .names = {"line", "arcs"}},
     {.symbol = "stroke", .names = {"signs", "arrows"}}}};

} // namespace ghostnote::notation
