// SPDX-License-Identifier: AGPL-3.0-or-later
// Shared plumbing for ghostnote-cli subcommands.
#pragma once

#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/steps/replies.hpp>
#include <ghostnote/steps/values.hpp>

#include "json_writer.hpp"

#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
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
using steps::moreText;
using steps::pageFailure;
using steps::PageOptions;
using steps::readDuration;
using steps::readKey;
using steps::readMeasures;
using steps::readTimeSignature;
using steps::readTuning;
using steps::ReplyPage;
using steps::replyPage;
using steps::writeMore;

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

/// The values of --sfz, each "[pitched=|guitars=|basses=|percussion=]FILE", as
/// the layers to stack; what is wrong with one otherwise.
[[nodiscard]] std::expected<std::vector<audio::SfzLayerSpec>, std::string>
sfzLayers(const std::vector<std::string>& values);

/// Whether failures are printed as JSON on stdout (--json) rather than as text
/// on stderr; main() sets it as soon as it reads --json.
void printFailuresAsJson(bool json) noexcept;

/// Prints a failure and returns its exit code: with --json one object
/// `{"error":{"message","hint","valid"}}` on stdout (hint and valid null when
/// there are none), else "error: <message>", then "hint: ..." and
/// "valid: a, b, c" when there are, on stderr.
int printFailure(const Failure& failure, int exitCode);

/// Why a command may not write `out`: it is `input`, a file the command reads
/// (none when empty), which `force` does not change, or a file is already
/// there and `force` was not given. None when it may write it. A command that
/// edits its file in place does not ask.
[[nodiscard]] std::optional<Failure> refusedOutput(const std::filesystem::path& out, bool force,
                                                   const std::filesystem::path& input = {});

/// Why a song may not be saved as `out`: its extension names another format
/// Ghostnote reads, so the .ghost file written there would not open again.
[[nodiscard]] std::optional<Failure> refusedSongName(const std::filesystem::path& out);

/// CLI11 takes "nan" and "inf" for numbers, and its ranges compare with < and >,
/// which NaN passes: every option of `command` and its subcommands that takes a
/// number with a decimal point refuses what is not finite. Text that is not a
/// number at all is left to the option's own type.
void requireFiniteNumbers(CLI::App& command);

/// Runs `declare`, which adds options to `command`, only when a call names the
/// command, so that no other call pays for them at start-up, and gives them the
/// check of requireFiniteNumbers().
void declareWhenCalled(CLI::App& command, std::function<void()> declare);

/// Declares the song file a subcommand reads, `file`, with the same help in
/// every subcommand.
CLI::Option* addSongFile(CLI::App& command, std::string& file);

/// The song in `file`: a .ghost file or any file `import` reads. What opening
/// it could not keep (what a newer Ghostnote added, ADR-0139, or what the
/// format imported holds and a song does not) goes to stderr, a line
/// "warning: <file>: ..." each, which leaves --json's output alone. A failure
/// names the file, and the extensions read when it has another.
[[nodiscard]] std::expected<core::Song, Failure> openSong(const std::string& file);

/// A chain as commands name it: master, reverb, delay, a track's number or
/// "track:<number>"; none when the song has no such chain.
[[nodiscard]] std::optional<core::ChainPlace> placeOf(std::string_view text,
                                                      const core::Song& song);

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
/// presets and preset-save (ADR-0457).
void addPresetCommands(CLI::App& app, Context& context);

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
