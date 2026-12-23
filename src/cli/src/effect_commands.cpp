// SPDX-License-Identifier: AGPL-3.0-or-later
// ghostnote-cli effects [FILE] (ADR-0340): the kinds of mixing effects and
// their parameters, or a song's chains and sends; ghostnote-cli rigs FILE
// (ADR-0410): a song's rigs; ghostnote-cli eq-curve FILE AT ID (ADR-0424):
// an equaliser's response as its view draws it.
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/reverb.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/compressor_curve.hpp>
#include <ghostnote/core/delay_repeats.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/eq_response.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/saturation_curve.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/transient_curve.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/native_format.hpp>

#include "common.hpp"
#include "json_writer.hpp"
#include "rig_library_commands.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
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
    case ParameterUnit::Semitones:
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
    case ParameterUnit::Semitones:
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

// One value as JSON: a choice by its name, the rest as numbers.
void writeValue(JsonWriter& out, const EffectParameter& parameter, std::string_view name,
                double value);

// A kind's macros as `effects` lists them (ADR-0417), one a line: its name
// and each parameter it moves, from where to where.
void printMacros(core::EffectKind kind) {
    const std::span<const EffectParameter> parameters = core::effectParameters(kind);
    for (const core::Macro& macro : core::effectMacros(kind)) {
        std::string moves;
        for (const core::MacroMove& move : macro.moves) {
            const EffectParameter& parameter = parameters[move.parameter];
            moves += std::format("{}{} {} to {}", moves.empty() ? "" : ", ", parameter.name,
                                 valueText(parameter, move.from), valueText(parameter, move.to));
        }
        std::cout << std::format("  macro {}: {}\n", macro.name, moves);
    }
}

// A kind's presets as `effects` lists them (ADR-0430), one a line: its name
// and each value it sets.
void printPresets(core::EffectKind kind) {
    const std::span<const EffectParameter> parameters = core::effectParameters(kind);
    for (const core::EffectPreset& preset : core::effectPresets(kind)) {
        std::string sets;
        for (const core::ParameterValue& set : preset.values) {
            const EffectParameter& parameter = parameters[set.parameter];
            sets += std::format("{}{} {}", sets.empty() ? "" : ", ", parameter.name,
                                valueText(parameter, set.value));
        }
        std::cout << std::format("  preset {}: {}\n", preset.name, sets);
    }
}

// A kind's presets as JSON: each a name and the values it sets by parameter.
void writePresets(JsonWriter& out, core::EffectKind kind) {
    const std::span<const EffectParameter> parameters = core::effectParameters(kind);
    out.key("presets").beginArray();
    for (const core::EffectPreset& preset : core::effectPresets(kind)) {
        out.beginObject().field("name", preset.name).key("values").beginArray();
        for (const core::ParameterValue& set : preset.values) {
            const EffectParameter& parameter = parameters[set.parameter];
            out.beginObject().field("parameter", parameter.name);
            writeValue(out, parameter, "value", set.value);
            out.endObject();
        }
        out.endArray().endObject();
    }
    out.endArray();
}

// The cabinets that come with the program (ADR-0436), one a line: the name a
// song and block-file call it by, its title and how it sounds.
void printBuiltinCabinets() {
    for (const core::BuiltinCabinet& cabinet : core::builtinCabinets()) {
        std::cout << std::format("  built-in {}: {}, {}\n", cabinet.name, cabinet.title,
                                 cabinet.description);
    }
}

// The rigs that come with the program (ADR-0437): the name rig-load calls
// one by, its blocks and its macros.
void printBuiltinRigs() {
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        std::string macros;
        for (const core::RigMacro& macro : each.rig.macros) {
            macros += std::format("{}{}", macros.empty() ? "" : ", ", macro.name);
        }
        std::cout << std::format(
            "built-in rig {}: {}, {} blocks; macros {}; {}; style {}, gain {}\n", each.name,
            each.title, each.rig.blocks.size(), macros, each.description, core::nameOf(each.style),
            core::nameOf(each.gain));
    }
}

void writeBuiltinRigs(JsonWriter& out) {
    out.key("builtinRigs").beginArray();
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        out.beginObject()
            .field("name", each.name)
            .field("title", each.title)
            .field("description", each.description)
            .field("style", core::nameOf(each.style))
            .field("gain", core::nameOf(each.gain))
            .field("blocks", each.rig.blocks.size())
            .key("macros")
            .beginArray();
        for (const core::RigMacro& macro : each.rig.macros) {
            out.beginObject().field("slot", macro.slot).field("name", macro.name).endObject();
        }
        out.endArray().key("snapshots").beginArray();
        for (const core::RigSnapshot& snapshot : each.rig.snapshots) {
            out.beginObject().field("slot", snapshot.slot).field("name", snapshot.name).endObject();
        }
        out.endArray().endObject();
    }
    out.endArray();
}

void writeBuiltinCabinets(JsonWriter& out) {
    out.key("builtin").beginArray();
    for (const core::BuiltinCabinet& cabinet : core::builtinCabinets()) {
        out.beginObject()
            .field("name", cabinet.name)
            .field("title", cabinet.title)
            .field("description", cabinet.description)
            .endObject();
    }
    out.endArray();
}

// A kind's macros as JSON: each a name, what it moves (parameter, from and
// to its values) and, when it only applies to an effect in a state, that
// parameter and value.
void writeMacros(JsonWriter& out, core::EffectKind kind) {
    const std::span<const EffectParameter> parameters = core::effectParameters(kind);
    out.key("macros").beginArray();
    for (const core::Macro& macro : core::effectMacros(kind)) {
        out.beginObject().field("name", macro.name).key("moves").beginArray();
        for (const core::MacroMove& move : macro.moves) {
            const EffectParameter& parameter = parameters[move.parameter];
            out.beginObject().field("parameter", parameter.name);
            writeValue(out, parameter, "from", move.from);
            writeValue(out, parameter, "to", move.to);
            out.endObject();
        }
        out.endArray();
        if (macro.need) {
            const EffectParameter& parameter = parameters[macro.need->parameter];
            out.key("needs").beginObject().field("parameter", parameter.name);
            writeValue(out, parameter, "value", macro.need->value);
            out.field("equal", macro.need->equal).endObject();
        }
        out.endObject();
    }
    out.endArray();
}

// effects: each kind, then each of its parameters' unit, range and default;
// those it repeats once, with how many times; then its macros.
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
            printMacros(kind);
            printPresets(kind);
            if (kind == core::EffectKind::Cabinet) {
                printBuiltinCabinets();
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
        writeMacros(out, kind);
        if (!core::effectPresets(kind).empty()) {
            writePresets(out, kind);
        }
        if (kind == core::EffectKind::Cabinet) {
            writeBuiltinCabinets(out);
        }
        out.endObject();
    }
    if (json) {
        out.endArray();
        writeBuiltinRigs(out);
        out.endObject();
        std::cout << out.text() << '\n';
    } else {
        printBuiltinRigs();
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

// An effect as text: its kind and the values it does not leave at their
// defaults; those it repeats by group ("band0 shape bell, frequency 250 Hz");
// ", bypassed" when it is.
std::string effectText(const Effect& effect) {
    std::string line(core::nameOf(effect.kind));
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
                line +=
                    std::format("{} {} {}", firstValue ? "" : ",", name.substr(name.find('-') + 1),
                                valueText(parameters[p], effect.values[p]));
                firstValue = false;
            }
        }
    }
    if (effect.bypassed) {
        line += first ? " bypassed" : ", bypassed";
    }
    return line;
}

// A chain as text, an effect a line, from `indent`: its number and
// effectText(); then its changes during the song, one a line (ADR-0342).
void printChain(std::span<const Effect> chain, std::string_view indent) {
    for (std::size_t e = 0; e < chain.size(); ++e) {
        const Effect& effect = chain[e];
        std::cout << std::format("{}{} {}\n", indent, e, effectText(effect));
        const std::span<const EffectParameter> parameters = core::effectParameters(effect.kind);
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

// An effect's kind, bypass and every value by name into the object being
// written; for a kind that repeats parameters, each group with a value off
// its default under its prefix ("bands": [{"band": 0, "shape": "bell"}]).
void writeEffectFields(JsonWriter& out, const Effect& effect) {
    out.field("kind", core::nameOf(effect.kind))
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
                writeValue(out, parameters[p], name.substr(name.find('-') + 1), effect.values[p]);
            }
            out.endObject();
        }
        out.endArray();
    }
}

// A chain as JSON: each effect's kind, bypass and every value by name; for
// a kind that repeats parameters, each group with a value off its default
// under its prefix ("bands": [{"band": 0, "shape": "bell", ...}]); its
// changes during the song under "changes", when it has some (ADR-0342); its
// "id" in the chain first (ADR-0415), which stays with it when it moves.
void writeChain(JsonWriter& out, std::span<const Effect> chain) {
    out.beginArray();
    for (const Effect& effect : chain) {
        out.beginObject().field("id", effect.id);
        writeEffectFields(out, effect);
        // Where each macro of its card stands (ADR-0417).
        const core::FaceMacros face = core::faceMacros(effect);
        out.key("macros").beginArray();
        for (std::size_t m = 0; m < face.count; ++m) {
            const core::Macro& macro = core::effectMacros(effect.kind)[face.places[m]];
            out.beginObject()
                .field("name", macro.name)
                .field("position", core::macroPosition(effect, macro))
                .endObject();
        }
        out.endArray();
        const std::span<const EffectParameter> parameters = core::effectParameters(effect.kind);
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

// A track's send changes during the song (ADR-0456): the mix changes of its
// reverb and delay sends, in order.
void forEachSendChange(const core::Track& track, const auto& visit) {
    for (const core::MixChange& change : track.mixChanges()) {
        if (change.parameter == core::MixParameter::ReverbSend) {
            visit("reverb", change);
        } else if (change.parameter == core::MixParameter::DelaySend) {
            visit("delay", change);
        }
    }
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
        const bool moving = core::hasSendChanges(track);
        if (track.effects().empty() && !sent(track.sends()) && !moving) {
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
            forEachSendChange(track, [](std::string_view bus, const core::MixChange& change) {
                std::cout << std::format(
                    "  send change: {} {} at measure {}{}{}\n", bus, change.value, change.measure,
                    change.offset.isZero() ? "" : " + " + change.offset.toString(),
                    change.gradual ? ", gradual" : "");
            });
            continue;
        }
        out.beginObject().field("track", t).field("name", track.name()).key("effects");
        writeChain(out, track.effects());
        out.key("sends")
            .beginObject()
            .field("reverb", track.sends().reverb)
            .field("delay", track.sends().delay);
        if (moving) {
            out.key("changes").beginArray();
            forEachSendChange(track, [&](std::string_view bus, const core::MixChange& change) {
                out.beginObject().field("measure", change.measure);
                if (!change.offset.isZero()) {
                    out.field("offset", change.offset.toString());
                }
                out.field("send", bus)
                    .field("value", change.value)
                    .field("gradual", change.gradual);
                out.endObject();
            });
            out.endArray();
        }
        out.endObject().endObject();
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

// A cable's start as text: input, or a block's identifier.
std::string cableText(const core::RigCable& cable) {
    std::string text = cable.from ? std::format("{}", *cable.from) : std::string("input");
    if (cable.fromPort != 0 || cable.toPort != 0) {
        text += std::format(" (port {} into {})", cable.fromPort, cable.toPort);
    }
    return text;
}

// A rig as text: its identifier and name, then a block a line: its
// identifier and effectText(), the cables written into it, where two sides
// are summed or a mono sound widened before it and its place on the board
// when it has them.
// What the rigs command adds to a rig (ADR-0410, section 12): the costs the
// store holds, the size each of its automatic captures plays and why, and
// what its captures could not do.
struct RigExtras {
    const audio::CostStore* store = nullptr;
    double rate = 48000.0;
    // The song's choices, and the track and rig they are for; none for a rig
    // its track does not play.
    const audio::CaptureChoices* choices = nullptr;
    std::size_t track = 0;
    core::RigId rig = 0;
    std::span<const audio::CaptureSize> sizes{};
    std::optional<audio::RigCost> cost{};
    std::vector<std::string> problems{};
    bool hasCaptures = false;
    // The level into the rig a track plays from the start (ADR-0410, section
    // 12): what its probe found, and, with --clips, what it clipped.
    std::optional<audio::InputLevel> level{};
    std::optional<audio::RigClips> clips{};
    // With --measure, what each block took as a render of the song ran it.
    std::optional<audio::MeasuredRig> measured{};

    [[nodiscard]] const audio::CaptureChoice* choiceOf(core::RigBlockId block) const {
        if (choices == nullptr) {
            return nullptr;
        }
        for (const audio::CaptureChoice& choice : choices->choices) {
            if (choice.track == track && choice.rig == rig && choice.block == block) {
                return &choice;
            }
        }
        return nullptr;
    }
};

std::string_view sizeName(audio::CaptureSize size) noexcept {
    return size == audio::CaptureSize::Full ? "full" : "light";
}

std::string percentText(double share) {
    return std::format("{:.2f} % of a core", share * 100.0);
}

// What the rig at place `r` of track `track` costs and what its captures
// say, for a song whose choices are `choices` (null: none made).
RigExtras extrasOf(const core::Song& song, std::size_t track, std::size_t r, double rate,
                   const audio::CostStore* store, const audio::CaptureChoices* choices) {
    const core::Rig& rig = song.track(track).rigs()[r];
    RigExtras extras{.store = store, .rate = rate};
    if (choices != nullptr && !choices->of(track, r).empty()) {
        extras.choices = choices;
        extras.track = track;
        extras.rig = rig.id;
        extras.sizes = choices->of(track, r);
    }
    extras.hasCaptures = std::ranges::any_of(rig.blocks, [](const core::RigBlock& block) {
        return block.effect.kind == core::EffectKind::Capture;
    });
    if (store != nullptr) {
        extras.cost = audio::predictedCost(rig, rate, *store, extras.sizes);
    }
    if (extras.hasCaptures) {
        // The rig made as the player makes it, to hear what its captures
        // could not do (Rig::problems()).
        const audio::Rig made(rig, rate, false, {}, audio::kindWidth, false,
                              audio::namCaptures().get(), {.sizes = extras.sizes});
        extras.problems = made.problems();
    }
    return extras;
}

// The name of parameter `parameter` of block `block` of `rig`.
std::string_view rigParameterName(const core::Rig& rig, core::RigBlockId block,
                                  std::size_t parameter) {
    const core::RigBlock* held = rig.find(block);
    return held != nullptr ? core::effectParameters(held->effect.kind)[parameter].name
                           : std::string_view();
}

// A rig's macros and snapshots (ADR-0410, section 2), a line each.
void printRigMotion(const core::Rig& rig) {
    for (const core::RigMacro& macro : rig.macros) {
        std::string line = std::format("    macro {} {} {:g}", static_cast<int>(macro.slot),
                                       macro.name, macro.value);
        for (std::size_t t = 0; t < macro.targets.size(); ++t) {
            const core::MacroTarget& target = macro.targets[t];
            line += std::format("{} block {} {} {:g}..{:g}", t == 0 ? ": drives" : ",",
                                target.block, rigParameterName(rig, target.block, target.parameter),
                                target.from, target.to);
        }
        if (!macro.changes.empty()) {
            line += std::format("; {} changes during the song", macro.changes.size());
        }
        std::cout << line << '\n';
    }
    for (const core::RigSnapshot& snapshot : rig.snapshots) {
        std::string line =
            std::format("    snapshot {} {}", static_cast<int>(snapshot.slot), snapshot.name);
        const char* separator = ":";
        for (const core::SnapshotValue& value : snapshot.values) {
            line += std::format("{} block {} {} {:g}", separator, value.block,
                                rigParameterName(rig, value.block, value.parameter), value.value);
            separator = ",";
        }
        for (const core::SnapshotMacro& macro : snapshot.macros) {
            line += std::format("{} macro {} {:g}", separator, static_cast<int>(macro.macro),
                                macro.value);
            separator = ",";
        }
        for (const core::SnapshotSwitch& entry : snapshot.switches) {
            line += std::format("{} block {} {}", separator, entry.block,
                                entry.bypassed ? "bypassed" : "plays");
            separator = ",";
        }
        std::cout << line << '\n';
    }
}

// A list of an effect's or a macro's changes during the song as an array of
// objects: measure, offset in whole notes, value, gradual; `name` the
// parameter's, when it has one.
void writeLaneChanges(JsonWriter& out, std::span<const core::EffectChange> changes,
                      const core::EffectKind* kind) {
    out.beginArray();
    for (const core::EffectChange& change : changes) {
        out.beginObject()
            .field("measure", change.measure)
            .field("offset", change.offset.toString());
        const core::EffectParameter* parameter =
            kind != nullptr ? &core::effectParameters(*kind)[change.parameter] : nullptr;
        if (parameter != nullptr) {
            out.field("parameter", parameter->name);
            if (parameter->unit == core::ParameterUnit::Choice) {
                out.field("value", parameter->choices[static_cast<std::size_t>(change.value)]);
            } else {
                out.field("value", change.value);
            }
        } else {
            out.field("value", change.value);
        }
        out.field("gradual", change.gradual).endObject();
    }
    out.endArray();
}

// A rig's macros and snapshots as "macros" and "snapshots": slots by number,
// blocks by identifier, parameters by name.
void writeRigMotion(JsonWriter& out, const core::Rig& rig) {
    out.key("macros").beginArray();
    for (const core::RigMacro& macro : rig.macros) {
        out.beginObject()
            .field("slot", static_cast<int>(macro.slot))
            .field("name", macro.name)
            .field("value", macro.value)
            .key("targets")
            .beginArray();
        for (const core::MacroTarget& target : macro.targets) {
            out.beginObject()
                .field("block", target.block)
                .field("parameter", rigParameterName(rig, target.block, target.parameter))
                .field("from", target.from)
                .field("to", target.to)
                .endObject();
        }
        out.endArray().key("changes");
        writeLaneChanges(out, macro.changes, nullptr);
        out.endObject();
    }
    out.endArray().key("snapshots").beginArray();
    for (const core::RigSnapshot& snapshot : rig.snapshots) {
        out.beginObject()
            .field("slot", static_cast<int>(snapshot.slot))
            .field("name", snapshot.name)
            .key("values")
            .beginArray();
        for (const core::SnapshotValue& value : snapshot.values) {
            out.beginObject()
                .field("block", value.block)
                .field("parameter", rigParameterName(rig, value.block, value.parameter))
                .field("value", value.value)
                .endObject();
        }
        out.endArray().key("macros").beginArray();
        for (const core::SnapshotMacro& macro : snapshot.macros) {
            out.beginObject()
                .field("macro", static_cast<int>(macro.macro))
                .field("value", macro.value)
                .endObject();
        }
        out.endArray().key("switches").beginArray();
        for (const core::SnapshotSwitch& entry : snapshot.switches) {
            out.beginObject()
                .field("block", entry.block)
                .field("bypassed", entry.bypassed)
                .endObject();
        }
        out.endArray().endObject();
    }
    out.endArray();
}

void printRig(const core::Rig& rig, bool first, const RigExtras& extras = {}) {
    std::cout << std::format("  rig {} {}{}\n", rig.id, rig.name, first ? ", from the start" : "");
    if (rig.blocks.empty()) {
        std::cout << "    no blocks\n";
    }
    const std::vector<audio::BlockWidth> widths = audio::rigWidths(rig, false);
    for (std::size_t b = 0; b < rig.blocks.size(); ++b) {
        const core::RigBlock& block = rig.blocks[b];
        std::string line = std::format("    {} {}", block.id, effectText(block.effect));
        if (!block.from.empty()) {
            line += "; from";
            for (std::size_t c = 0; c < block.from.size(); ++c) {
                line += std::format("{} {}", c == 0 ? "" : ",", cableText(block.from[c]));
            }
        }
        if (widths[b].summed) {
            line += "; two sides summed into it";
        } else if (widths[b].widened) {
            line += "; makes two sides";
        }
        if (block.at) {
            line += std::format("; at {},{}", block.at->x, block.at->y);
        }
        for (const core::RigFollow& follow : block.follows) {
            line += std::format("; {} follows the {}",
                                core::effectParameters(block.effect.kind)[follow.parameter].name,
                                core::nameOf(follow.source));
        }
        if (!block.effect.changes.empty()) {
            line += std::format("; {} changes during the song", block.effect.changes.size());
        }
        if (block.files.empty() && core::blockFiles(block.effect.kind).most > 0) {
            line += "; no file, passes the sound through";
        }
        for (std::size_t f = 0; f < block.files.size(); ++f) {
            const core::Asset& file = *block.files[f];
            line += std::format("{} {} ({}, {})", f == 0 ? "; files" : ",", file.about().name,
                                core::hexOf(file.hash()).substr(0, 12),
                                file.missing() ? std::string("missing")
                                               : std::format("{} bytes", file.bytes().size()));
        }
        if (!block.files.empty() && !core::playsAFile(block)) {
            line += ", passes the sound through";
        }
        if (const audio::CaptureChoice* choice = extras.choiceOf(block.id)) {
            line +=
                std::format("; plays {} ({})", sizeName(choice->size), audio::nameOf(choice->why));
        }
        if (extras.cost && !extras.cost->blocks[b].key.empty()) {
            const auto& share = extras.cost->blocks[b].share;
            line += share ? std::format("; costs {}", percentText(*share)) : "; cost not measured";
        }
        std::cout << line << '\n';
    }
    printRigMotion(rig);
    if (extras.cost) {
        std::cout << std::format("    predicted cost {}{}\n", percentText(extras.cost->share),
                                 extras.cost->unmeasured > 0
                                     ? std::format(", {} not measured", extras.cost->unmeasured)
                                     : std::string());
    }
    if (rig.trim != 0.0 || extras.level) {
        std::string line = "    level into the rig:";
        if (extras.level) {
            line += std::format(
                " the sound measures {:.1f} dB, brought to the reference by {:+.1f} dB;",
                extras.level->measuredDb, 20.0 * std::log10(extras.level->gain));
            if (extras.level->silent) {
                line = "    level into the rig: the sound is silent, nothing to bring to the "
                       "reference;";
            } else if (extras.level->limited) {
                line += " as far as it goes, the reference not reached;";
            }
        }
        std::cout << std::format("{} trim {:+.1f} dB\n", line, rig.trim);
    }
    if (extras.clips) {
        std::string line = std::format("    clips: {} at the input", extras.clips->input);
        for (std::size_t b = 0; b < extras.clips->blocks.size(); ++b) {
            const audio::BlockClips& block = extras.clips->blocks[b];
            const core::EffectKind kind = rig.blocks[b].effect.kind;
            line += std::format(", {} from {} {}", block.over, block.block, core::nameOf(kind));
            if (kind == core::EffectKind::Capture) {
                line += std::format(" ({} into it)", block.captured);
            }
        }
        std::cout << line << '\n';
    }
    if (extras.measured) {
        double total = 0.0;
        std::string blocks;
        for (const audio::MeasuredBlock& block : extras.measured->blocks) {
            total += block.share;
            blocks += std::format("{}{} {} {:.3f} %", blocks.empty() ? "" : ", ", block.id,
                                  core::nameOf(block.kind), block.share * 100.0);
        }
        std::cout << std::format("    measured {}: {}\n", percentText(total), blocks);
    }
    for (const std::string& problem : extras.problems) {
        std::cout << std::format("    problem: {}\n", problem);
    }
}

// What a block's file says of itself, read without preparing it to play
// (ADR-0447): a capture's own words and the sizes it has, or a response's
// format and length; "unreadable", why, when it is not one. Nothing of a file
// that is missing.
void writeFileContents(JsonWriter& out, const core::Asset& file) {
    if (file.missing()) {
        return;
    }
    if (file.kind() == core::AssetKind::Capture) {
        const auto about = audio::describeCapture(file.bytes());
        if (!about) {
            out.field("unreadable", about.error());
            return;
        }
        out.key("capture")
            .beginObject()
            .field("name", about->name)
            .field("modeledBy", about->modeledBy)
            .field("gearType", about->gearType)
            .field("gearMake", about->gearMake)
            .field("gearModel", about->gearModel)
            .field("toneType", about->toneType)
            .field("architecture", about->architecture)
            .field("rate", about->rate)
            .key("sizes")
            .beginArray()
            .value("light");
        if (about->twoSizes) {
            out.value("full");
        }
        out.endArray().endObject();
        return;
    }
    const auto info = audio::wavInfo(std::as_bytes(file.bytes()));
    if (!info) {
        out.field("unreadable", info.error());
        return;
    }
    out.key("response")
        .beginObject()
        .field("rate", info->sampleRate)
        .field("channels", info->channels)
        .field("bits", info->bits)
        .field("frames", info->frames)
        .field("seconds", info->seconds())
        .endObject();
}

// A rig as JSON: its identifier, name, how many paths it runs side by side,
// the identifier its next block gets, and its blocks, each with the cables
// into it as they run ("from": the rig's input as "input", a block by its
// identifier, a port other than 0 as an object), its width over a mono
// sound ("stereo": what it gives has two sides; "summed": two sides summed
// into it, a kind that runs in mono; "widened": a mono sound made two
// sides before it, ADR-0410 section 4) and its place on the board when it
// has one.
void writeRig(JsonWriter& out, const core::Rig& rig, const RigExtras& extras = {}) {
    const std::vector<audio::BlockWidth> widths = audio::rigWidths(rig, false);
    out.beginObject()
        .field("id", rig.id)
        .field("name", rig.name)
        .field("paths", core::rigPaths(rig))
        .field("nextId", rig.nextBlock)
        .key("blocks")
        .beginArray();
    for (std::size_t b = 0; b < rig.blocks.size(); ++b) {
        const core::RigBlock& block = rig.blocks[b];
        out.beginObject().field("id", block.id);
        writeEffectFields(out, block.effect);
        out.key("from").beginArray();
        for (const core::RigCable& cable : core::cablesInto(rig, b)) {
            if (cable.fromPort != 0 || cable.toPort != 0) {
                out.beginObject();
                if (cable.from) {
                    out.field("block", *cable.from);
                }
                out.field("port", cable.fromPort).field("into", cable.toPort).endObject();
            } else if (cable.from) {
                out.value(*cable.from);
            } else {
                out.value("input");
            }
        }
        out.endArray();
        out.field("stereo", widths[b].twoSidesOut)
            .field("summed", widths[b].summed)
            .field("widened", widths[b].widened);
        if (block.at) {
            out.key("at").beginObject().field("x", block.at->x).field("y", block.at->y).endObject();
        }
        if (!block.follows.empty()) {
            // The parameters that follow a score lane, by name (ADR-0427).
            out.key("follows").beginArray();
            const std::span<const core::EffectParameter> parameters =
                core::effectParameters(block.effect.kind);
            for (const core::RigFollow& follow : block.follows) {
                out.beginObject()
                    .field("parameter", parameters[follow.parameter].name)
                    .field("lane", core::nameOf(follow.source))
                    .endObject();
            }
            out.endArray();
        }
        if (!block.effect.changes.empty()) {
            // Its parameters' changes during the song (ADR-0342).
            out.key("changes");
            writeLaneChanges(out, block.effect.changes, &block.effect.kind);
        }
        if (!block.files.empty() || core::blockFiles(block.effect.kind).most > 0) {
            // A kind that plays files lists them, none when it passes the
            // sound through.
            out.key("files").beginArray();
            for (const core::AssetRef& file : block.files) {
                const core::AssetAbout& about = file->about();
                out.beginObject()
                    .field("hash", core::hexOf(file->hash()))
                    .field("kind", core::nameOf(about.kind))
                    .field("type", about.extension)
                    .field("name", about.name)
                    .field("author", about.author)
                    .field("licence", about.licence)
                    .field("missing", file->missing())
                    .field("bytes", file->bytes().size());
                writeFileContents(out, *file);
                out.endObject();
            }
            out.endArray();
        }
        if (const audio::CaptureChoice* choice = extras.choiceOf(block.id)) {
            // The size it plays, and why (ADR-0410, section 12).
            out.key("capture")
                .beginObject()
                .field("quality", core::nameOf(static_cast<core::CaptureQuality>(
                                      block.effect.values[core::CaptureParameter::kQuality])))
                .field("size", sizeName(choice->size))
                .field("why", audio::nameOf(choice->why))
                .endObject();
        }
        if (extras.cost && !extras.cost->blocks[b].key.empty()) {
            out.key("cost");
            if (extras.cost->blocks[b].share) {
                out.number(*extras.cost->blocks[b].share);
            } else {
                out.null();
            }
        }
        out.endObject();
    }
    out.endArray();
    writeRigMotion(out, rig);
    out.field("trim", rig.trim);
    if (extras.level) {
        out.key("level")
            .beginObject()
            .field("measuredDb", extras.level->measuredDb)
            .field("gainDb", 20.0 * std::log10(extras.level->gain))
            .field("limited", extras.level->limited)
            .field("silent", extras.level->silent)
            .endObject();
    }
    if (extras.clips) {
        out.key("clips")
            .beginObject()
            .field("input", extras.clips->input)
            .key("blocks")
            .beginArray();
        for (std::size_t b = 0; b < extras.clips->blocks.size(); ++b) {
            const audio::BlockClips& block = extras.clips->blocks[b];
            out.beginObject().field("id", block.block).field("over", block.over);
            if (rig.blocks[b].effect.kind == core::EffectKind::Capture) {
                out.field("captured", block.captured);
            }
            out.endObject();
        }
        out.endArray().endObject();
    }
    if (extras.measured) {
        double total = 0.0;
        out.key("measured")
            .beginObject()
            .field("frames", extras.measured->frames)
            .field("dropped", extras.measured->dropped)
            .key("blocks")
            .beginArray();
        for (const audio::MeasuredBlock& block : extras.measured->blocks) {
            total += block.share;
            out.beginObject()
                .field("id", block.id)
                .field("kind", core::nameOf(block.kind))
                .field("seconds", block.seconds)
                .field("share", block.share)
                .endObject();
        }
        out.endArray().field("share", total).endObject();
    }
    if (extras.cost) {
        out.key("cost")
            .beginObject()
            .field("share", extras.cost->share)
            .field("unmeasured", extras.cost->unmeasured)
            .endObject();
    }
    if (extras.hasCaptures) {
        out.key("problems").beginArray();
        for (const std::string& problem : extras.problems) {
            out.value(problem);
        }
        out.endArray();
    }
    out.endObject();
}

// Where track `t` changes rig (ADR-0410, section 5), a line each.
void printRigChanges(const core::Song& song, std::size_t t) {
    const core::Track& track = song.track(t);
    for (const core::RigChange& change : track.rigChanges()) {
        const core::Rig* rig = core::findRig(track.rigs(), change.rig);
        const core::RigSnapshot* snapshot =
            rig != nullptr && change.snapshot ? rig->snapshot(*change.snapshot) : nullptr;
        std::cout << std::format(
            "  measure {}{}: rig {} {}{}\n", change.measure,
            change.offset.isZero() ? std::string()
                                   : std::format(" at {}", change.offset.toString()),
            change.rig, rig != nullptr ? rig->name : std::string(),
            snapshot != nullptr
                ? std::format(", snapshot {} {}", static_cast<int>(snapshot->slot), snapshot->name)
                : std::string());
    }
}

// Where track `t` changes rig as "changes": each its measure, its offset in
// whole notes, the rig by identifier and name, and its snapshot slot when it
// names one; and the rigs it plays, those prepared, as "plays".
void writeRigChanges(JsonWriter& out, const core::Song& song, std::size_t t) {
    const core::Track& track = song.track(t);
    out.key("changes").beginArray();
    for (const core::RigChange& change : track.rigChanges()) {
        const core::Rig* rig = core::findRig(track.rigs(), change.rig);
        out.beginObject()
            .field("measure", change.measure)
            .field("offset", change.offset.toString())
            .field("rig", change.rig)
            .field("name", rig != nullptr ? rig->name : std::string());
        if (change.snapshot) {
            out.field("snapshot", static_cast<int>(*change.snapshot));
        }
        out.endObject();
    }
    out.endArray().key("plays").beginArray();
    for (const std::size_t r : core::usedRigs(track.rigs(), track.rigChanges())) {
        out.value(track.rigs()[r].id);
    }
    out.endArray();
}

// rigs's and rig-probe's options (ADR-0410, section 12).
struct RigsOptions {
    std::string file;
    // The file the timings are kept in; none, and no cost is shown.
    std::string costs;
    double rate = 48000.0;
    // The share of one core the song's rigs may take, as a percentage.
    double budget = audio::kRigBudget * 100.0;
    // rig-probe: time again what the file already holds.
    bool again = false;
    // rigs: render the song and count what its rigs clip.
    bool clips = false;
    // rigs: render the song and time each block of the rigs it plays.
    bool measure = false;
};

// Reads the timings `path` keeps; an empty store for a file not there yet.
std::optional<audio::MemoryCostStore> readCosts(const std::string& path, std::string& error) {
    audio::MemoryCostStore store;
    const std::filesystem::path place = files::pathFromUtf8(path);
    if (!std::filesystem::exists(place)) {
        return store;
    }
    std::ifstream in(place, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    if (!in) {
        error = std::format("cannot read {}", path);
        return std::nullopt;
    }
    store.read(text.str());
    return store;
}

// rigs FILE (ADR-0410): each track with rigs, its rigs and their blocks, and
// with --costs what they are predicted to cost and the size each automatic
// capture plays (section 12).
int runRigs(bool json, const RigsOptions& options) {
    const auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    std::optional<audio::MemoryCostStore> store;
    if (!options.costs.empty()) {
        std::string error;
        store = readCosts(options.costs, error);
        if (!store) {
            return fail(error);
        }
    }
    const double budget = options.budget / 100.0;
    const audio::CaptureChoices choices =
        audio::chooseCaptureSizes(song, options.rate, store ? &*store : nullptr, budget, false);
    // The level into each played rig, from what its instrument probes to; and
    // with --clips, what a render of the song makes them clip.
    const audio::Sequence sequence(song);
    const std::vector<std::optional<audio::InputLevel>> levels =
        audio::songInputLevels(song, sequence, *audio::builtinBank());
    std::vector<audio::RigClips> clipped;
    std::vector<audio::OfflineRenderer::RigCosts> timed;
    if (options.clips || options.measure) {
        audio::OfflineRenderer renderer(
            song, sequence,
            {.sampleRate = options.rate, .captures = audio::namCaptures(), .master = false});
        if (options.measure) {
            renderer.measureRigs();
        }
        static_cast<void>(renderer.renderRest());
        clipped = renderer.rigClips();
        timed = renderer.rigCosts();
    }
    const auto extrasFor = [&](const core::Track& track, std::size_t t, std::size_t r) {
        RigExtras extras = extrasOf(song, t, r, options.rate, store ? &*store : nullptr, &choices);
        // The probe is of the track's instrument: each rig it plays takes
        // that level (ADR-0432).
        const std::vector<std::size_t> plays = core::usedRigs(track.rigs(), track.rigChanges());
        if (levels[t] && std::ranges::find(plays, r) != plays.end()) {
            extras.level = levels[t];
        }
        for (const audio::OfflineRenderer::RigCosts& each : timed) {
            if (each.track == t && each.rig == track.rigs()[r].id) {
                extras.measured = each.costs;
            }
        }
        for (const audio::RigClips& each : clipped) {
            if (options.clips && each.track == t && each.rig == track.rigs()[r].id) {
                extras.clips = each;
            }
        }
        return extras;
    };
    JsonWriter out;
    out.beginObject().key("tracks").beginArray();
    bool any = false;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        if (track.rigs().empty()) {
            continue;
        }
        any = true;
        if (!json) {
            std::cout << std::format("track {} {}\n", t, track.name());
            for (std::size_t r = 0; r < track.rigs().size(); ++r) {
                printRig(track.rigs()[r], r == 0, extrasFor(track, t, r));
            }
            printRigChanges(song, t);
            continue;
        }
        out.beginObject().field("track", t).field("name", track.name()).key("rigs").beginArray();
        for (std::size_t r = 0; r < track.rigs().size(); ++r) {
            writeRig(out, track.rigs()[r], extrasFor(track, t, r));
        }
        out.endArray();
        writeRigChanges(out, song, t);
        out.endObject();
    }
    // The song's rigs together, as the player plays them: the sum, the
    // budget, and whether the song fits (ADR-0410, section 12).
    const bool measured = store.has_value() && any;
    if (json) {
        out.endArray();
        if (measured) {
            out.key("costs")
                .beginObject()
                .field("rate", options.rate)
                .field("budget", budget)
                .field("share", choices.share)
                .field("unmeasured", choices.unmeasured)
                .field("fits", choices.fits)
                .endObject();
        }
        out.endObject();
        std::cout << out.text() << '\n';
    } else if (!any) {
        std::cout << "no rigs\n";
    } else if (measured) {
        std::cout << std::format(
            "rigs together {} of {}{}\n", percentText(choices.share), percentText(budget),
            choices.unmeasured > 0 ? std::format(", {} blocks not measured", choices.unmeasured)
                                   : std::string());
        if (!choices.fits) {
            std::cout << std::format(
                "will not fit: even the smallest choices take {}, over the budget of {}\n",
                percentText(choices.share), percentText(budget));
        }
    }
    return kExitOk;
}

// A store that times everything again and keeps the new figures in `inner`.
class FreshCostStore final : public audio::CostStore {
public:
    explicit FreshCostStore(audio::CostStore& inner) : inner_(inner) {}
    [[nodiscard]] std::optional<double> get(std::string_view /*key*/) const override {
        return std::nullopt;
    }
    void put(std::string_view key, double share) override { inner_.put(key, share); }

private:
    audio::CostStore& inner_;
};

// rig-probe FILE --costs PATH (ADR-0410, section 12): times each heavy block
// of the song's rigs the store does not hold, on this machine, and keeps the
// figures in the file.
int runRigProbe(bool json, const RigsOptions& options) {
    const auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    if (options.costs.empty()) {
        return usageError("rig-probe needs --costs FILE, where the timings are kept");
    }
    // The timings are added to their file in place, never written over the song.
    if (const auto refused = refusedOutput(files::pathFromUtf8(options.costs), true,
                                           files::pathFromUtf8(options.file))) {
        return fail(*refused);
    }
    std::string error;
    auto store = readCosts(options.costs, error);
    if (!store) {
        return fail(error);
    }
    const core::Song& song = *opened;
    const auto captures = audio::namCaptures();
    FreshCostStore fresh(*store);
    audio::CostStore& target = options.again ? static_cast<audio::CostStore&>(fresh)
                                             : static_cast<audio::CostStore&>(*store);
    std::vector<std::string> timed;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (const core::Rig& rig : song.track(t).rigs()) {
            for (std::string& key : audio::probeCosts(target, rig, options.rate, captures.get())) {
                if (std::ranges::find(timed, key) == timed.end()) {
                    timed.push_back(std::move(key));
                }
            }
        }
    }
    {
        std::ofstream file(files::pathFromUtf8(options.costs), std::ios::binary | std::ios::trunc);
        file << store->text();
        if (!file) {
            return fail(std::format("cannot write {}", options.costs));
        }
    }
    if (json) {
        JsonWriter out;
        out.beginObject().field("costs", options.costs).field("rate", options.rate);
        out.key("timed").beginArray();
        for (const std::string& key : timed) {
            out.beginObject().field("key", key).field("share", *store->get(key)).endObject();
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
    } else if (timed.empty()) {
        std::cout << "nothing to time: every block is in " << options.costs << " already\n";
    } else {
        for (const std::string& key : timed) {
            std::cout << std::format("{}: {}\n", key, percentText(*store->get(key)));
        }
        std::cout << std::format("{} timed, kept in {}\n", timed.size(), options.costs);
    }
    return kExitOk;
}

// rig-save FILE TRACK RIG OUT (ADR-0414): one rig and the files it plays
// as a rig file.
int runRigSave(bool json, const std::string& file, std::size_t track, core::RigId rig,
               const std::string& out, bool force) {
    const auto opened = openSong(file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    if (track >= song.trackCount()) {
        return usageError(std::format("no track {}; the song has {}", track, song.trackCount()));
    }
    const core::Rig* found = core::findRig(song.track(track).rigs(), rig);
    if (found == nullptr) {
        return usageError(std::format("no rig {} on track {}", rig, track));
    }
    const std::filesystem::path path = files::pathFromUtf8(out);
    if (const auto refused = refusedOutput(path, force, files::pathFromUtf8(file))) {
        return fail(*refused);
    }
    try {
        io::saveRigFile(*found, path);
    } catch (const std::exception& error) {
        return fail(std::format("cannot write {}: {}", out, error.what()));
    }
    const auto bytes = static_cast<std::size_t>(std::filesystem::file_size(path));
    if (json) {
        JsonWriter reply;
        reply.beginObject().field("saved", out).field("rig", found->name).field("bytes", bytes);
        reply.endObject();
        std::cout << reply.text() << '\n';
    } else {
        std::cout << std::format("saved rig {} to {} ({} bytes)\n", found->name, out, bytes);
    }
    return kExitOk;
}

} // namespace

// eq-curve's options.
struct EqCurveOptions {
    std::string file;
    std::string at;
    core::EffectId id = 0;
    std::size_t points = 31;
};

// A chain named as meters names it: master, reverb, delay or a track's number.
std::optional<core::ChainPlace> placeOf(std::string_view text, const core::Song& song) {
    const std::optional<core::ChainPlace> place =
        audio::parseChainPlace(text, audio::ChainSyntax::AllowBareTrack);
    if (!place || (place->track && *place->track >= song.trackCount())) {
        return std::nullopt;
    }
    return place;
}

// eq-curve FILE AT ID: the response of equaliser ID of chain AT, its output
// and auto gain included, at POINTS frequencies from 20 Hz to 20 kHz, as the
// app's view works it out (core::EqCurve), and the auto gain's estimate.
int runEqCurve(bool json, const EqCurveOptions& options) {
    const auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    const std::optional<core::ChainPlace> place = placeOf(options.at, song);
    if (!place) {
        return usageError(
            Failure{.message = std::format("eq-curve: not a chain: {}", options.at),
                    .hint = std::format("master, reverb, delay or a track from 0 to {}",
                                        song.trackCount() == 0 ? 0 : song.trackCount() - 1),
                    .valid = {"master", "reverb", "delay"}});
    }
    const std::vector<Effect>& chain = song.effects(*place);
    const auto found =
        std::ranges::find_if(chain, [&](const Effect& e) { return e.id == options.id; });
    if (found == chain.end() || found->kind != core::EffectKind::Equalizer) {
        std::vector<std::string> ids;
        for (const Effect& e : chain) {
            if (e.kind == core::EffectKind::Equalizer) {
                ids.push_back(std::to_string(e.id));
            }
        }
        return fail(Failure{
            .message = std::format("the chain of {} has no equaliser {}", options.at, options.id),
            .hint = "the identifiers are those effects lists",
            .valid = std::move(ids)});
    }
    constexpr double kRate = 48000.0;
    using EqP = core::EqParameter;
    const std::span<const double> values = found->values;
    std::vector<double> frequencies(options.points);
    core::logFrequencies(core::kEqLowest, core::kEqHighest, frequencies);
    core::EqCurve shown(kRate, frequencies);
    static_cast<void>(shown.take(values));
    const bool autoGainOn = values[EqP::kAutoGain] != 0.0;
    const double autoGain = core::eqAutoGain(values, kRate);
    const double lift = values[EqP::kOutput] + (autoGainOn ? autoGain : 0.0);
    std::size_t bands = 0;
    for (std::size_t b = 0; b < EqP::kBands; ++b) {
        if (core::eqBand(values, b).changesSound()) {
            ++bands;
        }
    }
    const auto dbAt = [&](std::size_t i) {
        return static_cast<double>(shown.bands()[i]) + lift;
    };
    if (!json) {
        std::cout << std::format("eq {} of {}: {} band{} sounding, output {} dB, auto gain {} "
                                 "dB ({})\n",
                                 options.id, options.at, bands, bands == 1 ? "" : "s",
                                 values[EqP::kOutput], std::round(autoGain * 10.0) / 10.0,
                                 autoGainOn ? "on" : "off");
        for (std::size_t i = 0; i < frequencies.size(); ++i) {
            std::cout << std::format("  {:>8.1f} Hz {:>6.1f} dB\n", frequencies[i], dbAt(i));
        }
        return kExitOk;
    }
    JsonWriter out;
    out.beginObject()
        .field("file", options.file)
        .field("at", options.at)
        .field("effect", options.id)
        .field("bands", bands)
        .field("output", values[EqP::kOutput])
        .key("autoGain")
        .beginObject()
        .field("on", autoGainOn)
        .field("db", autoGain)
        .endObject()
        .key("curve")
        .beginArray();
    for (std::size_t i = 0; i < frequencies.size(); ++i) {
        out.beginObject().field("hz", frequencies[i]).field("db", dbAt(i)).endObject();
    }
    out.endArray().endObject();
    std::cout << out.text() << '\n';
    return kExitOk;
}

// compressor-curve FILE AT ID: what compressor ID of chain AT does to a steady
// level, at POINTS levels from -60 dB to 0 dB: the level out, what the curve
// takes off, as the app's view draws it (core::compressorOutput()), and the
// knee, makeup and the ratio's reading.
int runCompressorCurve(bool json, const EqCurveOptions& options) {
    const auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    const std::optional<core::ChainPlace> place = placeOf(options.at, song);
    if (!place) {
        return usageError(
            Failure{.message = std::format("compressor-curve: not a chain: {}", options.at),
                    .hint = std::format("master, reverb, delay or a track from 0 to {}",
                                        song.trackCount() == 0 ? 0 : song.trackCount() - 1),
                    .valid = {"master", "reverb", "delay"}});
    }
    const std::vector<Effect>& chain = song.effects(*place);
    const auto found =
        std::ranges::find_if(chain, [&](const Effect& e) { return e.id == options.id; });
    if (found == chain.end() || found->kind != core::EffectKind::Compressor) {
        std::vector<std::string> ids;
        for (const Effect& e : chain) {
            if (e.kind == core::EffectKind::Compressor) {
                ids.push_back(std::to_string(e.id));
            }
        }
        return fail(Failure{
            .message = std::format("the chain of {} has no compressor {}", options.at, options.id),
            .hint = "the identifiers are those effects lists",
            .valid = std::move(ids)});
    }
    const std::span<const double> values = found->values;
    const core::GainCurve curve = core::compressorGainCurve(values);
    const double makeup = core::compressorMakeup(values);
    const auto levelAt = [&](std::size_t i) {
        return core::CompressorLevels::kLowest +
               ((core::CompressorLevels::kHighest - core::CompressorLevels::kLowest) *
                static_cast<double>(i) / static_cast<double>(options.points - 1));
    };
    if (!json) {
        std::cout << std::format("compressor {} of {}: threshold {} dB, knee {} dB, makeup {} dB\n",
                                 options.id, options.at, curve.threshold, curve.knee,
                                 std::round(makeup * 10.0) / 10.0);
        for (std::size_t i = 0; i < options.points; ++i) {
            std::cout << std::format("  {:>6.1f} dB in {:>6.1f} dB out, {:>5.1f} dB off\n",
                                     levelAt(i), core::compressorOutput(values, levelAt(i)),
                                     curve.reduction(levelAt(i)));
        }
        return kExitOk;
    }
    JsonWriter out;
    out.beginObject()
        .field("file", options.file)
        .field("at", options.at)
        .field("effect", options.id)
        .field("threshold", curve.threshold)
        .field("knee", curve.knee)
        .field("range", curve.range)
        .field("makeup", makeup)
        .key("curve")
        .beginArray();
    for (std::size_t i = 0; i < options.points; ++i) {
        out.beginObject()
            .field("in", levelAt(i))
            .field("out", core::compressorOutput(values, levelAt(i)))
            .field("reduction", curve.reduction(levelAt(i)))
            .endObject();
    }
    out.endArray().endObject();
    std::cout << out.text() << '\n';
    return kExitOk;
}

// transient-curve FILE AT ID [--points N]: what transient shaper ID of chain AT
// asks for, at POINTS differences of the fast follower over the slow one from -10
// dB to +10 dB, as the app's view draws its response (core::transientGainDb()):
// the attack, the sustain, the dead zone's edge and where each is all the way in.
int runTransientCurve(bool json, const EqCurveOptions& options) {
    const auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    const std::optional<core::ChainPlace> place = placeOf(options.at, song);
    if (!place) {
        return usageError(
            Failure{.message = std::format("transient-curve: not a chain: {}", options.at),
                    .hint = std::format("master, reverb, delay or a track from 0 to {}",
                                        song.trackCount() == 0 ? 0 : song.trackCount() - 1),
                    .valid = {"master", "reverb", "delay"}});
    }
    const std::vector<Effect>& chain = song.effects(*place);
    const auto found =
        std::ranges::find_if(chain, [&](const Effect& e) { return e.id == options.id; });
    if (found == chain.end() || found->kind != core::EffectKind::TransientShaper) {
        std::vector<std::string> ids;
        for (const Effect& e : chain) {
            if (e.kind == core::EffectKind::TransientShaper) {
                ids.push_back(std::to_string(e.id));
            }
        }
        return fail(Failure{.message = std::format("the chain of {} has no transient shaper {}",
                                                   options.at, options.id),
                            .hint = "the identifiers are those effects lists",
                            .valid = std::move(ids)});
    }
    using Shaper = core::TransientShaperParameter;
    const double attack = found->values[Shaper::kAttack];
    const double sustain = found->values[Shaper::kSustain];
    constexpr double kRange = 10.0;
    const auto differenceAt = [&](std::size_t i) {
        return -kRange +
               (2.0 * kRange * static_cast<double>(i) / static_cast<double>(options.points - 1));
    };
    if (!json) {
        std::cout << std::format(
            "transient shaper {} of {}: attack {} dB (all the way in at {} dB), sustain {} dB "
            "(at {} dB), dead zone +-{} dB\n",
            options.id, options.at, attack, core::kTransientAttackFullDb, sustain,
            core::kTransientSustainFullDb, core::kTransientDeadDb);
        for (std::size_t i = 0; i < options.points; ++i) {
            std::cout << std::format("  {:>6.1f} dB apart {:>6.2f} dB gain\n", differenceAt(i),
                                     core::transientGainDb(differenceAt(i), attack, sustain));
        }
        return kExitOk;
    }
    JsonWriter out;
    out.beginObject()
        .field("file", options.file)
        .field("at", options.at)
        .field("effect", options.id)
        .field("attack", attack)
        .field("sustain", sustain)
        .field("deadZone", core::kTransientDeadDb)
        .field("attackFull", core::kTransientAttackFullDb)
        .field("sustainFull", core::kTransientSustainFullDb)
        .key("curve")
        .beginArray();
    for (std::size_t i = 0; i < options.points; ++i) {
        out.beginObject()
            .field("difference", differenceAt(i))
            .field("gain", core::transientGainDb(differenceAt(i), attack, sustain))
            .endObject();
    }
    out.endArray().endObject();
    std::cout << out.text() << '\n';
    return kExitOk;
}

// saturation-curve's options.
struct SaturationCurveOptions {
    std::string file;
    std::string at;
    core::EffectId id = 0;
    std::size_t points = 13;
    std::string band = "mid";
    double level = -12.0;
};

// saturation-curve FILE AT ID [--band low|mid|high] [--points N] [--level DB]:
// what saturation ID of chain AT does to a steady sample, at POINTS inputs from
// -1 to 1, and the harmonics of a sine at LEVEL dB, as the app's view draws
// them (core::saturationShape() and core::saturationHarmonics()): the band's
// style, drive, knee and makeup, and whether more than the curve shapes the
// sound.
int runSaturationCurve(bool json, const SaturationCurveOptions& options) {
    const auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    const std::optional<core::ChainPlace> place = placeOf(options.at, song);
    if (!place) {
        return usageError(
            Failure{.message = std::format("saturation-curve: not a chain: {}", options.at),
                    .hint = std::format("master, reverb, delay or a track from 0 to {}",
                                        song.trackCount() == 0 ? 0 : song.trackCount() - 1),
                    .valid = {"master", "reverb", "delay"}});
    }
    const std::vector<Effect>& chain = song.effects(*place);
    const auto found =
        std::ranges::find_if(chain, [&](const Effect& e) { return e.id == options.id; });
    if (found == chain.end() || found->kind != core::EffectKind::Saturation) {
        std::vector<std::string> ids;
        for (const Effect& e : chain) {
            if (e.kind == core::EffectKind::Saturation) {
                ids.push_back(std::to_string(e.id));
            }
        }
        return fail(Failure{
            .message = std::format("the chain of {} has no saturation {}", options.at, options.id),
            .hint = "the identifiers are those effects lists",
            .valid = std::move(ids)});
    }
    const std::span<const double> values = found->values;
    const auto band = options.band == "low"    ? core::SaturationBand::Low
                      : options.band == "high" ? core::SaturationBand::High
                                               : core::SaturationBand::Mid;
    const std::size_t bands = core::saturationBands(values);
    const core::SaturationShape shape = core::saturationShape(values, band);
    const double knee = core::saturationKnee(shape);
    const bool heard = core::saturationBandHeard(values, band);
    const bool filtered = core::saturationFiltered(values, band);
    const auto style = std::string(core::nameOf(shape.style));
    const double drive = values[core::saturationDriveParameter(band)];
    const std::array<float, core::kSaturationHarmonics> harmonics =
        core::saturationHarmonics(shape, options.level);
    const auto inputAt = [&](std::size_t i) {
        return core::SaturationInputs::kLowest +
               ((core::SaturationInputs::kHighest - core::SaturationInputs::kLowest) *
                static_cast<double>(i) / static_cast<double>(options.points - 1));
    };
    const auto shown = [](double value) {
        return std::round(value * 100.0) / 100.0;
    };
    if (!json) {
        std::cout << std::format(
            "saturation {} of {}: {} band{}, {}, drive {} dB, knee {} dB, makeup {}, mix {} "
            "%{}{}\n",
            options.id, options.at, options.band, bands == 1 ? " (the whole sound)" : "", style,
            drive, shown(knee), shown(shape.makeup), shown(shape.mix * 100.0),
            heard ? "" : ", not heard", filtered ? ", more than the curve shapes it" : "");
        for (std::size_t i = 0; i < options.points; ++i) {
            std::cout << std::format("  {:>6.3f} in {:>7.3f} out\n", inputAt(i),
                                     shape.at(inputAt(i)));
        }
        std::cout << std::format("harmonics of a sine at {} dB:", options.level);
        for (std::size_t n = 0; n < harmonics.size(); ++n) {
            std::cout << std::format("{} {} {:.1f}", n == 0 ? "" : ",", n + 1,
                                     static_cast<double>(harmonics[n]));
        }
        std::cout << " dB\n";
        return kExitOk;
    }
    JsonWriter out;
    out.beginObject()
        .field("file", options.file)
        .field("at", options.at)
        .field("effect", options.id)
        .field("band", options.band)
        .field("bands", bands)
        .field("heard", heard)
        .field("filtered", filtered)
        .field("style", style)
        .field("drive", drive)
        .field("knee", knee)
        .field("makeup", shape.makeup)
        .field("mix", shape.mix * 100.0)
        .field("output", shape.output)
        .key("curve")
        .beginArray();
    for (std::size_t i = 0; i < options.points; ++i) {
        out.beginObject().field("in", inputAt(i)).field("out", shape.at(inputAt(i))).endObject();
    }
    out.endArray().field("level", options.level).key("harmonics").beginArray();
    for (std::size_t n = 0; n < harmonics.size(); ++n) {
        out.beginObject()
            .field("n", n + 1)
            .field("level", static_cast<double>(harmonics[n]))
            .endObject();
    }
    out.endArray().endObject();
    std::cout << out.text() << '\n';
    return kExitOk;
}

// The options of reverb-decay and delay-repeats.
struct TimeCurveOptions {
    std::string file;
    std::string at;
    core::EffectId id = 0;
    std::size_t points = 13;
    std::size_t measure = 0;
};

// The effect ID of kind `kind` in chain AT of FILE, and the seconds a whole
// note lasts in measure MEASURE, handed to `body`; the failure told otherwise.
template <typename Body>
int withEffectOfKind(std::string_view command, const TimeCurveOptions& options,
                     core::EffectKind kind, Body&& body) {
    const auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    const std::optional<core::ChainPlace> place = placeOf(options.at, song);
    if (!place) {
        return usageError(
            Failure{.message = std::format("{}: not a chain: {}", command, options.at),
                    .hint = std::format("master, reverb, delay or a track from 0 to {}",
                                        song.trackCount() == 0 ? 0 : song.trackCount() - 1),
                    .valid = {"master", "reverb", "delay"}});
    }
    const std::vector<Effect>& chain = song.effects(*place);
    const auto found = std::ranges::find_if(
        chain, [&](const Effect& e) { return e.id == options.id && e.kind == kind; });
    if (found == chain.end()) {
        std::vector<std::string> ids;
        for (const Effect& e : chain) {
            if (e.kind == kind) {
                ids.push_back(std::to_string(e.id));
            }
        }
        return fail(Failure{.message = std::format("the chain of {} has no {} {}", options.at,
                                                   core::nameOf(kind), options.id),
                            .hint = "the identifiers are those effects lists",
                            .valid = std::move(ids)});
    }
    double secondsPerWhole = 2.0;
    if (song.measureCount() > 0) {
        secondsPerWhole = song.tempoAt(std::min(options.measure, song.measureCount() - 1))
                              .secondsFor(core::Fraction(1));
    }
    return body(*found, secondsPerWhole);
}

// reverb-decay FILE AT ID [--points N] [--measure M]: the seconds reverb ID of
// chain AT takes to fall 60 dB at POINTS frequencies from 20 Hz to 20 kHz, as
// the app's view draws them (audio::reverbDecayCurve()), the decays and
// crossovers that make them, the pre-delay at the tempo of measure M, and the
// decay at the bands the tail's lines are drawn for.
int runReverbDecay(bool json, const TimeCurveOptions& options) {
    return withEffectOfKind(
        "reverb-decay", options, core::EffectKind::Reverb,
        [&](const Effect& effect, double secondsPerWhole) {
            using RevP = core::ReverbParameter;
            constexpr double kRate = 48000.0;
            constexpr std::array<double, 3> kBands{100.0, 1000.0, 8000.0};
            const std::span<const double> values = effect.values;
            std::vector<double> frequencies(options.points);
            for (std::size_t i = 0; i < options.points; ++i) {
                frequencies[i] =
                    20.0 * std::pow(1000.0, static_cast<double>(i) /
                                                static_cast<double>(options.points - 1));
            }
            std::vector<double> seconds(options.points);
            audio::reverbDecayCurve(effect, kRate, frequencies, seconds);
            std::array<double, 3> bands{};
            audio::reverbDecayCurve(effect, kRate, kBands, bands);
            const double preDelay = audio::reverbPreDelay(effect, secondsPerWhole);
            const auto type =
                std::string(core::nameOf(static_cast<core::ReverbType>(values[RevP::kType])));
            if (!json) {
                std::cout << std::format(
                    "reverb {} of {}: {}, decay {} s, lows {} %, highs {} %, crossovers {} Hz and "
                    "{} Hz, pre-delay {:.1f} ms\n",
                    options.id, options.at, type, values[RevP::kDecay], values[RevP::kLowDecay],
                    values[RevP::kHighDecay], values[RevP::kLowCrossover],
                    values[RevP::kHighCrossover], preDelay * 1000.0);
                for (std::size_t i = 0; i < options.points; ++i) {
                    std::cout << std::format("  {:>8.1f} Hz {:>7.3f} s\n", frequencies[i],
                                             seconds[i]);
                }
                return kExitOk;
            }
            JsonWriter out;
            out.beginObject()
                .field("file", options.file)
                .field("at", options.at)
                .field("effect", options.id)
                .field("type", type)
                .field("space", values[RevP::kSpace])
                .field("decay", values[RevP::kDecay])
                .field("lowDecay", values[RevP::kLowDecay])
                .field("highDecay", values[RevP::kHighDecay])
                .field("lowCrossover", values[RevP::kLowCrossover])
                .field("highCrossover", values[RevP::kHighCrossover])
                .field("preDelay", preDelay)
                .field("sampleRate", kRate)
                .key("curve")
                .beginArray();
            for (std::size_t i = 0; i < options.points; ++i) {
                out.beginObject()
                    .field("hz", frequencies[i])
                    .field("seconds", seconds[i])
                    .endObject();
            }
            out.endArray().key("bands").beginArray();
            for (std::size_t i = 0; i < kBands.size(); ++i) {
                out.beginObject().field("hz", kBands[i]).field("seconds", bands[i]).endObject();
            }
            out.endArray().endObject();
            std::cout << out.text() << '\n';
            return kExitOk;
        });
}

// delay-repeats FILE AT ID [--measure M]: the repeats of delay ID of chain AT
// for a sound going in at the middle, at the tempo of measure M, as the app's
// view draws them (core::DelayRepeats): when each comes, its level at the
// middle, the highs and the lows after the cuts, and its side.
int runDelayRepeats(bool json, const TimeCurveOptions& options) {
    return withEffectOfKind(
        "delay-repeats", options, core::EffectKind::Delay,
        [&](const Effect& effect, double secondsPerWhole) {
            using DelP = core::DelayParameter;
            const std::span<const double> values = effect.values;
            core::DelayRepeats repeats;
            repeats.take(values, secondsPerWhole);
            const auto mode =
                std::string(core::nameOf(static_cast<core::DelayMode>(values[DelP::kMode])));
            if (!json) {
                std::cout << std::format("delay {} of {}: every {:.1f} ms, feedback {} %, {}\n",
                                         options.id, options.at, repeats.seconds() * 1000.0,
                                         values[DelP::kFeedback], mode);
                std::size_t n = 0;
                for (const core::DelayRepeat& repeat : repeats.repeats()) {
                    std::cout << std::format(
                        "  {:>2} {:>8.1f} ms {:>7.1f} dB (highs {:.1f}, lows "
                        "{:.1f}){}\n",
                        ++n, repeat.seconds * 1000.0, repeat.levelDb, repeat.highsDb, repeat.lowsDb,
                        repeats.pingPong() ? (repeat.right ? " right" : " left") : "");
                }
                return kExitOk;
            }
            JsonWriter out;
            out.beginObject()
                .field("file", options.file)
                .field("at", options.at)
                .field("effect", options.id)
                .field("measure", options.measure)
                .field("time", repeats.seconds())
                .field("feedback", values[DelP::kFeedback])
                .field("mode", mode)
                .field("lowCut", values[DelP::kLowCut])
                .field("highCut", values[DelP::kHighCut])
                .key("repeats")
                .beginArray();
            std::size_t n = 0;
            for (const core::DelayRepeat& repeat : repeats.repeats()) {
                out.beginObject()
                    .field("n", ++n)
                    .field("seconds", repeat.seconds)
                    .field("level", repeat.levelDb)
                    .field("highs", repeat.highsDb)
                    .field("lows", repeat.lowsDb)
                    .field("side", repeat.right ? "right" : "left")
                    .endObject();
            }
            out.endArray().endObject();
            std::cout << out.text() << '\n';
            return kExitOk;
        });
}

void addEffectCommands(CLI::App& app, Context& context) {
    auto file = std::make_shared<std::string>();
    auto* command = app.add_subcommand(
        "effects", "List the kinds of mixing effects and their parameters, or a song's effects "
                   "and sends");
    command->preparse_callback(
        [command, file, attached = std::make_shared<bool>(false)](std::size_t) {
            if (*attached) {
                return;
            }
            *attached = true;
            command->add_option("file", *file, "A .ghost file or any file import reads");
        });
    command->callback([&context, file] {
        context.exitCode = file->empty() ? runKinds(context.json) : runSong(context.json, *file);
    });

    const auto addRigCosts = [](CLI::App& rigCommand, RigsOptions& options, bool withBudget) {
        // rigs may list the player's library instead of a song's rigs.
        rigCommand.add_option("file", options.file, "A .ghost file or any file import reads")
            ->required(!withBudget);
        rigCommand.add_option("--costs", options.costs,
                              "The file the timings of rig-probe are kept in: shows the predicted "
                              "costs and the size each automatic capture plays");
        rigCommand.add_option("--rate", options.rate, "The song's sample rate in Hz (48000)")
            ->check(CLI::Range(8000.0, 384000.0));
        if (withBudget) {
            rigCommand
                .add_option("--budget", options.budget,
                            "The share of one core the rigs may take, in percent (50)")
                ->check(CLI::Range(0.01, 800.0));
            rigCommand.add_flag("--clips", options.clips,
                                "Render the song and count the samples its rigs clip, "
                                "block by block");
            rigCommand.add_flag("--measure", options.measure,
                                "Render the song and time each block of the rigs it plays: "
                                "its share of a core, as the audio thread measures it");
        }
    };
    auto rigsOptions = std::make_shared<RigsOptions>();
    auto libraryOptions = std::make_shared<RigLibraryOptions>();
    auto* rigs = app.add_subcommand(
        "rigs", "List a song's rigs: their blocks and cables, or with --library the player's own");
    rigs->preparse_callback([rigs, rigsOptions, libraryOptions, addRigCosts,
                             attached = std::make_shared<bool>(false)](std::size_t) {
        if (*attached) {
            return;
        }
        *attached = true;
        addRigCosts(*rigs, *rigsOptions, true);
        addRigLibraryOptions(*rigs, *libraryOptions);
    });
    rigs->callback([&context, rigsOptions, libraryOptions] {
        if (!libraryOptions->folder.empty()) {
            context.exitCode = rigsOptions->file.empty()
                                   ? runRigLibrary(context.json, *libraryOptions)
                                   : usageError("rigs takes a file or --library, not both");
        } else if (rigsOptions->file.empty()) {
            context.exitCode = usageError("rigs takes a .ghost file, or --library FOLDER");
        } else {
            context.exitCode = runRigs(context.json, *rigsOptions);
        }
    });

    auto probeOptions = std::make_shared<RigsOptions>();
    auto* rigProbe =
        app.add_subcommand("rig-probe", "Time the heavy blocks of a song's rigs on this machine");
    rigProbe->preparse_callback([rigProbe, probeOptions, addRigCosts,
                                 attached = std::make_shared<bool>(false)](std::size_t) {
        if (*attached) {
            return;
        }
        *attached = true;
        addRigCosts(*rigProbe, *probeOptions, false);
        rigProbe->add_flag("--again", probeOptions->again,
                           "Time again what the file already holds");
    });
    rigProbe->callback(
        [&context, probeOptions] { context.exitCode = runRigProbe(context.json, *probeOptions); });

    auto curve = std::make_shared<EqCurveOptions>();
    auto* eqCurve = app.add_subcommand("eq-curve", "An equaliser's response");
    eqCurve->preparse_callback([eqCurve, curve,
                                attached = std::make_shared<bool>(false)](std::size_t) {
        if (*attached) {
            return;
        }
        *attached = true;
        addSongFile(*eqCurve, curve->file);
        eqCurve->add_option("at", curve->at, "Its chain: master, reverb, delay or a track's number")
            ->required();
        eqCurve->add_option("effect", curve->id, "Its identifier, as effects lists it")->required();
        eqCurve->add_option("--points", curve->points, "Frequencies from 20 Hz to 20 kHz (31)")
            ->check(CLI::Range(2, 2000));
    });
    eqCurve->callback([&context, curve] { context.exitCode = runEqCurve(context.json, *curve); });

    auto compressorCurve = std::make_shared<EqCurveOptions>();
    compressorCurve->points = 13;
    auto* compressorCurveCommand = app.add_subcommand("compressor-curve", "A compressor's curve");
    compressorCurveCommand->preparse_callback(
        [compressorCurveCommand, compressorCurve,
         attached = std::make_shared<bool>(false)](std::size_t) {
            if (*attached) {
                return;
            }
            *attached = true;
            addSongFile(*compressorCurveCommand, compressorCurve->file);
            compressorCurveCommand
                ->add_option("at", compressorCurve->at,
                             "Its chain: master, reverb, delay or a track's number")
                ->required();
            compressorCurveCommand
                ->add_option("effect", compressorCurve->id, "Its identifier, as effects lists it")
                ->required();
            compressorCurveCommand
                ->add_option("--points", compressorCurve->points, "Levels from -60 dB to 0 dB (13)")
                ->check(CLI::Range(2, 2000));
        });
    compressorCurveCommand->callback([&context, compressorCurve] {
        context.exitCode = runCompressorCurve(context.json, *compressorCurve);
    });

    auto transientCurve = std::make_shared<EqCurveOptions>();
    transientCurve->points = 41;
    auto* transientCurveCommand = app.add_subcommand("transient-curve", "A shaper's response");
    transientCurveCommand->preparse_callback([transientCurveCommand, transientCurve,
                                              attached =
                                                  std::make_shared<bool>(false)](std::size_t) {
        if (*attached) {
            return;
        }
        *attached = true;
        addSongFile(*transientCurveCommand, transientCurve->file);
        transientCurveCommand
            ->add_option("at", transientCurve->at,
                         "Its chain: master, reverb, delay or a track's number")
            ->required();
        transientCurveCommand
            ->add_option("effect", transientCurve->id, "Its identifier, as effects lists it")
            ->required();
        transientCurveCommand
            ->add_option("--points", transientCurve->points, "Differences from -10 to 10 dB (41)")
            ->check(CLI::Range(2, 2000));
    });
    transientCurveCommand->callback([&context, transientCurve] {
        context.exitCode = runTransientCurve(context.json, *transientCurve);
    });

    auto saturationCurve = std::make_shared<SaturationCurveOptions>();
    auto* saturationCurveCommand =
        app.add_subcommand("saturation-curve", "A saturation's curve and harmonics");
    saturationCurveCommand->preparse_callback(
        [saturationCurveCommand, saturationCurve,
         attached = std::make_shared<bool>(false)](std::size_t) {
            if (*attached) {
                return;
            }
            *attached = true;
            addSongFile(*saturationCurveCommand, saturationCurve->file);
            saturationCurveCommand
                ->add_option("at", saturationCurve->at,
                             "Its chain: master, reverb, delay or a track's number")
                ->required();
            saturationCurveCommand
                ->add_option("effect", saturationCurve->id, "Its identifier, as effects lists it")
                ->required();
            saturationCurveCommand
                ->add_option("--points", saturationCurve->points, "Inputs from -1 to 1 (13)")
                ->check(CLI::Range(2, 2000));
            saturationCurveCommand
                ->add_option("--band", saturationCurve->band,
                             "The band whose curve to print (mid: the whole sound with one band)")
                ->check(CLI::IsMember({"low", "mid", "high"}));
            saturationCurveCommand
                ->add_option("--level", saturationCurve->level,
                             "The level of the sine whose harmonics to print, in dB (-12)")
                ->check(CLI::Range(-60.0, 12.0));
        });
    saturationCurveCommand->callback([&context, saturationCurve] {
        context.exitCode = runSaturationCurve(context.json, *saturationCurve);
    });

    for (const std::string_view name : {"reverb-decay", "delay-repeats"}) {
        auto timeCurve = std::make_shared<TimeCurveOptions>();
        const bool reverb = name == "reverb-decay";
        auto* curveCommand = app.add_subcommand(
            std::string(name), reverb ? "A reverb's decay by frequency" : "A delay's repeats");
        curveCommand->preparse_callback([curveCommand, timeCurve, reverb,
                                         attached = std::make_shared<bool>(false)](std::size_t) {
            if (*attached) {
                return;
            }
            *attached = true;
            addSongFile(*curveCommand, timeCurve->file);
            curveCommand
                ->add_option("at", timeCurve->at,
                             "Its chain: master, reverb, delay or a track's number")
                ->required();
            curveCommand->add_option("effect", timeCurve->id, "Its identifier, as effects lists it")
                ->required();
            curveCommand->add_option("--measure", timeCurve->measure,
                                     "The measure whose tempo a note value follows (0)");
            if (reverb) {
                curveCommand
                    ->add_option("--points", timeCurve->points,
                                 "Frequencies from 20 Hz to 20 kHz (13)")
                    ->check(CLI::Range(2, 2000));
            }
        });
        curveCommand->callback([&context, timeCurve, reverb] {
            context.exitCode = reverb ? runReverbDecay(context.json, *timeCurve)
                                      : runDelayRepeats(context.json, *timeCurve);
        });
    }

    struct RigSave {
        std::string file;
        std::size_t track = 0;
        core::RigId rig = 0;
        std::string out;
        bool force = false;
    };
    auto save = std::make_shared<RigSave>();
    auto* rigSave = app.add_subcommand(
        "rig-save", "Save one of a track's rigs, with the files it plays, as a rig file");
    rigSave->preparse_callback([rigSave, save,
                                attached = std::make_shared<bool>(false)](std::size_t) {
        if (*attached) {
            return;
        }
        *attached = true;
        rigSave->add_option("file", save->file, "A .ghost file or any file import reads")
            ->required();
        rigSave->add_option("track", save->track, "The track, counted from 0")->required();
        rigSave->add_option("rig", save->rig, "The rig's identifier, as rigs lists it")->required();
        rigSave->add_option("out", save->out, "The rig file to write (.ghostrig)")->required();
        rigSave->add_flag("--force", save->force, "Replace the file if it exists");
    });
    rigSave->callback([&context, save] {
        context.exitCode =
            runRigSave(context.json, save->file, save->track, save->rig, save->out, save->force);
    });
}

} // namespace ghostnote::cli
