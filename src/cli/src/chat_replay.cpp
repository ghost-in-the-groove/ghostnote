// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_replay.hpp"

#include <ghostnote/chat/acp.hpp>

#include "common.hpp"
#include <CLI/CLI.hpp>

#if __has_include("loop_replay.hpp")
#include "loop_replay.hpp"
#endif

#include <fstream>
#include <iostream>
#include <memory>
#include <string>

namespace ghostnote::cli {
namespace {
struct Replay {
    std::string file;
    std::string session;
    std::string context;
    std::string prompt = "Play";
    bool allow = false;
    bool cancel = false;
    bool loop = false;
};

int replay(const Replay& options, bool json) {
    std::ifstream input(options.file, std::ios::binary);
    if (!input) {
        return fail("Cannot open the recording");
    }
    chat::AcpClient client({"/empty", "ghostnote-cli", "replay", "dummy", options.session, "", {}});
    JsonWriter out;
    out.beginObject().key("trace").beginArray();
    auto print = [&](const chat::AcpBatch& batch) {
        for (const auto& line : batch.lines) {
            if (json) {
                out.raw(line);
            } else {
                std::cout << line << '\n';
            }
        }
        for (const auto& event : batch.events) {
            if (json) {
                out.beginObject()
                    .field("kind", event.kind)
                    .field("text", event.text)
                    .field("id", event.id);
                if (!event.details.empty()) {
                    out.key("details").raw(event.details);
                }
                out.endObject();
            } else {
                std::cout << event.kind << ' ' << event.text << ' ' << event.details << '\n';
            }
        }
    };
    print(client.start());
    // Bound the recording as well as each frame. Stream the text variant;
    // --json returns a single object, as every other subcommand does.
    std::size_t remaining = 8U << 20;
    std::string line;
    while (input.peek() != std::char_traits<char>::eof()) {
        line.clear();
        char ch = 0;
        while (input.get(ch)) {
            if (remaining == 0) {
                return fail("Recording exceeds 8 MiB");
            }
            --remaining;
            if (ch == '\n') {
                break;
            }
            line.push_back(ch);
        }
        auto batch = client.receive(line);
        print(batch);
        for (const auto& event : batch.events) {
            if (event.kind == "ready") {
                print(client.prompt(options.context, options.prompt));
            } else if (event.kind == "permission") {
                print(options.cancel ? client.cancel() : client.answer(event.id, options.allow));
            }
        }
    }
    if (input.bad()) {
        return fail("Cannot read the recording");
    }
    if (json) {
        out.endArray().endObject();
        std::cout << out.text() << '\n';
    }
    return kExitOk;
}
} // namespace

void addChatReplay(CLI::App& app, Context& context) {
    auto* command = app.add_subcommand("chat-replay", "Replay a chat recording");
    command->preparse_callback([command, &context](std::size_t) {
        auto options = std::make_shared<Replay>();
        command->add_option("file", options->file, "Recorded replies, one per line")->required();
        command->add_option("--session", options->session, "Resume or load this session");
        command->add_option("--context", options->context, "The prompt's context block");
        command->add_option("--prompt", options->prompt, "The player's words");
        auto* allow =
            command->add_flag("--allow", options->allow, "Allow each recorded request once");
        command->add_flag("--cancel", options->cancel, "Cancel on the first request")
            ->excludes(allow);
#if __has_include("loop_replay.hpp")
        command->add_flag("--loop", options->loop, "Replay a streamed server reply");
#endif
        command->callback([&context, options] {
#if __has_include("loop_replay.hpp")
            if (options->loop) {
                context.exitCode = replayLoop(options->file, context.json);
                return;
            }
#endif
            context.exitCode = replay(*options, context.json);
        });
    });
}
} // namespace ghostnote::cli
