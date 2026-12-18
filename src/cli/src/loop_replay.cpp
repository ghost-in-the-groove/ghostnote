// SPDX-License-Identifier: AGPL-3.0-or-later
#include "loop_replay.hpp"

#include <ghostnote/chat/loop.hpp>
#include <ghostnote/files/file_name.hpp>

#include "common.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string_view>

namespace ghostnote::cli {

int replayLoop(const std::string& file, bool json) {
    const auto path = files::pathFromUtf8(file);
    std::error_code error;
    if (std::filesystem::file_size(path, error) > 8U * 1024 * 1024 || error) {
        return fail("Cannot read chat stream or file exceeds 8 MiB");
    }
    std::ifstream input(path);
    if (!input) {
        return fail("Cannot open chat stream");
    }
    chat::LoopOptions options{"http://127.0.0.1:8080/v1/chat/completions", "replay", 8192, {}};
    std::optional<chat::Loop> loop;
    JsonWriter output;
    output.beginObject().key("events").beginArray();
    std::string answer;
    std::size_t requests = 0;
    bool cancelled = false;
    bool done = false;
    bool waiting = false;
    // The lines around an SSE recording stand in for the sender and the
    // player's tool host. Never make a network request or execute a tool.
    auto record = [&](const chat::LoopUpdate& update) {
        if (!update.request.empty()) {
            output.beginObject().key("request").raw(update.request).endObject();
            ++requests;
            done = false;
        }
        if (!update.text.empty()) {
            output.beginObject().field("text", update.text).endObject();
            answer += update.text;
        }
        if (update.call) {
            output.beginObject()
                .field("name", update.call->name)
                .key("arguments")
                .raw(update.call->arguments)
                .endObject();
            waiting = true;
        }
        if (update.done) {
            done = true;
        }
    };
    std::string line;
    while (std::getline(input, line)) {
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        if (line.empty() || line.starts_with(':')) {
            continue;
        }
        if (!loop && line.starts_with("address: ")) {
            options.address = line.substr(9);
            continue;
        }
        if (!loop) {
            loop.emplace(options);
        }
        chat::LoopUpdate update;
        if (line.starts_with("prompt: ") && (requests == 0 || done)) {
            update = loop->start({}, std::string_view(line).substr(8));
        } else if (line == "cancel") {
            loop->cancel();
            cancelled = true;
            break;
        } else if (waiting && line.starts_with("reply: ")) {
            waiting = false;
            update = loop->reply(std::string_view(line).substr(7));
        } else if (!waiting && !done && line.starts_with("data:")) {
            if (requests == 0) {
                auto first = loop->start({}, "Replay");
                if (!first.error.empty()) {
                    return fail(first.error);
                }
                record(first);
            }
            line += '\n';
            update = loop->feed(line);
        } else {
            return fail("Unexpected line in chat stream");
        }
        if (!update.error.empty()) {
            return fail(update.error);
        }
        record(update);
        if (output.text().size() > 16U * 1024 * 1024) {
            return fail("Chat replay exceeds 16 MiB");
        }
    }
    if (input.bad() || !loop) {
        return fail("Cannot read chat stream");
    }
    if (!cancelled && !done) {
        auto last = loop->finish();
        if (!last.done) {
            return fail(last.error.empty() ? "Missing tool reply" : last.error);
        }
        record(last);
    }
    output.endArray()
        .field("answer", answer)
        .field("cancelled", cancelled)
        .field("done", done)
        .field("requests", requests)
        .endObject();
    std::cout << (json ? output.text() : answer) << '\n';
    return kExitOk;
}
} // namespace ghostnote::cli
