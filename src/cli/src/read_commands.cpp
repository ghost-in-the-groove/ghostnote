// SPDX-License-Identifier: AGPL-3.0-or-later
// read and find: a song's measures in the compact notation of ADR-0231, each
// line an edit step that writes it back, and the beats, sections and issues
// that match what is asked for, in the same notation.
#include <ghostnote/steps/replies.hpp>

#include "common.hpp"
#include <CLI/CLI.hpp>

#include <format>
#include <iostream>
#include <memory>
#include <string>

namespace ghostnote::cli {

namespace {
using steps::FindOptions;
using steps::RangeOptions;
template <class Options>
struct Input : Options {
    std::string file;
};
void addRangeOptions(CLI::App& command, RangeOptions& options, std::string_view items,
                     std::string& file) {
    addSongFile(command, file);
    command.add_option("--measures", options.measures, "The first and last measure, from 0")
        ->expected(2);
    command.add_option("--tracks", options.tracks, "The tracks, from 0 (default: every track)");
    command.add_option("--max-bytes", options.page.maxBytes,
                       std::format("The bytes the reply may take, {} to {} (default: {}); the "
                                   "line more: says how many {} are left",
                                   kLeastReplyBytes, kMostReplyBytes, kReplyBytes, items));
    command.add_option("--from", options.page.from,
                       std::format("The first of the {} to print, from 0, as more: says", items));
}

template <class Options>
int runQuery(bool json, const Input<Options>& input,
             std::expected<std::string, Failure> (*query)(const core::Song&, const Options&,
                                                          bool)) {
    const auto song = openSong(input.file);
    if (!song) {
        return fail(song.error());
    }
    const auto reply = query(*song, input, json);
    if (!reply) {
        return usageError(reply.error());
    }
    std::cout << *reply;
    return kExitOk;
}
} // namespace

void addReadCommands(CLI::App& app, Context& context) {
    auto read = std::make_shared<Input<RangeOptions>>();
    auto* readCommand = app.add_subcommand(
        "read", "Print measures in the compact notation (ADR-0231): one line per measure and "
                "staff, each an edit step that writes it back");
    addRangeOptions(*readCommand, *read, "lines", read->file);
    readCommand->callback(
        [&context, read] { context.exitCode = runQuery(context.json, *read, steps::readReply); });

    auto find = std::make_shared<Input<FindOptions>>();
    auto* findCommand = app.add_subcommand(
        "find", "Print the beats with a note or a technique, the sections and the issues of a "
                "song: the matches only, in the notation read prints");
    addRangeOptions(*findCommand, find->range, "matches", find->file);
    findCommand->add_option("--notes", find->notes,
                            "Beats with this note: a pitch (E4), a pitch in any octave (E), a "
                            "string and fret (6:3) or a drum's key (d38)");
    findCommand->add_option("--technique", find->technique,
                            "Beats with this mark, as read writes it (pm, h, b, cresc...)");
    findCommand->add_flag("--sections", find->sections, "The sections and their measures");
    findCommand->add_option("--section", find->section,
                            "Only the measures of this section (alone: the section itself)");
    findCommand->add_flag("--issues", find->issues, "What validation finds wrong");
    findCommand->callback([&context, find] {
        if (auto error = steps::findFailure(*find)) {
            context.exitCode = usageError(*error);
            return;
        }
        context.exitCode = runQuery(context.json, *find, steps::findReply);
    });
}

} // namespace ghostnote::cli
