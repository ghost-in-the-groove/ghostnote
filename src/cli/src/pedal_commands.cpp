// SPDX-License-Identifier: AGPL-3.0-or-later
// Foot pedals through MIDI (ADR-0199): the inputs connected, and what a
// pedal's messages ask for under a map of triggers, or the macro they move
// and to what value (ADR-0441).
#include <ghostnote/audio/midi_input.hpp>
#include <ghostnote/audio/pedal.hpp>
#include <ghostnote/core/rig.hpp>

#include "common.hpp"
#include "json_writer.hpp"
#include <CLI/CLI.hpp>

#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace ghostnote::cli {

namespace {

int runMidiInputs(bool json) {
    const std::vector<audio::MidiInputInfo> inputs = audio::listMidiInputs();
    if (json) {
        JsonWriter out;
        out.beginObject().key("inputs").beginArray();
        for (const audio::MidiInputInfo& input : inputs) {
            out.beginObject().field("name", input.name).field("id", input.id).endObject();
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    if (inputs.empty()) {
        std::cout << "no MIDI input is connected\n";
    }
    for (const audio::MidiInputInfo& input : inputs) {
        std::cout << std::format("{} ({})\n", input.name, input.id);
    }
    return kExitOk;
}

struct PedalOptions {
    std::vector<std::string> map;      // ACTION=TRIGGER
    std::vector<std::string> macro;    // SLOT=SOURCE
    std::vector<std::string> messages; // hexadecimal bytes, one message each
    double listen = 0.0;               // seconds; 0 for the messages given
    std::string input;                 // the input to listen to; empty for the first
};

// What one message did: the trigger it presses, the action that asks for.
struct Heard {
    audio::MidiMessage message;
    std::optional<audio::PedalTrigger> trigger;
    std::optional<audio::PedalAction> action;
    std::optional<audio::PedalSource> source;
    std::optional<audio::PedalMove> moved;
};

// A value from 0 to 1 to three decimals, as a macro's value is told.
double rounded(double value) {
    return std::round(value * 1000.0) / 1000.0;
}

void report(bool json, const std::vector<Heard>& heard) {
    if (json) {
        JsonWriter out;
        out.beginObject().key("messages").beginArray();
        for (const Heard& one : heard) {
            out.beginObject().field("message", one.message.toString());
            if (one.trigger) {
                out.field("trigger", one.trigger->toString());
            }
            if (one.action) {
                out.field("action", audio::pedalActionName(*one.action));
            }
            if (one.source) {
                out.field("source", one.source->toString());
            }
            if (one.moved) {
                out.field("macro", static_cast<unsigned>(one.moved->slot))
                    .field("value", rounded(one.moved->value));
            }
            out.endObject();
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
        return;
    }
    for (const Heard& one : heard) {
        std::cout << one.message.toString();
        if (one.trigger) {
            std::cout << ": " << one.trigger->toString();
        }
        if (one.action) {
            std::cout << ", " << audio::pedalActionName(*one.action);
        }
        if (one.source) {
            std::cout << (one.trigger ? "; " : ": ") << one.source->toString();
        }
        if (one.moved) {
            std::cout << std::format(", macro {} = {}", one.moved->slot, rounded(one.moved->value));
        }
        std::cout << '\n';
    }
}

// The messages heard from `input` (the first one when empty) for `seconds`.
std::expected<std::vector<audio::MidiMessage>, std::string> listen(const std::string& input,
                                                                   double seconds) {
    std::string id = input;
    if (id.empty()) {
        const std::vector<audio::MidiInputInfo> inputs = audio::listMidiInputs();
        if (inputs.empty()) {
            return std::unexpected(std::string("no MIDI input is connected"));
        }
        id = inputs.front().id;
    }
    audio::MidiInputPort port;
    if (auto opened = port.open(id); !opened) {
        return std::unexpected(opened.error());
    }
    std::vector<audio::MidiMessage> heard;
    std::array<audio::MidiMessage, 64> batch{};
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < until) {
        const std::size_t count = port.read(batch);
        heard.insert(heard.end(), batch.begin(),
                     batch.begin() + static_cast<std::ptrdiff_t>(count));
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const std::size_t count = port.read(batch);
    heard.insert(heard.end(), batch.begin(), batch.begin() + static_cast<std::ptrdiff_t>(count));
    return heard;
}

int runPedal(bool json, const PedalOptions& options) {
    audio::PedalMap map;
    for (const std::string& entry : options.map) {
        const std::size_t equals = entry.find('=');
        const std::string_view text(entry);
        const auto action = audio::pedalActionNamed(text.substr(0, equals));
        const auto trigger = equals == std::string::npos
                                 ? std::nullopt
                                 : audio::PedalTrigger::parse(text.substr(equals + 1));
        if (!action || !trigger) {
            Failure failure{.message = std::format("--map: \"{}\" is not ACTION=TRIGGER", entry),
                            .hint = "a trigger is \"cc <n> ch <c>\", \"note <n> ch <c>\" or "
                                    "\"program <n> ch <c>\", such as play-pause=\"cc 64 ch 1\""};
            if (!action) { // the actions there are
                for (const audio::PedalAction each : audio::kPedalActions) {
                    failure.valid.emplace_back(audio::pedalActionName(each));
                }
            }
            return usageError(failure);
        }
        map.bind(*action, *trigger);
    }
    for (const std::string& entry : options.macro) {
        const std::size_t equals = entry.find('=');
        const std::string_view text(entry);
        unsigned slot = 0;
        const std::string_view head = text.substr(0, equals);
        const auto [end, error] = std::from_chars(head.data(), head.data() + head.size(), slot);
        const auto macro = equals == std::string::npos
                               ? std::nullopt
                               : audio::PedalMacro::parse(text.substr(equals + 1));
        if (head.empty() || error != std::errc{} || end != head.data() + head.size() ||
            slot >= core::kMaxMacros || !macro) {
            return usageError(
                Failure{.message = std::format("--macro: \"{}\" is not SLOT=SOURCE", entry),
                        .hint = std::format("a slot is from 0 to {}, a source \"cc <n> ch <c>\", "
                                            "\"bend ch <c>\" or \"pressure ch <c>\", then perhaps "
                                            "\"from 0 to 100\" (percent at the heel and the toe)",
                                            core::kMaxMacros - 1)});
        }
        map.bindMacro(static_cast<std::uint8_t>(slot), *macro);
    }
    std::vector<audio::MidiMessage> messages;
    if (options.listen > 0.0) {
        auto heard = listen(options.input, options.listen);
        if (!heard) {
            return fail(heard.error());
        }
        messages = *std::move(heard);
    } else {
        for (const std::string& text : options.messages) {
            const auto message = audio::MidiMessage::parse(text);
            if (!message) {
                return usageError(std::format("--messages: \"{}\" is not a MIDI message", text));
            }
            messages.push_back(*message);
        }
    }
    std::vector<Heard> heard;
    heard.reserve(messages.size());
    for (const audio::MidiMessage& message : messages) {
        heard.push_back({.message = message,
                         .trigger = audio::pressOf(message),
                         .action = map.take(message),
                         .source = audio::sourceOf(message),
                         .moved = map.move(message)});
    }
    report(json, heard);
    return kExitOk;
}

} // namespace

void addPedalCommands(CLI::App& app, Context& context) {
    app.add_subcommand("midi-inputs", "List the MIDI inputs connected, for a foot pedal")
        ->callback([&context] { context.exitCode = runMidiInputs(context.json); });

    auto options = std::make_shared<PedalOptions>();
    auto* pedal = app.add_subcommand(
        "pedal", "What a MIDI pedal's messages press, ask for and move: the messages "
                 "given or heard from an input (ADR-0199, ADR-0441)");
    pedal->add_option("--map", options->map,
                      "ACTION=TRIGGER: play-pause, next-page or previous-page, and what presses "
                      "it, such as \"cc 64 ch 1\", \"note 60 ch 10\" or \"program 3 ch 1\"");
    pedal->add_option("--macro", options->macro,
                      "SLOT=SOURCE: a rig's macro 0-7 and what moves it: \"cc 74 ch 1\", "
                      "\"bend ch 1\" or \"pressure ch 1\" [\"from 0 to 100\": its % at heel, toe]");
    auto* given = pedal->add_option("--messages", options->messages,
                                    "MIDI messages in hexadecimal, one per argument: \"B0 40 7F\"");
    auto* listening =
        pedal->add_option("--listen", options->listen, "Seconds to listen to a MIDI input instead")
            ->check(CLI::PositiveNumber);
    pedal
        ->add_option("--input", options->input,
                     "The input to listen to, by its id as midi-inputs lists it (default: "
                     "the first)")
        ->needs(listening);
    given->excludes(listening);
    pedal->callback([&context, options] { context.exitCode = runPedal(context.json, *options); });
}

} // namespace ghostnote::cli
