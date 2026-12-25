// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mcp_commands.hpp"

#include <ghostnote/chat/mcp.hpp>
#include <ghostnote/io/native_format.hpp>

#include "common.hpp"
#include "mcp_relay.hpp"
#include <CLI/CLI.hpp>

#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::cli {
namespace {
struct Options {
    std::string in;
    std::string out;
    std::string requests;
};

class FileHost final : public chat::Host {
public:
    FileHost(core::Song song, std::string output)
        : doc_(std::move(song), 0), output_(std::move(output)) {}
    const core::Song& song() const override { return doc_.song(); }
    steps::StepState stepState() const override {
        steps::StepState state;
        state.fontMetadata = defaultFontMetadata();
        return state;
    }
    bool allow(const chat::ToolRequest& request) const override {
        // Even a step that only reads a file must never open a path from
        // the wire. Only the player can name the output, on the command line.
        return request.kind != chat::Kind::Files ||
               (request.name == "file" && request.action == "save" && !output_.empty());
    }
    void apply(std::unique_ptr<core::Command> change,
               std::span<const steps::MeasureSpan>) override {
        doc_.execute(std::move(change));
    }
    chat::Reply window(std::string_view name, std::string_view args) override {
        if (name == "file" && !output_.empty()) {
            io::saveNative(song(), output_);
            return {"Saved to --out"};
        }
        return Host::window(name, args);
    }

private:
    core::Document doc_;
    std::string output_;
};

int serve(const Options& options) {
    if (options.in.empty()) {
        if (!options.out.empty() || !options.requests.empty()) {
            return usageError("--out and --requests require --in");
        }
        return runMcpRelay();
    }
    if (const auto refused = refusedSongName(options.out)) {
        return usageError(*refused);
    }
    auto song = openSong(options.in);
    if (!song) {
        return fail(song.error());
    }
    FileHost host(std::move(*song), options.out);
    chat::McpServer server(host);
    std::ifstream file;
    if (!options.requests.empty()) {
        file.open(options.requests, std::ios::binary);
        if (!file) {
            return fail("Cannot open the requests file");
        }
    }
    std::istream& input = options.requests.empty() ? std::cin : file;
    // Keep at most one frame plus CR and the terminator. Discard the tail
    // of an overlong line so it can never become a second command.
    std::vector<char> buffer((1U << 20) + 2);
    while (input) {
        input.getline(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        if (input.bad()) {
            return fail("Cannot read MCP requests");
        }
        if (input.gcount() == 0) {
            break;
        }
        auto length = static_cast<std::size_t>(input.gcount());
        const bool oversized = input.fail() && !input.eof();
        if (oversized) {
            input.clear();
            input.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        } else if (!input.eof()) {
            --length;
        }
        if (!oversized && length && buffer[length - 1] == '\r') {
            --length;
        }
        const auto line = server.receive({buffer.data(), length});
        if (!line.empty() && !(std::cout << line << '\n' << std::flush)) {
            return kExitError;
        }
    }
    return kExitOk;
}
} // namespace

void addMcpCommands(CLI::App& app, Context& context) {
    auto* command = app.add_subcommand("mcp", "Serve score tools");
    declareWhenCalled(*command, [command, &context] {
        auto options = std::make_shared<Options>();
        command->add_option("--in", options->in, "Song to open in memory");
        command->add_option("--out", options->out, "Only path allowed for save");
        command->add_option("--requests", options->requests,
                            "Read JSON-RPC lines here instead of stdin");
        command->callback([&context, options] { context.exitCode = serve(*options); });
    });
}
} // namespace ghostnote::cli
