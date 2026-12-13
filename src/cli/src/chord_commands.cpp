// SPDX-License-Identifier: AGPL-3.0-or-later
// Chord symbol description and built-in chord vocabulary (ADR-0080).
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/pitch.hpp>

#include "common.hpp"
#include <CLI/CLI.hpp>

#include <cstddef>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::cli {

namespace {

constexpr std::string_view kStepNames = "CDEFGAB";

struct ChordOptions {
    std::string name;
    bool hasName = false;
    bool vocabulary = false;
};

std::string_view stepName(core::Step step) noexcept {
    const auto index = static_cast<std::size_t>(step);
    return index < kStepNames.size() ? kStepNames.substr(index, 1) : std::string_view{};
}

void writeInts(JsonWriter& json, const std::vector<int>& values) {
    json.beginArray();
    for (const int value : values) {
        json.integer(value);
    }
    json.endArray();
}

void writeIntervals(JsonWriter& json, const std::vector<core::ChordInterval>& intervals) {
    json.beginArray();
    for (const core::ChordInterval& interval : intervals) {
        json.string(interval.toString());
    }
    json.endArray();
}

void writeChordJson(const core::ChordAnalysis& analysis) {
    const core::ChordDescription& desc = analysis.description;
    JsonWriter out;
    out.beginObject()
        .field("writtenName", desc.writtenName)
        .field("canonicalName", analysis.canonicalName)
        .field("root", desc.root.toString())
        .field("quality", core::chordQualityName(desc.quality))
        .field("seventh", core::chordSeventhName(desc.seventh))
        .field("hasSixth", desc.hasSixth)
        .key("extensions");
    writeInts(out, desc.extensions);
    out.key("addedTones");
    writeIntervals(out, desc.addedTones);
    out.key("alterations");
    writeIntervals(out, desc.alterations);
    out.key("omissions");
    writeInts(out, desc.omissions);
    out.key("bass");
    if (desc.bass) {
        out.string(desc.bass->toString());
    } else {
        out.null();
    }
    out.field("bassPitch", analysis.bassPitch.toString()).key("inversion");
    if (analysis.inversion) {
        out.integer(*analysis.inversion);
    } else {
        out.null();
    }
    out.field("bassOutsideChord", analysis.bassOutsideChord).key("tones").beginArray();
    for (const core::ChordTone& tone : analysis.tones) {
        out.beginObject()
            .field("pitch", tone.pitch.toString())
            .field("step", stepName(tone.pitch.step))
            .field("alter", tone.pitch.alter)
            .field("interval", tone.interval.toString())
            .field("semitones", tone.interval.semitones())
            .field("pitchClass", tone.pitchClass)
            .field("required", tone.required)
            .field("doubled", tone.doubled)
            .field("bass", tone.isBass)
            .field("outsideChord", tone.outsideChord)
            .endObject();
    }
    out.endArray().endObject();
    std::cout << out.text() << '\n';
}

void writeChordText(const core::ChordAnalysis& analysis) {
    const core::ChordDescription& desc = analysis.description;
    std::cout << std::format("{}  quality {}", analysis.canonicalName,
                             core::chordQualityName(desc.quality));
    if (desc.seventh != core::ChordSeventh::None) {
        std::cout << std::format("  seventh {}", core::chordSeventhName(desc.seventh));
    }
    std::cout << std::format("  bass {}", analysis.bassPitch.toString());
    if (analysis.inversion) {
        std::cout << std::format(" (inversion {})", *analysis.inversion);
    } else if (analysis.bassOutsideChord) {
        std::cout << " (outside chord)";
    }
    std::cout << '\n';

    std::cout << "tones:";
    for (const core::ChordTone& tone : analysis.tones) {
        std::cout << std::format(" {}={}", tone.interval.toString(), tone.pitch.toString());
        if (tone.isBass) {
            std::cout << "[bass]";
        }
        if (tone.outsideChord) {
            std::cout << "[outside]";
        }
        if (tone.doubled) {
            std::cout << "[doubled]";
        }
    }
    std::cout << '\n';
}

int runChordVocabulary(bool json) {
    JsonWriter out;
    if (json) {
        out.beginObject().key("vocabulary").beginArray();
    }
    for (const core::ChordVocabularyEntry& entry : core::chordVocabulary()) {
        const std::optional<core::ChordAnalysis> analysis = core::describeChordName(entry.example);
        if (json) {
            out.beginObject()
                .field("family", entry.family)
                .field("label", entry.label)
                .field("suffix", entry.suffix)
                .field("aliases", entry.aliases)
                .field("example", entry.example)
                .field("canonicalName",
                       analysis ? std::string_view(analysis->canonicalName) : entry.example)
                .key("intervals")
                .beginArray();
            if (analysis) {
                for (const core::ChordTone& tone : analysis->tones) {
                    out.string(tone.interval.toString());
                }
            }
            out.endArray().key("spellings").beginArray();
            if (analysis) {
                for (const core::ChordTone& tone : analysis->tones) {
                    out.string(tone.pitch.toString());
                }
            }
            out.endArray().endObject();
            continue;
        }

        std::string intervals;
        std::string spellings;
        if (analysis) {
            for (const core::ChordTone& tone : analysis->tones) {
                intervals += (intervals.empty() ? "" : " ") + tone.interval.toString();
                spellings += (spellings.empty() ? "" : " ") + tone.pitch.toString();
            }
        }
        const std::string_view suffix = entry.suffix.empty() ? "-" : entry.suffix;
        const std::string aliases =
            entry.aliases.empty() ? std::string{} : std::format("  aliases: {}", entry.aliases);
        std::cout << std::format("{:<12} {:<18} {:<10} {:<12} [{}]  {}{}\n", entry.family,
                                 entry.label, suffix, entry.example, intervals, spellings, aliases);
    }
    if (json) {
        out.endArray().endObject();
        std::cout << out.text() << '\n';
    }
    return kExitOk;
}

int runChord(bool json, const ChordOptions& options) {
    if (options.vocabulary && options.hasName) {
        return usageError(Failure{
            .message = "cannot combine a chord symbol with --vocabulary",
            .hint = "pass either a chord symbol or --vocabulary",
        });
    }
    if (!options.vocabulary && !options.hasName) {
        return usageError(Failure{
            .message = "missing chord symbol",
            .hint = "pass a chord symbol such as Cmaj7, or --vocabulary",
        });
    }
    if (options.vocabulary) {
        return runChordVocabulary(json);
    }
    const std::optional<core::ChordAnalysis> analysis = core::describeChordName(options.name);
    if (!analysis) {
        return usageError(std::format("unrecognised chord symbol: {}", options.name));
    }
    if (json) {
        writeChordJson(*analysis);
    } else {
        writeChordText(*analysis);
    }
    return kExitOk;
}

} // namespace

void registerChordCommands(CLI::App& app, Context& context) {
    auto options = std::make_shared<ChordOptions>();
    auto* chordCommand =
        app.add_subcommand("chord", "Describe a chord symbol or list the chord vocabulary");
    auto* nameOption = chordCommand->add_option(
        "name", options->name, "Chord symbol such as Cmaj7, C/E, Cadd9, G7b9, or C5");
    chordCommand->add_flag("--vocabulary", options->vocabulary,
                           "List the built-in chord vocabulary");
    chordCommand->callback([&context, options, nameOption] {
        options->hasName = nameOption->count() > 0;
        context.exitCode = runChord(context.json, *options);
    });
}

} // namespace ghostnote::cli
