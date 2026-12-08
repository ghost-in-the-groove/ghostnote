// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal: the Guitar Pro 3, 4 and 5 reader (ADR-0010).
#pragma once

#include <ghostnote/io/result.hpp>

#include "import_budget.hpp"

#include <cstdint>
#include <span>

namespace ghostnote::io::detail {

/// Reads a Guitar Pro 3, 4 or 5 file: bytes that start with the version string
/// ("FICHIER GUITAR PRO v5.10"). Throws FormatError for other versions and
/// damaged files, and lets what the model throws go: importGuitarPro() ends
/// the import, its errors and the song's invariants (import_finish.hpp).
[[nodiscard]] ImportResult readGuitarProBinary(std::span<const std::uint8_t> bytes,
                                               const ImportBudget& budget = kDefaultImportBudget);

} // namespace ghostnote::io::detail
