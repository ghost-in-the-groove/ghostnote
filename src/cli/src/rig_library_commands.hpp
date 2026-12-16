// SPDX-License-Identifier: AGPL-3.0-or-later
// `ghostnote-cli rigs --library DIR`: the player's own rigs, the rig files of
// a folder beside their index (ADR-0441, section 4).
#pragma once

#include <string>
#include <vector>

namespace CLI {
class App;
} // namespace CLI

namespace ghostnote::cli {

struct RigLibraryOptions {
    /// The library's folder; empty when the command lists a song's rigs.
    std::string folder;
    // What the list shows.
    std::string search;
    std::string style;
    std::string gain;
    bool favourites = false;
    bool recent = false;
    // Edits, done in this order before the list is made.
    std::vector<std::string> add;
    std::vector<std::string> rename;
    std::vector<std::string> tags;
    std::vector<std::string> favourite;
    std::vector<std::string> unfavourite;
    std::vector<std::string> use;
    std::vector<std::string> remove;
};

/// Gives `rigs` its library options.
void addRigLibraryOptions(CLI::App& rigs, RigLibraryOptions& options);

/// Lists, after its edits, the library `options.folder` names.
int runRigLibrary(bool json, const RigLibraryOptions& options);

} // namespace ghostnote::cli
