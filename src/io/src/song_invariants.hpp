// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/song.hpp>

#include <cstdint>
#include <string_view>

namespace ghostnote::io::detail {

/// Largest denominator allowed on a normalised Fraction position offset in .ghost
/// and imported songs: matches 4 * kMaxDivisions (4 * 2^20 whole-note resolution).
inline constexpr std::int64_t kMaxOffsetDenominator = std::int64_t{1} << 22;

/// Validates that `song` satisfies every structural and native-format invariant
/// so it is guaranteed to encode to .ghost and reopen cleanly. Throws FormatError
/// prefixed with `format` on any violation.
void validateImportedSong(const core::Song& song, std::string_view format);

} // namespace ghostnote::io::detail
