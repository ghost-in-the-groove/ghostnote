// SPDX-License-Identifier: AGPL-3.0-or-later
// The colours of a guitar's symbols, as the reader chooses (ADR-0476). They
// only repaint: layout does not know them.
#pragma once

#include <ghostnote/notation/display_list.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

namespace ghostnote::notation {

/// The symbols that take a colour of their own, each what a player reads as one
/// thing, whatever roles draw it.
enum class SymbolKind : std::uint8_t {
    Vibrato,
    Bend,
    Whammy,
    Legato, ///< hammer-ons, pull-offs and slurs
    Slide,
    Tie,
    Ornament, ///< trills, mordents and turns
    PalmMute,
    LetRing,
    Harmonic,
    Articulation, ///< accents, staccato, tenuto and breath marks
    Stroke        ///< pick strokes, strums, tremolo picking, tapping and slapping, wah
};
inline constexpr std::size_t kSymbolKindCount = static_cast<std::size_t>(SymbolKind::Stroke) + 1;

/// Their names, those of SymbolDrawings for the symbols with several drawings.
inline constexpr std::array<std::string_view, kSymbolKindCount> kSymbolKindNames{
    "vibrato",  "bend",      "whammy",   "legato",   "slide",        "tie",
    "ornament", "palm-mute", "let-ring", "harmonic", "articulation", "stroke"};

inline constexpr std::array<SymbolKind, kSymbolKindCount> kSymbolKinds = [] {
    std::array<SymbolKind, kSymbolKindCount> kinds{};
    for (std::size_t i = 0; i < kSymbolKindCount; ++i) {
        kinds[i] = static_cast<SymbolKind>(i);
    }
    return kinds;
}();
[[nodiscard]] constexpr std::string_view symbolName(SymbolKind kind) noexcept {
    return kSymbolKindNames[static_cast<std::size_t>(kind)];
}

/// The symbol an item of `role` is part of; none for the notes and what any
/// music has.
[[nodiscard]] constexpr std::optional<SymbolKind> symbolKind(Role role) noexcept {
    switch (role) {
    case Role::Vibrato:
        return SymbolKind::Vibrato;
    case Role::Bend:
        return SymbolKind::Bend;
    case Role::Whammy:
        return SymbolKind::Whammy;
    case Role::Slur:
        return SymbolKind::Legato;
    case Role::Slide:
        return SymbolKind::Slide;
    case Role::Tie:
        return SymbolKind::Tie;
    case Role::Ornament:
        return SymbolKind::Ornament;
    case Role::PalmMute:
        return SymbolKind::PalmMute;
    case Role::LetRing:
        return SymbolKind::LetRing;
    case Role::Harmonic:
        return SymbolKind::Harmonic;
    case Role::Articulation:
        return SymbolKind::Articulation;
    case Role::Stroke:
    case Role::Arpeggio:
    case Role::Technique:
        return SymbolKind::Stroke;
    default:
        return std::nullopt;
    }
}

/// A colour of the ready palettes, darker on light paper and lighter on dark;
/// `Notes` is the ink of the notes and `Own` one the reader mixed.
enum class SymbolTone : std::uint8_t { Notes, Grey, Blue, Green, Amber, Red, Pink, Own };
inline constexpr std::array<std::string_view, 7> kSymbolToneNames{"notes", "grey", "blue", "green",
                                                                  "amber", "red",  "pink"};

struct SymbolColour {
    SymbolTone tone = SymbolTone::Notes;
    std::uint32_t rgb = 0; ///< 0xRRGGBB, of an `Own` colour; 0 otherwise

    /// The ink on paper of colour `paper` (0xRRGGBB): a colour of the reader's
    /// own is made darker or lighter until it can be read there. None for the
    /// ink of the notes.
    [[nodiscard]] std::optional<std::uint32_t> on(std::uint32_t paper) const noexcept;
    /// "notes", "blue" or "#1d5a96".
    [[nodiscard]] std::string toString() const;
    [[nodiscard]] static std::optional<SymbolColour> parse(std::string_view text);

    friend constexpr bool operator==(const SymbolColour&, const SymbolColour&) noexcept = default;
};

/// How far apart two colours are to the eye, from 1 to 21 (WCAG 2).
[[nodiscard]] double contrast(std::uint32_t a, std::uint32_t b) noexcept;

/// The colour of each symbol; those of the notes to start with.
struct SymbolColours {
    std::array<SymbolColour, kSymbolKindCount> of{};

    [[nodiscard]] constexpr SymbolColour& operator[](SymbolKind kind) noexcept {
        return of[static_cast<std::size_t>(kind)];
    }
    [[nodiscard]] constexpr const SymbolColour& operator[](SymbolKind kind) const noexcept {
        return of[static_cast<std::size_t>(kind)];
    }
    /// The ink of an item of `role` on white paper; nullopt for the notes' own.
    [[nodiscard]] std::optional<std::uint32_t> onPaper(Role role) const;

    /// Gives the symbol called `symbol` the colour called `colour`; false,
    /// changing nothing, for an unknown name.
    [[nodiscard]] bool choose(std::string_view symbol, std::string_view colour);

    /// "vibrato=blue,bend=#a8261d": the symbols that are not as the notes, in
    /// the order of kSymbolKindNames; empty when all are.
    [[nodiscard]] std::string toString() const;
    /// Reads toString()'s text, or the name of a palette; nullopt for anything
    /// else.
    [[nodiscard]] static std::optional<SymbolColours> parse(std::string_view text);

    friend constexpr bool operator==(const SymbolColours&, const SymbolColours&) noexcept = default;
};

/// A ready choice of colours.
struct SymbolPalette {
    std::string_view name;
    SymbolColours colours;
};

namespace detail {

struct Toned {
    SymbolTone tone;
    std::array<bool, kSymbolKindCount> kinds;
};

[[nodiscard]] constexpr std::array<bool, kSymbolKindCount>
kinds(std::initializer_list<SymbolKind> which) {
    std::array<bool, kSymbolKindCount> marked{};
    for (const SymbolKind kind : which) {
        marked[static_cast<std::size_t>(kind)] = true;
    }
    return marked;
}

[[nodiscard]] constexpr SymbolColours toned(std::initializer_list<Toned> tones) {
    SymbolColours colours;
    for (const Toned& each : tones) {
        for (std::size_t kind = 0; kind < kSymbolKindCount; ++kind) {
            if (each.kinds[kind]) {
                colours.of[kind].tone = each.tone;
            }
        }
    }
    return colours;
}

[[nodiscard]] constexpr SymbolColours allIn(SymbolTone tone) {
    SymbolColours colours;
    for (SymbolColour& colour : colours.of) {
        colour.tone = tone;
    }
    return colours;
}

} // namespace detail

/// The ready palettes, the first the one a reader who chose nothing has.
inline constexpr std::array<SymbolPalette, 8> kSymbolPalettes = [] {
    using enum SymbolKind;
    using enum SymbolTone;
    using detail::kinds;
    using detail::toned;
    return std::array<SymbolPalette, 8>{
        {{.name = "notes", .colours = {}},
         // What moves the pitch, what stops the string and what lets it ring.
         {.name = "family",
          .colours = toned({{Blue, kinds({Vibrato, Bend, Whammy, Ornament})},
                            {Amber, kinds({PalmMute})},
                            {Green, kinds({LetRing})}})},
         {.name = "two-inks", .colours = detail::allIn(Blue)},
         {.name = "varied",
          .colours = toned({{Blue, kinds({Vibrato, Ornament})},
                            {Pink, kinds({Bend, Whammy})},
                            {Amber, kinds({PalmMute})},
                            {Green, kinds({LetRing, Harmonic})},
                            {Grey, kinds({Legato, Slide, Tie, Stroke})}})},
         {.name = "warm",
          .colours = toned({{Amber, kinds({Vibrato, Ornament, LetRing})},
                            {Red, kinds({Bend, Whammy, Articulation})},
                            {Pink, kinds({PalmMute, Harmonic})},
                            {Grey, kinds({Stroke})}})},
         {.name = "cold",
          .colours = toned({{Blue, kinds({Vibrato, Bend, Whammy, Harmonic})},
                            {Green, kinds({Ornament, LetRing})},
                            {Grey, kinds({PalmMute, Stroke})}})},
         // For eyes that confuse red and green.
         {.name = "blue-amber",
          .colours = toned({{Blue, kinds({Vibrato, Bend, Whammy, Ornament})},
                            {Amber, kinds({PalmMute, Harmonic})},
                            {Grey, kinds({LetRing, Stroke})}})},
         {.name = "grey", .colours = detail::allIn(Grey)}}};
}();

} // namespace ghostnote::notation
