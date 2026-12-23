// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_library_commands.hpp"

#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/rig_library_io.hpp>

#include "common.hpp"
#include "json_writer.hpp"
#include <CLI/CLI.hpp>

#include <format>
#include <iostream>
#include <optional>
#include <string>

namespace ghostnote::cli {

namespace {

namespace io = ::ghostnote::io;

// "-" and "none" for a tag the rig does not have.
bool isNone(const std::string& text) {
    return text == "-" || text == "none";
}

int editFailed(const std::string& why) {
    return fail(why);
}

} // namespace

void addRigLibraryOptions(CLI::App& rigs, RigLibraryOptions& options) {
    rigs.add_option("--library", options.folder,
                    "List the player's own rig files in this folder, beside their index, "
                    "instead of a song's rigs");
    rigs.add_option("--search", options.search, "With --library: words in a rig's name or file");
    rigs.add_option("--style", options.style,
                    "With --library: only rigs of this style (clean, crunch, lead, metal, bass, "
                    "acoustic)");
    rigs.add_option("--gain", options.gain,
                    "With --library: only rigs of this gain (low, medium, high)");
    rigs.add_flag("--favourites", options.favourites, "With --library: only the favourites");
    rigs.add_flag("--recent", options.recent,
                  "With --library: only the rigs chosen before, the latest first");
    rigs.add_option("--add", options.add,
                    "With --library: save a rig file into the library, named after its rig, "
                    "with its tags");
    rigs.add_option("--rename", options.rename,
                    "With --library: FILE NAME: give the file's rig another name")
        ->expected(2, 2000);
    rigs.add_option("--tags", options.tags,
                    "With --library: FILE STYLE GAIN: tag the file's rig (- for none)")
        ->expected(3, 3000);
    rigs.add_option("--favourite", options.favourite, "With --library: mark a file favourite");
    rigs.add_option("--unfavourite", options.unfavourite,
                    "With --library: take a file's favourite mark away");
    rigs.add_option("--use", options.use, "With --library: note a file's rig as chosen just now");
    rigs.add_option("--remove", options.remove, "With --library: delete a rig file");
}

int runRigLibrary(bool json, const RigLibraryOptions& options) {
    if (options.rename.size() % 2 != 0 || options.tags.size() % 3 != 0) {
        return usageError("--rename takes a file and a name, --tags a file, a style and a gain");
    }
    const std::filesystem::path folder = files::pathFromUtf8(options.folder);
    auto listing = io::listRigLibrary(folder);
    if (!listing) {
        return fail(listing.error().message);
    }
    core::RigLibraryIndex index = std::move(listing->index);

    core::RigLibraryFilter filter{
        .text = options.search, .favouritesOnly = options.favourites, .recentOnly = options.recent};
    if (!options.style.empty()) {
        filter.style = core::parseName<core::RigStyle>(options.style);
        if (!filter.style) {
            return usageError(std::format("no style {}; the styles are clean, crunch, lead, "
                                          "metal, bass and acoustic",
                                          options.style));
        }
    }
    if (!options.gain.empty()) {
        filter.gain = core::parseName<core::RigGain>(options.gain);
        if (!filter.gain) {
            return usageError(
                std::format("no gain {}; the gains are low, medium and high", options.gain));
        }
    }

    for (const std::string& path : options.add) {
        auto opened = io::openRigFile(files::pathFromUtf8(path));
        if (!opened) {
            return editFailed(std::format("cannot open {}: {}", path, opened.error().message));
        }
        for (const io::Loss& warning : opened->warnings) {
            std::cerr << std::format("warning: {}: {}\n", path, toString(warning));
        }
        auto saved = io::saveRigInLibrary(folder, index, opened->rig, opened->tags);
        if (!saved) {
            return editFailed(saved.error().message);
        }
    }
    for (std::size_t i = 0; i < options.rename.size(); i += 2) {
        if (auto done =
                io::renameRigInLibrary(folder, index, options.rename[i], options.rename[i + 1]);
            !done) {
            return editFailed(done.error().message);
        }
    }
    for (std::size_t i = 0; i < options.tags.size(); i += 3) {
        core::RigTags tags;
        if (!isNone(options.tags[i + 1])) {
            tags.style = core::parseName<core::RigStyle>(options.tags[i + 1]);
            if (!tags.style) {
                return usageError(std::format("no style {}", options.tags[i + 1]));
            }
        }
        if (!isNone(options.tags[i + 2])) {
            tags.gain = core::parseName<core::RigGain>(options.tags[i + 2]);
            if (!tags.gain) {
                return usageError(std::format("no gain {}", options.tags[i + 2]));
            }
        }
        if (auto done = io::setRigLibraryTags(folder, index, options.tags[i], tags); !done) {
            return editFailed(done.error().message);
        }
    }
    for (const std::string& file : options.favourite) {
        if (auto done = io::setRigLibraryFavourite(folder, index, file, true); !done) {
            return editFailed(done.error().message);
        }
    }
    for (const std::string& file : options.unfavourite) {
        if (auto done = io::setRigLibraryFavourite(folder, index, file, false); !done) {
            return editFailed(done.error().message);
        }
    }
    for (const std::string& file : options.use) {
        if (auto done = io::noteRigLibraryRecent(folder, index, file); !done) {
            return editFailed(done.error().message);
        }
    }
    for (const std::string& file : options.remove) {
        if (auto done = io::removeRigFromLibrary(folder, index, file); !done) {
            return editFailed(done.error().message);
        }
    }

    const std::vector<std::string> labels = core::rigLibraryLabels(index);
    const std::vector<std::size_t> shown = core::filterRigLibrary(index, labels, filter);
    if (json) {
        JsonWriter reply;
        reply.beginObject()
            .field("folder", options.folder)
            .field("total", index.entries.size())
            .field("shown", shown.size())
            .field("opened", listing->opened)
            .field("rebuilt", listing->rebuilt);
        if (!listing->indexProblem.empty()) {
            reply.field("problem", listing->indexProblem);
        }
        reply.key("rigs").beginArray();
        for (const std::size_t place : shown) {
            const core::RigLibraryEntry& entry = index.entries[place];
            reply.beginObject()
                .field("name", labels[place])
                .field("rigName", entry.name)
                .field("file", entry.file);
            reply.key("style");
            if (entry.tags.style) {
                reply.string(core::nameOf(*entry.tags.style));
            } else {
                reply.null();
            }
            reply.key("gain");
            if (entry.tags.gain) {
                reply.string(core::nameOf(*entry.tags.gain));
            } else {
                reply.null();
            }
            reply.field("favourite", entry.favourite)
                .field("recent", entry.recent)
                .field("bytes", entry.size);
            if (!entry.error.empty()) {
                reply.field("error", entry.error);
            }
            reply.endObject();
        }
        reply.endArray().endObject();
        std::cout << reply.text() << '\n';
        return kExitOk;
    }
    std::cout << std::format("{} of {} rigs in {}\n", shown.size(), index.entries.size(),
                             options.folder);
    if (!listing->indexProblem.empty()) {
        std::cout << std::format("index: {}\n", listing->indexProblem);
    }
    for (const std::size_t place : shown) {
        const core::RigLibraryEntry& entry = index.entries[place];
        std::string tags;
        if (entry.tags.style) {
            tags += std::string(core::nameOf(*entry.tags.style));
        }
        if (entry.tags.gain) {
            tags +=
                std::format("{}gain {}", tags.empty() ? "" : ", ", core::nameOf(*entry.tags.gain));
        }
        std::cout << std::format("  {}{} ({}){}{}\n", labels[place], entry.favourite ? " *" : "",
                                 entry.file, tags.empty() ? "" : "; " + tags,
                                 entry.error.empty() ? "" : "; cannot be read: " + entry.error);
    }
    return kExitOk;
}

} // namespace ghostnote::cli
