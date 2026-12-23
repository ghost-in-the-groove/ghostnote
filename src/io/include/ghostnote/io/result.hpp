// SPDX-License-Identifier: AGPL-3.0-or-later
// Results shared by the readers and writers in ghostnote_io.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/io/loss.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::io {

/// The kind of problem a file that could not be read has, so that a window can
/// say it in its own words.
enum class FormatProblem : std::uint8_t {
    /// Its content is not what the format asks for.
    Damaged,
    /// The file could not be opened or read.
    Unreadable,
    /// No reader takes its kind of file.
    UnknownType,
    /// A newer Ghostnote wrote it, in a format this one does not read.
    Newer,
    /// A text with no block of tablature.
    NoTablature,
};

/// Why a file could not be read. The message says where the problem is when
/// the format allows it (a JSON path, a byte offset).
struct FormatError {
    std::string message;
    FormatProblem problem = FormatProblem::Damaged;

    FormatError(std::string words, FormatProblem kind = FormatProblem::Damaged)
        : message(std::move(words)), problem(kind) {}
};

/// A song read from a foreign format, with what could not be represented.
struct ImportResult {
    core::Song song{};
    /// One entry per dropped feature, e.g. "Piano: bends dropped (measure 2)".
    std::vector<Loss> warnings{};
};

/// A file written from a song in a foreign format, with what that format could
/// not hold.
struct ExportResult {
    /// The file's content (text or binary).
    std::string data{};
    /// One entry per changed or dropped feature, e.g. "Guitar: let ring dropped (measure 3)".
    std::vector<Loss> warnings{};
};

} // namespace ghostnote::io
