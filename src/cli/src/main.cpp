// SPDX-License-Identifier: AGPL-3.0-or-later
// ghostnote-cli: headless access to Ghostnote for tests and scripts (ADR-0003).
//
// Subcommands live in *_commands.cpp; each registers itself with a callback that
// stores its exit code in the shared Context.
#include <ghostnote/core/version.hpp>
#include <ghostnote/update/check.hpp>

#include "chat_replay.hpp"
#include "common.hpp"
#include "mcp_commands.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <format>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

// The help's formatter: the list of commands gives each the first part of its
// description, up to a colon (the command's own --help has the whole), so
// that the list keeps to the bytes of a reply (ADR-0234).
class HelpFormatter : public CLI::Formatter {
public:
    [[nodiscard]] std::string make_subcommand(const CLI::App* sub) const override {
        constexpr std::size_t kNameWidth = 16;
        std::string description = sub->get_description();
        description.resize(std::min(description.find(": "), description.size()));
        std::stringstream out;
        out << std::format("  {:<{}}", sub->get_display_name(true), kNameWidth - 2);
        CLI::detail::streamOutAsParagraph(out, description, get_right_column_width(),
                                          std::string(kNameWidth, ' '), true);
        out << '\n';
        return out.str();
    }
};

int runVersion(bool json) {
    if (json) {
        // The commit the sources were at, empty outside a git checkout (ADR-0192).
        const ghostnote::update::Build build = ghostnote::update::thisBuild();
        ghostnote::cli::JsonWriter out;
        out.beginObject()
            .field("name", "ghostnote")
            .field("version", ghostnote::core::version())
            .field("commit", build.commit)
            .field("commitTime", build.commitTime)
            .endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << "ghostnote " << ghostnote::core::version() << '\n';
    }
    return ghostnote::cli::kExitOk;
}

// The names a choice of CLI11's (IsMember) allows, from its message
// "--view: x not in {standard,tab,both}"; empty for other messages.
std::vector<std::string> namesInMessage(std::string_view message) {
    constexpr std::string_view kNotIn = " not in {";
    const auto open = message.find(kNotIn);
    const auto close = message.rfind('}');
    std::vector<std::string> names;
    if (open == std::string_view::npos || close == std::string_view::npos || close < open) {
        return names;
    }
    std::string_view set = message.substr(open + kNotIn.size(), close - open - kNotIn.size());
    while (!set.empty()) {
        const auto comma = std::min(set.find(','), set.size());
        names.emplace_back(set.substr(0, comma));
        set.remove_prefix(std::min(comma + 1, set.size()));
    }
    return names;
}

// CLI11 takes "nan" and "inf" for numbers, and its ranges compare with < and >,
// which NaN passes: every option of `command` and its subcommands that takes a
// number with a decimal point refuses what is not finite. Text that is not a
// number at all is left to the option's own type.
void requireFiniteNumbers(CLI::App& command) {
    const CLI::Validator finite(
        [](std::string& value) -> std::string {
            char* end = nullptr;
            const double number = std::strtod(value.c_str(), &end);
            const bool whole = !value.empty() && end == value.c_str() + value.size();
            if (whole && !std::isfinite(number)) {
                return std::format("Value {} is not a finite number", value);
            }
            return {};
        },
        "");
    for (CLI::Option* option : command.get_options()) {
        if (option->get_type_name().find("FLOAT") != std::string::npos) {
            option->check(finite);
        }
    }
    for (CLI::App* sub : command.get_subcommands([](CLI::App*) { return true; })) {
        requireFiniteNumbers(*sub);
    }
}

// What a call the parser refuses says with --json (ADR-0230): the parser's
// message, the help of the command it was calling, and, when it named no
// command, the commands there are.
ghostnote::cli::Failure parseFailure(const CLI::App& app, const CLI::ParseError& error) {
    ghostnote::cli::Failure failure{.message = error.what(), .valid = namesInMessage(error.what())};
    const auto called = app.get_subcommands();
    if (called.empty()) {
        failure.hint = "ghostnote-cli --help lists the commands";
        for (const CLI::App* command : app.get_subcommands({})) {
            failure.valid.push_back(command->get_name());
        }
    } else {
        failure.hint = std::format("ghostnote-cli {} --help shows how it is called",
                                   called.front()->get_name());
    }
    return failure;
}

#ifdef _WIN32
// Output is UTF-8 (as are arguments, through the manifest): a console shows it
// so only at the UTF-8 code page. That code page belongs to the whole console,
// though, and every process in it reads it: a compiler started meanwhile in the
// same console prints in UTF-8 too, and Ninja no longer recognises its header
// lines. So the code page changes only when the output goes to a console, and
// is given back on exit. Output to a pipe or a file is bytes either way.
class Utf8Console {
public:
    Utf8Console() {
        if (!isConsole(STD_OUTPUT_HANDLE) && !isConsole(STD_ERROR_HANDLE)) {
            return;
        }
        previous_ = GetConsoleOutputCP();
        if (previous_ == 0 || previous_ == CP_UTF8 || !SetConsoleOutputCP(CP_UTF8)) {
            previous_ = 0;
        }
    }
    ~Utf8Console() {
        if (previous_ != 0) {
            std::cout.flush();
            std::cerr.flush();
            std::fflush(nullptr);
            SetConsoleOutputCP(previous_);
        }
    }
    Utf8Console(const Utf8Console&) = delete;
    Utf8Console& operator=(const Utf8Console&) = delete;

private:
    // A console answers for its mode; a pipe, a file or NUL does not.
    static bool isConsole(DWORD stream) {
        DWORD mode = 0;
        return GetConsoleMode(GetStdHandle(stream), &mode) != 0;
    }

    UINT previous_ = 0;
};
#endif

} // namespace

int main(int argc, char** argv) {
    using namespace ghostnote::cli;
#ifdef _WIN32
    // Static, so that it gives the code page back on every way out of main.
    static const Utf8Console utf8Console;
#endif

    CLI::App app{"Ghostnote command-line tools (headless)", "ghostnote-cli"};
    auto formatter = std::make_shared<HelpFormatter>();
    formatter->column_width(26);
    formatter->long_option_alignment_ratio(6.f / 26.f);
    formatter->right_column_width(70);
    app.formatter(formatter);
    app.require_subcommand(1);
    app.fallthrough();

    Context context;
    // Read as soon as it is parsed, so that a call refused later in parsing
    // fails as JSON too.
    app.add_flag_callback(
           "--json",
           [&context] {
               context.json = true;
               printFailuresAsJson(true);
           },
           "Print one machine-readable JSON object on stdout, a failure too")
        ->trigger_on_parse();

    app.add_subcommand("version", "Print the Ghostnote version")->callback([&context] {
        context.exitCode = runVersion(context.json);
    });
    addAudioCommands(app, context);
    addChatReplay(app, context);
    addTheoryCommands(app, context);
    registerChordCommands(app, context);
    registerChordFilterCommands(app, context);
    registerChordFingeringCommands(app, context);
    addEditCommands(app, context);
    addMcpCommands(app, context);
    addEffectCommands(app, context);
    addPresetCommands(app, context);
    addMeterCommands(app, context);
    addFileCommands(app, context);
    addReadCommands(app, context);
    addFontCommands(app, context);
    addRenderCommands(app, context);
    addPedalCommands(app, context);
    addUpdateCommands(app, context);
    requireFiniteNumbers(app);

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& error) {
        // --help is a ParseError that succeeds: its text is the answer.
        if (context.json && error.get_exit_code() != 0) {
            return usageError(parseFailure(app, error));
        }
        const int code = app.exit(error);
        return code == 0 ? kExitOk : kExitUsage;
    } catch (const std::exception& error) {
        return fail(error.what());
    }
    return context.exitCode;
}
