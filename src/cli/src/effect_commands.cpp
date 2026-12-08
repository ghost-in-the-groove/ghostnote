// SPDX-License-Identifier: AGPL-3.0-or-later
// ghostnote-cli effects [FILE] (ADR-0340): the kinds of mixing effects and
// their parameters, or a song's chains and sends.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include "common.hpp"
#include "json_writer.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <cmath>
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

// A value as the steps take it: a switch on or off, a choice by its name, a
// number with its unit.
std::string valueText(const EffectParameter& parameter, double value) {
    switch (parameter.unit) {
    case ParameterUnit::Switch:
        return value != 0.0 ? "on" : "off";
    case ParameterUnit::Choice:
        return std::string(parameter.choices[static_cast<std::size_t>(value)]);
    case ParameterUnit::Quality:
    case ParameterUnit::Ratio:
        return std::format("{}", value);
    case ParameterUnit::Decibels:
    case ParameterUnit::Percent:
    case ParameterUnit::Hertz:
    case ParameterUnit::Milliseconds:
    case ParameterUnit::Seconds:
        break;
    }
    return std::format("{} {}", value, core::nameOf(parameter.unit));
}

// A parameter's range as text: its choices, on or off, or from min to max.
std::string rangeText(const EffectParameter& parameter) {
    if (parameter.unit == ParameterUnit::Switch) {
        return "on or off";
    }
    if (parameter.unit == ParameterUnit::Choice) {
        std::string text;
        for (const std::string_view choice : parameter.choices) {
            text += std::format("{}{}", text.empty() ? "" : ", ", choice);
        }
        return text;
    }
    if (parameter.unit == ParameterUnit::Quality || parameter.unit == ParameterUnit::Ratio) {
        return std::format("{} to {}", parameter.min, parameter.max);
    }
    return std::format("{} to {} {}", parameter.min, parameter.max, core::nameOf(parameter.unit));
}

// A parameter's range and default as `effects` lists them: "-48 to 24 dB,
// 0", "on or off, off", "none, bell, ...; none".
std::string rangeAndDefault(const EffectParameter& parameter) {
    switch (parameter.unit) {
    case ParameterUnit::Switch:
        return std::format("{}, {}", rangeText(parameter), valueText(parameter, parameter.initial));
    case ParameterUnit::Choice:
        return std::format("{}; {}", rangeText(parameter), valueText(parameter, parameter.initial));
    case ParameterUnit::Decibels:
    case ParameterUnit::Percent:
    case ParameterUnit::Hertz:
    case ParameterUnit::Quality:
    case ParameterUnit::Milliseconds:
    case ParameterUnit::Seconds:
    case ParameterUnit::Ratio:
        break;
    }
    return std::format("{}, {}", rangeText(parameter), parameter.initial);
}

// The name a repeated parameter is listed under: its own after the prefix,
// "band<n>-shape" for "band0-shape".
std::string listedName(const core::RepeatedParameters& repeated, std::string_view name) {
    return std::format("{}<n>-{}", repeated.prefix, name.substr(name.find('-') + 1));
}

// Whether parameter `p` of a kind is one of those it repeats, past the first
// group (listed once, as the first group's).
bool repeatedLater(const core::RepeatedParameters& repeated, std::size_t p) {
    return repeated.count > 0 && p >= repeated.first + repeated.size &&
           p < repeated.first + (repeated.size * repeated.count);
}

bool repeatedAt(const core::RepeatedParameters& repeated, std::size_t p) {
    return repeated.count > 0 && p >= repeated.first &&
           p < repeated.first + (repeated.size * repeated.count);
}

// A number as JSON, a ratio of infinity as "inf" (ADR-0343).
void writeNumber(JsonWriter& out, std::string_view name, double value) {
    if (std::isinf(value)) {
        out.field(name, "inf");
    } else {
        out.field(name, value);
    }
}

void writeParameter(JsonWriter& out, const EffectParameter& parameter, std::string_view name) {
    out.beginObject()
        .field("name", name)
        .field("unit", core::nameOf(parameter.unit))
        .field("min", parameter.min);
    writeNumber(out, "max", parameter.max);
    if (parameter.unit == ParameterUnit::Choice) {
        out.field("default", parameter.choices[static_cast<std::size_t>(parameter.initial)])
            .key("choices")
            .beginArray();
        for (const std::string_view choice : parameter.choices) {
            out.value(choice);
        }
        out.endArray();
    } else {
        out.field("default", parameter.initial);
    }
    out.endObject();
}

// effects: each kind, then each of its parameters' unit, range and default;
// those it repeats once, with how many times.
int runKinds(bool json) {
    JsonWriter out;
    out.beginObject().key("kinds").beginArray();
    for (const core::EffectKind kind : core::enumValues<core::EffectKind>()) {
        const std::span<const EffectParameter> parameters = core::effectParameters(kind);
        const core::RepeatedParameters repeated = core::repeatedParameters(kind);
        if (!json) {
            std::cout << core::nameOf(kind) << '\n';
            std::size_t width = 8;
            for (std::size_t p = 0; p < parameters.size(); ++p) {
                if (!repeatedLater(repeated, p)) {
                    width = std::max(width, repeatedAt(repeated, p)
                                                ? listedName(repeated, parameters[p].name).size()
                                                : parameters[p].name.size());
                }
            }
            for (std::size_t p = 0; p < parameters.size(); ++p) {
                if (repeatedLater(repeated, p)) {
                    continue;
                }
                const EffectParameter& parameter = parameters[p];
                const std::string name = repeatedAt(repeated, p)
                                             ? listedName(repeated, parameter.name)
                                             : std::string(parameter.name);
                std::cout << std::format("  {:<{}} {}\n", name, width, rangeAndDefault(parameter));
            }
            if (repeated.count > 0) {
                std::cout << std::format("  {}<n>: n from 0 to {}\n", repeated.prefix,
                                         repeated.count - 1);
            }
            continue;
        }
        out.beginObject().field("kind", core::nameOf(kind)).key("parameters").beginArray();
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            if (!repeatedAt(repeated, p)) {
                writeParameter(out, parameters[p], parameters[p].name);
            }
        }
        out.endArray();
        if (repeated.count > 0) {
            out.key("repeated")
                .beginObject()
                .field("prefix", repeated.prefix)
                .field("count", repeated.count)
                .key("parameters")
                .beginArray();
            for (std::size_t p = repeated.first; p < repeated.first + repeated.size; ++p) {
                const std::string_view name = parameters[p].name;
                writeParameter(out, parameters[p], name.substr(name.find('-') + 1));
            }
            out.endArray().endObject();
        }
        out.endObject();
    }
    if (json) {
        out.endArray().endObject();
        std::cout << out.text() << '\n';
    }
    return kExitOk;
}

// Whether group `g` of the parameters `effect` repeats holds a value away
// from its default.
bool groupUsed(const Effect& effect, std::span<const EffectParameter> parameters,
               const core::RepeatedParameters& repeated, std::size_t g) {
    const std::size_t first = repeated.first + (g * repeated.size);
    for (std::size_t p = first; p < first + repeated.size; ++p) {
        if (effect.values[p] != parameters[p].initial) {
            return true;
        }
    }
    return false;
}

// A chain as text, an effect a line, from `indent`: its number, its kind and
// the values it does not leave at their defaults; those it repeats by group
// ("band0 shape bell, frequency 250 Hz"); then its changes during the song,
// one a line (ADR-0342).
void printChain(std::span<const Effect> chain, std::string_view indent) {
    for (std::size_t e = 0; e < chain.size(); ++e) {
        const Effect& effect = chain[e];
        std::string line = std::format("{}{} {}", indent, e, core::nameOf(effect.kind));
        const std::span<const EffectParameter> parameters = core::effectParameters(effect.kind);
        const core::RepeatedParameters repeated = core::repeatedParameters(effect.kind);
        bool first = true;
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            if (!repeatedAt(repeated, p) && effect.values[p] != parameters[p].initial) {
                line += std::format("{} {} {}", first ? "" : ",", parameters[p].name,
                                    valueText(parameters[p], effect.values[p]));
                first = false;
            }
        }
        for (std::size_t g = 0; g < repeated.count; ++g) {
            if (!groupUsed(effect, parameters, repeated, g)) {
                continue;
            }
            line += std::format("{} {}{}", first ? "" : ";", repeated.prefix, g);
            first = false;
            bool firstValue = true;
            const std::size_t from = repeated.first + (g * repeated.size);
            for (std::size_t p = from; p < from + repeated.size; ++p) {
                if (effect.values[p] != parameters[p].initial) {
                    const std::string_view name = parameters[p].name;
                    line += std::format("{} {} {}", firstValue ? "" : ",",
                                        name.substr(name.find('-') + 1),
                                        valueText(parameters[p], effect.values[p]));
                    firstValue = false;
                }
            }
        }
        if (effect.bypassed) {
            line += first ? " bypassed" : ", bypassed";
        }
        std::cout << line << '\n';
        for (const core::EffectChange& change : effect.changes) {
            const EffectParameter& parameter = parameters[change.parameter];
            std::cout << std::format(
                "{}  measure {}{}: {} {}{}\n", indent, change.measure,
                change.offset.isZero() ? "" : std::format(" at {}", change.offset.toString()),
                parameter.name, valueText(parameter, change.value),
                change.gradual ? ", gradual" : "");
        }
    }
}

// One value as JSON: a choice by its name, the rest as numbers.
void writeValue(JsonWriter& out, const EffectParameter& parameter, std::string_view name,
                double value) {
    if (parameter.unit == ParameterUnit::Choice) {
        out.field(name, parameter.choices[static_cast<std::size_t>(value)]);
    } else {
        writeNumber(out, name, value);
    }
}

// A chain as JSON: each effect's kind, bypass and every value by name; for
// a kind that repeats parameters, each group with a value off its default
// under its prefix ("bands": [{"band": 0, "shape": "bell", ...}]); its
// changes during the song under "changes", when it has some (ADR-0342).
void writeChain(JsonWriter& out, std::span<const Effect> chain) {
    out.beginArray();
    for (const Effect& effect : chain) {
        out.beginObject()
            .field("kind", core::nameOf(effect.kind))
            .field("bypassed", effect.bypassed)
            .key("values")
            .beginObject();
        const std::span<const EffectParameter> parameters = core::effectParameters(effect.kind);
        const core::RepeatedParameters repeated = core::repeatedParameters(effect.kind);
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            if (!repeatedAt(repeated, p)) {
                writeValue(out, parameters[p], parameters[p].name, effect.values[p]);
            }
        }
        out.endObject();
        if (repeated.count > 0) {
            out.key(std::format("{}s", repeated.prefix)).beginArray();
            for (std::size_t g = 0; g < repeated.count; ++g) {
                if (!groupUsed(effect, parameters, repeated, g)) {
                    continue;
                }
                out.beginObject().field(repeated.prefix, g);
                const std::size_t from = repeated.first + (g * repeated.size);
                for (std::size_t p = from; p < from + repeated.size; ++p) {
                    const std::string_view name = parameters[p].name;
                    writeValue(out, parameters[p], name.substr(name.find('-') + 1),
                               effect.values[p]);
                }
                out.endObject();
            }
            out.endArray();
        }
        if (!effect.changes.empty()) {
            out.key("changes").beginArray();
            for (const core::EffectChange& change : effect.changes) {
                const EffectParameter& parameter = parameters[change.parameter];
                out.beginObject().field("measure", change.measure);
                if (!change.offset.isZero()) {
                    out.field("offset", change.offset.toString());
                }
                out.field("parameter", parameter.name);
                writeValue(out, parameter, "value", change.value);
                out.field("gradual", change.gradual).endObject();
            }
            out.endArray();
        }
        out.endObject();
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
