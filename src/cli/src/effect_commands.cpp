// SPDX-License-Identifier: AGPL-3.0-or-later
// ghostnote-cli effects [FILE] (ADR-0340): the kinds of mixing effects and
// their parameters, or a song's chains and sends.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include "common.hpp"
#include "json_writer.hpp"
#include <CLI/CLI.hpp>

#include <cstddef>
#include <format>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::cli {

namespace {

using core::Effect;
using core::EffectParameter;
using core::ParameterUnit;

// A value as the steps take it: a switch on or off, a number with its unit.
std::string valueText(const EffectParameter& parameter, double value) {
    if (parameter.unit == ParameterUnit::Switch) {
        return value != 0.0 ? "on" : "off";
    }
    return std::format("{} {}", value, core::nameOf(parameter.unit));
}

// effects: each kind, then each of its parameters' unit, range and default.
int runKinds(bool json) {
    JsonWriter out;
    out.beginObject().key("kinds").beginArray();
    for (const core::EffectKind kind : core::enumValues<core::EffectKind>()) {
        const std::span<const EffectParameter> parameters = core::effectParameters(kind);
        if (!json) {
            std::cout << core::nameOf(kind) << '\n';
            for (const EffectParameter& parameter : parameters) {
                if (parameter.unit == ParameterUnit::Switch) {
                    std::cout << std::format("  {:<8} on or off, {}\n", parameter.name,
                                             valueText(parameter, parameter.initial));
                } else {
                    std::cout << std::format("  {:<8} {} to {} {}, {}\n", parameter.name,
                                             parameter.min, parameter.max,
                                             core::nameOf(parameter.unit), parameter.initial);
                }
            }
            continue;
        }
        out.beginObject().field("kind", core::nameOf(kind)).key("parameters").beginArray();
        for (const EffectParameter& parameter : parameters) {
            out.beginObject()
                .field("name", parameter.name)
                .field("unit", core::nameOf(parameter.unit))
                .field("min", parameter.min)
                .field("max", parameter.max)
                .field("default", parameter.initial)
                .endObject();
        }
        out.endArray().endObject();
    }
    if (json) {
        out.endArray().endObject();
        std::cout << out.text() << '\n';
    }
    return kExitOk;
}

// A chain as text, an effect a line, from `indent`: its number, its kind and
// the values it does not leave at their defaults.
void printChain(std::span<const Effect> chain, std::string_view indent) {
    for (std::size_t e = 0; e < chain.size(); ++e) {
        const Effect& effect = chain[e];
        std::string line = std::format("{}{} {}", indent, e, core::nameOf(effect.kind));
        const std::span<const EffectParameter> parameters = core::effectParameters(effect.kind);
        bool first = true;
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            if (effect.values[p] != parameters[p].initial) {
                line += std::format("{} {} {}", first ? "" : ",", parameters[p].name,
                                    valueText(parameters[p], effect.values[p]));
                first = false;
            }
        }
        if (effect.bypassed) {
            line += first ? " bypassed" : ", bypassed";
        }
        std::cout << line << '\n';
    }
}

// A chain as JSON: each effect's kind, bypass and every value by name.
void writeChain(JsonWriter& out, std::span<const Effect> chain) {
    out.beginArray();
    for (const Effect& effect : chain) {
        out.beginObject()
            .field("kind", core::nameOf(effect.kind))
            .field("bypassed", effect.bypassed)
            .key("values")
            .beginObject();
        const std::span<const EffectParameter> parameters = core::effectParameters(effect.kind);
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            out.field(parameters[p].name, effect.values[p]);
        }
        out.endObject().endObject();
    }
    out.endArray();
}

// effects FILE: each track with effects or sends, then each bus's chain.
int runSong(bool json, const std::string& file) {
    const auto opened = openSong(file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    const auto sent = [](const core::TrackSends& sends) {
        return sends != core::TrackSends{};
    };
    JsonWriter out;
    out.beginObject().key("tracks").beginArray();
    bool any = false;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        if (track.effects().empty() && !sent(track.sends())) {
            continue;
        }
        any = true;
        if (!json) {
            std::cout << std::format("track {} {}\n", t, track.name());
            printChain(track.effects(), "  ");
            if (sent(track.sends())) {
                std::cout << std::format("  sends reverb {}, delay {}\n", track.sends().reverb,
                                         track.sends().delay);
            }
            continue;
        }
        out.beginObject().field("track", t).field("name", track.name()).key("effects");
        writeChain(out, track.effects());
        out.key("sends")
            .beginObject()
            .field("reverb", track.sends().reverb)
            .field("delay", track.sends().delay)
            .endObject()
            .endObject();
    }
    out.endArray().key("buses").beginObject();
    for (const core::Bus bus : core::enumValues<core::Bus>()) {
        const std::vector<Effect>& chain = song.effects(core::ChainPlace::ofBus(bus));
        any = any || !chain.empty();
        if (json) {
            out.key(core::nameOf(bus));
            writeChain(out, chain);
        } else if (!chain.empty()) {
            std::cout << core::nameOf(bus) << '\n';
            printChain(chain, "  ");
        }
    }
    if (json) {
        out.endObject().endObject();
        std::cout << out.text() << '\n';
    } else if (!any) {
        std::cout << "no effects and no sends\n";
    }
    return kExitOk;
}

} // namespace

void addEffectCommands(CLI::App& app, Context& context) {
    auto file = std::make_shared<std::string>();
    auto* command = app.add_subcommand(
        "effects", "List the kinds of mixing effects and their parameters, or a song's effects "
                   "and sends");
    command->add_option("file", *file, "A .ghost file or any file import reads");
    command->callback([&context, file] {
        context.exitCode = file->empty() ? runKinds(context.json) : runSong(context.json, *file);
    });
}

} // namespace ghostnote::cli
