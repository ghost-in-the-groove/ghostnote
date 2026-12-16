// SPDX-License-Identifier: AGPL-3.0-or-later
// Shared plumbing for ghostnote-cli subcommands.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/steps/reply_pages.hpp>
#include <ghostnote/steps/values.hpp>

#include "json_writer.hpp"

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace CLI {
class App;
class Option;
} // namespace CLI

namespace ghostnote::cli {

using steps::Failure;
using steps::kLeastReplyBytes;
using steps::kMoreBytes;
using steps::kMostReplyBytes;
using steps::kReplyBytes;
using steps::MeasureRange;
using steps::readDuration;
using steps::readKey;
using steps::readMeasures;
using steps::readTimeSignature;
using steps::readTuning;
using steps::ReplyPage;
using steps::replyPage;

inline constexpr int kExitOk = 0;
inline constexpr int kExitError = 1;
inline constexpr int kExitUsage = 2;

/// State shared by all subcommands: the global --json flag and the exit code the
/// subcommand that ran wants main() to return.
struct Context {
    bool json = false;
    int exitCode = kExitUsage;
};

/// The directory holding the running executable (empty if the system will not
/// say). Files shipped with Ghostnote, such as fonts/, sit next to it.
[[nodiscard]] std::filesystem::path executableDirectory();

/// The SMuFL metadata of the music font shipped next to ghostnote-cli.
[[nodiscard]] std::filesystem::path defaultFontMetadata();

/// Whether failures are printed as JSON on stdout (--json) rather than as text
/// on stderr; main() sets it as soon as it reads --json.
void printFailuresAsJson(bool json) noexcept;

/// Prints a failure and returns its exit code: with --json one object
/// `{"error":{"message","hint","valid"}}` on stdout (hint and valid null when
/// there are none), else "error: <message>", then "hint: ..." and
/// "valid: a, b, c" when there are, on stderr.
int printFailure(const Failure& failure, int exitCode);

/// Declares the song file a subcommand reads, `file`, with the same help in
/// every subcommand.
CLI::Option* addSongFile(CLI::App& command, std::string& file);

/// The song in `file`: a .ghost file or any file `import` reads. What opening
/// it could not keep (what a newer Ghostnote added, ADR-0139, or what the
/// format imported holds and a song does not) goes to stderr, a line
/// "warning: <file>: ..." each, which leaves --json's output alone. A failure
/// names the file, and the extensions read when it has another.
[[nodiscard]] std::expected<core::Song, Failure> openSong(const std::string& file);

/// A reply that may be long, cut into pages (ADR-0234): the bytes it may take
/// (--max-bytes) and the item its page starts from (--from).
struct PageOptions {
    std::size_t maxBytes = kReplyBytes;
    std::size_t from = 0;
};

/// Why --max-bytes asks for what a reply may not take, or --from starts past
/// the `count` items there are (`items` names them: "lines"), if either does.
[[nodiscard]] std::optional<Failure> pageFailure(const PageOptions& options, std::size_t count,
                                                 std::string_view items);

/// The line a page ends with when there are more items after it: "more: 43
/// lines, 3120 bytes: --from 37".
[[nodiscard]] std::string moreText(const ReplyPage& page, std::string_view items);

/// The same as a field of a JSON reply, when there are more:
/// "more": {"count", "bytes", "from"}.
void writeMore(JsonWriter& json, const ReplyPage& page);

/// A runtime failure: kExitError.
int fail(const Failure& failure);
int fail(std::string_view message);

/// A bad argument: kExitUsage.
int usageError(const Failure& failure);
int usageError(std::string_view message);

// Each group registers its subcommands; a subcommand's callback runs it and stores
// the exit code in the context.
void addAudioCommands(CLI::App& app, Context& context);
void addEditCommands(CLI::App& app, Context& context);
void addEffectCommands(CLI::App& app, Context& context);

void addMeterCommands(CLI::App& app, Context& context);
void addFileCommands(CLI::App& app, Context& context);
void addFontCommands(CLI::App& app, Context& context);
void addRenderCommands(CLI::App& app, Context& context);
void addTheoryCommands(CLI::App& app, Context& context);
void registerChordCommands(CLI::App& app, Context& context);
void registerChordFilterCommands(CLI::App& app, Context& context);
void registerChordFingeringCommands(CLI::App& app, Context& context);
void addPedalCommands(CLI::App& app, Context& context);
void addReadCommands(CLI::App& app, Context& context);
void addUpdateCommands(CLI::App& app, Context& context);

} // namespace ghostnote::cli
