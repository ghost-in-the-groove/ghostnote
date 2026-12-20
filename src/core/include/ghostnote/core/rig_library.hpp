// SPDX-License-Identifier: AGPL-3.0-or-later
// The player's own rigs as a list (ADR-0441, section 4): what the index beside
// the rig files holds about each, how a rig's name becomes a file's name, how
// the list is kept up to date without opening the files that did not change,
// and how it is searched and filtered. Pure functions of values; reading and
// writing the files is the io module's (rig_library_io.hpp).
#pragma once

#include <ghostnote/core/builtin_rigs.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// The tags a rig file may carry, the ones the rig browser filters by. Both
/// are optional: a rig made by hand has none until the player chooses them.
struct RigTags {
    std::optional<RigStyle> style{};
    std::optional<RigGain> gain{};

    friend bool operator==(const RigTags&, const RigTags&) = default;
};

/// The tags of a rig that comes with the program: saving it as a copy keeps them.
[[nodiscard]] RigTags tagsOf(const BuiltinRig& rig) noexcept;

/// The extension of a rig file, with its dot.
inline constexpr std::string_view kRigFileExtension = ".ghostrig";

/// The longest a rig file's name may be, in bytes of UTF-8, with its extension.
inline constexpr std::size_t kMaxRigFileName = 120;

/// What the index holds about one file of the library.
struct RigLibraryEntry {
    /// The file's name in the library's folder, as UTF-8.
    std::string file;
    /// The rig's name as the file holds it; empty when the file could not be read.
    std::string name;
    RigTags tags;
    /// The file's size and date when it was read, to tell whether it changed.
    std::uint64_t size = 0;
    std::int64_t modified = 0;
    /// The player's own marks, kept beside the files and never in them.
    bool favourite = false;
    /// 0 for a rig never chosen; else the number of the last time it was, which
    /// only ever grows (RigLibraryIndex::lastRecent).
    std::uint64_t recent = 0;
    /// Why the file could not be read; empty when it could.
    std::string error;

    friend bool operator==(const RigLibraryEntry&, const RigLibraryEntry&) = default;
};

/// The index: one entry for each file, ordered by file name.
struct RigLibraryIndex {
    std::vector<RigLibraryEntry> entries{};
    /// The largest `recent` handed out.
    std::uint64_t lastRecent = 0;

    friend bool operator==(const RigLibraryIndex&, const RigLibraryIndex&) = default;
};

/// A file found in the folder, as listing it tells without opening it.
struct RigFileStat {
    std::string file;
    std::uint64_t size = 0;
    std::int64_t modified = 0;
};

/// What reconcileRigLibrary() decided.
struct RigLibraryPlan {
    /// The index as it stands once the files in `toRead` are read.
    RigLibraryIndex index{};
    /// The places in `index.entries` of the files to open: those the index
    /// lacked and those whose size or date differ from what it holds. Each
    /// keeps its player's marks; its name, tags and error are to be filled.
    std::vector<std::size_t> toRead{};
};

/// Brings `previous` up to date with `found`, the files now in the folder:
/// a file that went away leaves the list, a file whose size and date are those
/// the index holds keeps its entry untouched, and any other is for reading.
/// The result is ordered by file name (ASCII case ignored, then exactly).
[[nodiscard]] RigLibraryPlan reconcileRigLibrary(const RigLibraryIndex& previous,
                                                 std::vector<RigFileStat> found);

/// Whether file `a` is listed before file `b`: by name without the extension
/// (so "Crunch.ghostrig" comes before "Crunch 2.ghostrig"), ASCII case
/// ignored, then exactly.
[[nodiscard]] bool rigFileBefore(std::string_view a, std::string_view b);

/// A file name for a rig called `name`, ending in kRigFileExtension: the
/// characters no file system takes (< > : " / \ | ? * and controls) become
/// '_', trailing dots and spaces go, a name Windows reserves (CON, NUL,
/// COM1, ...) gets '_' after it, an empty name becomes "rig", and a long one
/// is cut at a character. When `taken` says the name is used (it is asked the
/// whole file name, and file systems may ignore case, so it should too), the
/// first of "name 2", "name 3", ... that is free.
[[nodiscard]] std::string rigFileNameFor(std::string_view name,
                                         const std::function<bool(std::string_view)>& taken);

/// The same for a file of another library, ending in `extension` (with its
/// dot; at most a few bytes), `fallback` for a name that leaves nothing: what
/// rigFileNameFor() and core::presetFileNameFor() make.
[[nodiscard]] std::string libraryFileNameFor(std::string_view name, std::string_view extension,
                                             std::string_view fallback,
                                             const std::function<bool(std::string_view)>& taken);

/// What each entry is called in a list: its name, or its file's name without
/// the extension when the file could not be read. Entries that would read the
/// same get " (2)", " (3)", ... after the second and the following, in the
/// order of the entries, so that none is a copy of another's label.
[[nodiscard]] std::vector<std::string> rigLibraryLabels(const RigLibraryIndex& index);

/// What the list shows.
struct RigLibraryFilter {
    /// Words to find, in the label or the file's name, ASCII case ignored;
    /// each word must be found. Empty keeps all.
    std::string text{};
    std::optional<RigStyle> style{};
    std::optional<RigGain> gain{};
    bool favouritesOnly = false;
    /// Only the rigs chosen before, the latest first.
    bool recentOnly = false;

    friend bool operator==(const RigLibraryFilter&, const RigLibraryFilter&) = default;
};

/// The places in `index.entries` of the entries that pass `filter`, ordered by
/// label (ASCII case ignored, then by file name), or by recency when the
/// filter asks for the recent. `labels` are those rigLibraryLabels() gives.
[[nodiscard]] std::vector<std::size_t> filterRigLibrary(const RigLibraryIndex& index,
                                                        const std::vector<std::string>& labels,
                                                        const RigLibraryFilter& filter);

} // namespace ghostnote::core
