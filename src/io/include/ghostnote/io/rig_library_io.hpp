// SPDX-License-Identifier: AGPL-3.0-or-later
// The player's own rigs on disk (ADR-0441, section 4): `.ghostrig` files in a
// folder of the settings folder, beside an index (index.json) that holds each
// file's name, tags, size and date and the player's favourites and recents, so
// that listing the library opens no rig file but those that changed.
//
// The tags live in the rig files (they travel with a rig sent to someone);
// favourites and recents live only in the index (they are the player's, not
// the rig's), and are lost with a damaged index, which is rebuilt from the
// files.
#pragma once

#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/io/native_format.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace ghostnote::io {

inline constexpr int kRigLibraryFormatVersion = 1;
/// The index's file name, in the library's folder.
inline constexpr std::string_view kRigIndexFile = "index.json";

/// What could not be done with the library, so that a window can say it in its
/// own words.
enum class RigLibraryProblem : std::uint8_t {
    /// Something with no kind of its own.
    Other,
    /// The size or date of a file could not be read.
    ReadFile,
    MakeFolder,
    WriteIndex,
    /// The library has no such file.
    NoSuchFile,
    Open,
    Write,
    List,
    Save,
    Delete,
    NoName,
    /// Not a style or a gain of rigs.
    BadTag,
    /// The index held something that is not one.
    DamagedIndex,
};

/// Why something was not done, with the words that say where.
struct RigLibraryError {
    std::string message;
    RigLibraryProblem problem = RigLibraryProblem::Other;
};

/// The index as JSON text, and back. Parsing refuses (with the reason) text
/// that is not an index, a file name that names a place outside the folder,
/// or the same file twice.
[[nodiscard]] std::string serializeRigLibraryIndex(const core::RigLibraryIndex& index);
[[nodiscard]] std::expected<core::RigLibraryIndex, RigLibraryError>
parseRigLibraryIndex(std::string_view jsonText);

/// How the name and tags of a rig file are read when the index lacks them or
/// they may be out of date; the reason is what the list shows for a file that
/// cannot be read. Tests give one that counts its calls.
using RigSummaryReader =
    std::function<std::expected<RigFileSummary, std::string>(const std::filesystem::path&)>;
/// The reader that opens the file (readRigFileSummary()).
[[nodiscard]] RigSummaryReader fileSummaryReader();

/// What listing the library did.
struct RigLibraryListing {
    core::RigLibraryIndex index{};
    /// How many files were opened: those the index lacked or whose size or
    /// date it had wrong.
    std::size_t opened = 0;
    /// The index was missing or damaged and was built again, losing the
    /// favourites and recents it held.
    bool rebuilt = false;
    /// What was wrong with the index file, or why it could not be written
    /// (the list is right all the same); empty when nothing was.
    std::string indexProblem{};
    /// The kind of the first thing indexProblem says.
    RigLibraryProblem indexProblemKind = RigLibraryProblem::Other;
};

/// Lists the library in `folder`: its index brought up to date with the files
/// there, each file whose size or date changed (or that the index lacks) read
/// with `reader`, the index written back when it changed. A folder that does
/// not exist is an empty library and is not made. A file that cannot be read
/// stays in the list with its reason and does not stop the others. `known`,
/// when given, is the index to start from in place of index.json (the app
/// keeps it in memory); the file is still read for it when `known` is null.
/// The error is a folder that cannot be listed.
[[nodiscard]] std::expected<RigLibraryListing, RigLibraryError>
listRigLibrary(const std::filesystem::path& folder, const RigSummaryReader& reader = {},
               const core::RigLibraryIndex* known = nullptr);

/// The edits below change the files in `folder` and `index` together, and
/// write the index. A file is named as the index names it. The error says why
/// nothing was done (or, for the marks, that the index could not be written
/// though the change is in `index`).

/// Writes `rig` and the files it carries as a new file named after it (the
/// name is made fit for a file, and a number is added to keep it from
/// replacing another), or over `replace`, a file of the library, keeping its
/// favourite and its place among the recents. A rig of Ghostnote's is saved
/// as a copy this way, with its tags (core::tagsOf()). Returns the file's name.
[[nodiscard]] std::expected<std::string, RigLibraryError>
saveRigInLibrary(const std::filesystem::path& folder, core::RigLibraryIndex& index,
                 const core::Rig& rig, const core::RigTags& tags,
                 const std::string* replace = nullptr);

/// Gives a file's rig another name; the file keeps its own name. Both this
/// and setRigLibraryTags() write the rig again with the files it carries, so
/// a rig that lost something on reading (RigImport::leftOut) is refused. One
/// that only misses a file is not: the file stays named in it.
[[nodiscard]] std::expected<void, RigLibraryError>
renameRigInLibrary(const std::filesystem::path& folder, core::RigLibraryIndex& index,
                   std::string_view file, std::string_view name);
[[nodiscard]] std::expected<void, RigLibraryError>
setRigLibraryTags(const std::filesystem::path& folder, core::RigLibraryIndex& index,
                  std::string_view file, const core::RigTags& tags);
/// Deletes the file (a file already gone is not an error).
[[nodiscard]] std::expected<void, RigLibraryError>
removeRigFromLibrary(const std::filesystem::path& folder, core::RigLibraryIndex& index,
                     std::string_view file);
[[nodiscard]] std::expected<void, RigLibraryError>
setRigLibraryFavourite(const std::filesystem::path& folder, core::RigLibraryIndex& index,
                       std::string_view file, bool favourite);
/// Marks the file's rig as the one chosen last.
[[nodiscard]] std::expected<void, RigLibraryError>
noteRigLibraryRecent(const std::filesystem::path& folder, core::RigLibraryIndex& index,
                     std::string_view file);

/// Opens a file of the library: the rig with its files, and its warnings.
[[nodiscard]] std::expected<RigImport, RigLibraryError>
openRigFromLibrary(const std::filesystem::path& folder, const core::RigLibraryIndex& index,
                   std::string_view file);

} // namespace ghostnote::io
