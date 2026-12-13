// SPDX-License-Identifier: AGPL-3.0-or-later
// Validate chord fingerings against hand limits, barres, and harmony (CH-05).
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/pitch.hpp>

#include "common.hpp"
#include <CLI/CLI.hpp>

#include <cstddef>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::cli {

namespace {

struct FingeringOptions {
    std::string shape;
    std::string tuning = "guitar";
    int capo = 0;
    std::optional<std::string> chord;
    int maxSpan = 4;
    int maxFingers = 4;
    int maxFret = 24;
    bool forbidBarre = false;
    std::vector<int> reserveStrings;
    bool flats = false;
};

int runFingering(bool json, const FingeringOptions& options) {
    const auto tuning = readTuning(options.tuning);
    if (!tuning) {
        return usageError(tuning.error());
    }
    const auto frets = core::parseFretShape(options.shape, tuning->stringCount());
    if (!frets) {
        return usageError(std::format("invalid fret shape '{}' for {}-string tuning", options.shape,
                                      tuning->stringCount()));
    }
    std::optional<core::ChordAnalysis> chord;
    if (options.chord) {
        chord = core::describeChordName(*options.chord);
        if (!chord) {
            return usageError(std::format("unrecognised chord symbol: {}", *options.chord));
        }
    }

    const core::HandLimits limits{
        .maxFingers = options.maxFingers,
        .maxSpan = options.maxSpan,
        .maxFret = options.maxFret,
        .allowBarres = !options.forbidBarre,
        .maxBarreSpan = options.maxSpan,
    };
    const core::SpellingPreference spelling =
        options.flats ? core::SpellingPreference::Flats : core::SpellingPreference::Sharps;

    const core::FingeringValidation validation =
        core::validateChordFingering(*tuning, *frets, options.capo, limits, options.reserveStrings,
                                     chord ? &*chord : nullptr, spelling);

    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("playable", validation.playable)
            .field("shape", options.shape)
            .field("tuning", tuning->toString())
            .field("capo", options.capo)
            .field("fingersUsed", validation.fingersUsed)
            .field("stoppedSpan", validation.stoppedSpan)
            .key("assumedLimits")
            .beginObject()
            .field("maxFingers", validation.assumedLimits.maxFingers)
            .field("maxSpan", validation.assumedLimits.maxSpan)
            .field("maxFret", validation.assumedLimits.maxFret)
            .field("allowBarres", validation.assumedLimits.allowBarres)
            .field("maxBarreSpan", validation.assumedLimits.maxBarreSpan)
            .endObject()
            .key("barres")
            .beginArray();
        for (const core::BarreSpan& barre : validation.barres) {
            out.beginObject()
                .field("finger", barre.finger)
                .field("fret", barre.fret)
                .field("highString", barre.highString)
                .field("lowString", barre.lowString)
                .endObject();
        }
        out.endArray().key("strings").beginArray();
        for (const core::StringFingering& str : validation.strings) {
            out.beginObject()
                .field("string", str.string)
                .field("fret", str.fret)
                .field("finger", str.finger)
                .key("midi");
            if (str.midi) {
                out.integer(*str.midi);
            } else {
                out.null();
            }
            out.key("pitch");
            if (str.pitch) {
                out.string(str.pitch->toString());
            } else {
                out.null();
            }
            out.endObject();
        }
        out.endArray().key("rejections").beginArray();
        for (const core::FingeringRejection& rejection : validation.rejections) {
            out.beginObject()
                .field("code", rejection.code)
                .field("message", rejection.message)
                .endObject();
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << std::format("shape {}  playable {}  fingers {}  span {}  limits(fingers={}, "
                                 "span={}, fret={}, barres={})\n",
                                 options.shape, validation.playable ? "yes" : "no",
                                 validation.fingersUsed, validation.stoppedSpan,
                                 validation.assumedLimits.maxFingers,
                                 validation.assumedLimits.maxSpan, validation.assumedLimits.maxFret,
                                 validation.assumedLimits.allowBarres ? "yes" : "no");
        for (const core::StringFingering& str : validation.strings) {
            if (str.pitch) {
                std::cout << std::format("  s{}: f{} finger {} -> {} (MIDI {})\n", str.string,
                                         str.fret, str.finger, str.pitch->toString(), *str.midi);
            }
        }
        for (const core::FingeringRejection& rejection : validation.rejections) {
            std::cout << std::format("  rejected [{}]: {}\n", rejection.code, rejection.message);
        }
    }
    return kExitOk;
}

} // namespace

void registerChordFingeringCommands(CLI::App& app, Context& context) {
    auto options = std::make_shared<FingeringOptions>();
    auto* cmd = app.add_subcommand("fingering", "Validate a chord fingering");
    cmd->preparse_callback([cmd, options, attached = std::make_shared<bool>(false)](std::size_t) {
        if (*attached) {
            return;
        }
        *attached = true;
        cmd->add_option("shape", options->shape,
                        "Low-to-high fret shape (e.g. x32010 or 133211)")
            ->required();
        cmd->add_option("--tuning", options->tuning, "Tuning preset or pitches (default guitar)");
        cmd->add_option("--capo", options->capo, "Capo fret (default 0)");
        cmd->add_option("--chord", options->chord, "Optional chord symbol to check harmony");
        cmd->add_option("--max-span", options->maxSpan, "Maximum stopped fret span (default 4)");
        cmd->add_option("--max-fingers", options->maxFingers, "Maximum fingers (default 4)");
        cmd->add_option("--max-fret", options->maxFret, "Maximum physical fret (default 24)");
        cmd->add_flag("--forbid-barre", options->forbidBarre, "Disallow barres");
        cmd->add_option("--reserve-string", options->reserveStrings,
                        "1-based string reserved by a tie or another voice");
        cmd->add_flag("--flats", options->flats, "Spell accidentals with flats");
    });
    cmd->callback([&context, options] { context.exitCode = runFingering(context.json, *options); });
}

} // namespace ghostnote::cli
