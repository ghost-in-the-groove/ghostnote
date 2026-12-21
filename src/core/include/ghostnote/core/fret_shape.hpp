// SPDX-License-Identifier: AGPL-3.0-or-later
// Canonical fretboard shape parsing, formatting, diagram base-fret framing,
// and chord-diagram validation (ADR-0080).
#pragma once

#include <ghostnote/core/measure.hpp>

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Parsed capo-relative fretboard shape in canonical string-1-first order
/// (`relativeFrets[0]` is string 1, highest pitch/top tab line; `-1` = muted).
struct FretShape {
    std::vector<int> relativeFrets{};
    std::string canonical{}; // low-to-high display ("x32010" or "10-12-12-11-10-10")

    friend bool operator==(const FretShape&, const FretShape&) = default;
};

/// Framing threshold for chord diagrams (ADR-0080): a diagram starts at the
/// nut (`1`) unless a stopped fret lies past this fret, and at the lowest
/// stopped fret then.
inline constexpr int kDiagramFretsFromNut = 4;

/// Computes a chord diagram's starting fret under ADR-0080 (`1` at the nut when
/// no stopped fret lies past `kDiagramFretsFromNut`, else `lowestStoppedFret`).
[[nodiscard]] constexpr int diagramBaseFret(int lowestStoppedFret, int highestFret) noexcept {
    if (lowestStoppedFret <= 0 || highestFret <= kDiagramFretsFromNut) {
        return 1;
    }
    return lowestStoppedFret;
}

/// Error categories reported when validating a `ChordDiagram` shape or explicit
/// `baseFret`. Callers map these to their own domain error codes and messages.
enum class ChordDiagramIssue : std::uint8_t {
    EmptyOrTooManyStrings,
    StringCountMismatch,
    FretOutOfRange,
    AllMuted,
    BaseFretOutOfRange,
    StoppedFretBelowBaseFret,
};

/// Validation failure details from `validateDiagramFrets()`,
/// `validateDiagramBaseFret()`, or `buildChordDiagram()`.
struct ChordDiagramError {
    ChordDiagramIssue issue = ChordDiagramIssue::EmptyOrTooManyStrings;
    int value = 0;    // offending fret, base fret, or actual string count
    int expected = 0; // expected string count or requested base fret

    friend constexpr bool operator==(const ChordDiagramError&,
                                     const ChordDiagramError&) noexcept = default;
};

/// Formats a string-1-first `relativeFrets` shape into standard low-to-high
/// notation (`"x32010"` when every fret is in `-1..9`, else
/// `"10-12-12-11-10-10"`). Any negative fret formats as `'x'`.
[[nodiscard]] std::string formatFretShape(std::span<const int> relativeFrets);

/// Parses a low-to-high fret shape (`"x32010"`, `"x-10-12-12-12-10"`,
/// `"x 3 2 0 1 0"`, `"x,3,2,0,1,0"`, or `"x/3/2/0/1/0"`) into canonical
/// string-1-first order (`-1` for muted `x`/`X`, or `-` when delimited by
/// whitespace, comma, or slash). When `expectedStrings` is provided it must lie
/// in `1..Tuning::kMaxStrings` and match exactly; otherwise any count in
/// `1..Tuning::kMaxStrings` is accepted.
[[nodiscard]] std::expected<FretShape, std::string>
parseCanonicalFretShape(std::string_view text, std::optional<int> expectedStrings = std::nullopt);

/// Validates string-1-first `relativeFrets` against `1..Tuning::kMaxStrings`,
/// optional `expectedStrings`, fret range `-1..Tuning::kMaxFret`, and at least
/// one non-muted string.
[[nodiscard]] std::optional<ChordDiagramError>
validateDiagramFrets(std::span<const int> relativeFrets,
                     std::optional<int> expectedStrings = std::nullopt) noexcept;

/// Validates an explicit `baseFret` against a diagram's frets (`1..kMaxFret`,
/// with no stopped fret below `baseFret`).
[[nodiscard]] std::optional<ChordDiagramError>
validateDiagramBaseFret(std::span<const std::int8_t> frets, int baseFret) noexcept;

/// Validates string-1-first `relativeFrets` and optional explicit `baseFret`,
/// returning a framed `ChordDiagram`.
[[nodiscard]] std::expected<ChordDiagram, ChordDiagramError>
buildChordDiagram(std::span<const int> relativeFrets,
                  std::optional<int> expectedStrings = std::nullopt,
                  std::optional<int> baseFret = std::nullopt);

} // namespace ghostnote::core
