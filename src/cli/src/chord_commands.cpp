// SPDX-License-Identifier: AGPL-3.0-or-later
// Chord symbol description, instrument resolution, and built-in chord
// vocabulary (ADR-0080).
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/names.hpp>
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
    std::string songFile;
    std::size_t track = 1;
    std::size_t staff = 1;
    std::size_t measure = 1;
    int maxFret = 24;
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

void writeChordFields(JsonWriter& out, const core::ChordAnalysis& analysis) {
    const core::ChordDescription& desc = analysis.description;
    out.field("writtenName", desc.writtenName)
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
    out.endArray();
}

void writeChordJson(const core::ChordAnalysis& analysis) {
    JsonWriter out;
    out.beginObject();
    writeChordFields(out, analysis);
    out.endObject();
    std::cout << out.text() << '\n';
}

void writeInstrumentObject(JsonWriter& out, const core::ResolvedInstrument& instrument) {
    out.beginObject()
        .field("track", instrument.track + 1)
        .field("staff", instrument.staff + 1)
        .field("measure", instrument.measure + 1)
        .field("trackName", instrument.trackName)
        .field("kind", core::nameOf(instrument.kind))
        .field("showFrettingControls", instrument.showFrettingControls)
        .field("supportsHarmony", instrument.supportsHarmony)
        .field("limitation", instrument.limitation)
        .field("capo", instrument.capo)
        .field("maxPhysicalFret", instrument.maxPhysicalFret)
        .field("availableFrets", instrument.availableFrets)
        .field("reentrant", instrument.reentrant)
        .key("lowestSoundingMidi");
    if (instrument.lowestSoundingMidi) {
        out.integer(*instrument.lowestSoundingMidi);
    } else {
        out.null();
    }
    out.key("lowestSoundingPitch");
    if (instrument.lowestSoundingPitch) {
        out.string(instrument.lowestSoundingPitch->toString());
    } else {
        out.null();
    }
    out.key("strings").beginArray();
    for (const core::ResolvedString& str : instrument.strings) {
        out.beginObject()
            .field("string", str.string)
            .field("openPitch", str.openPitch.toString())
            .field("soundingOpenPitch", str.soundingOpenPitch.toString())
            .field("openMidi", str.openMidi)
            .field("positionCount", str.positions.size())
            .endObject();
    }
    out.endArray().field("keyboardKeyCount", instrument.keyboardPositions.size()).endObject();
}

void writeChordAndInstrumentJson(const core::ResolvedInstrument& instrument,
                                 const std::optional<core::ChordAnalysis>& analysis) {
    JsonWriter out;
    out.beginObject().key("instrument");
    writeInstrumentObject(out, instrument);
    if (analysis) {
        out.key("chord").beginObject();
        writeChordFields(out, *analysis);
        out.endObject();
        if (instrument.kind == core::InstrumentKind::Keyboard) {
            out.key("keyboardPositions").beginArray();
            for (const core::KeyboardPosition& pos :
                 instrument.keyboardPositionsForChord(*analysis)) {
                out.beginObject()
                    .field("midi", pos.midi)
                    .field("pitch", pos.pitch.toString())
                    .field("pitchClass", pos.pitchClass)
                    .field("blackKey", pos.blackKey)
                    .endObject();
            }
            out.endArray();
        } else if (instrument.showFrettingControls) {
            out.key("positions").beginArray();
            for (const core::StringPosition& pos : instrument.positionsForChord(*analysis)) {
                out.beginObject()
                    .field("string", pos.string)
                    .field("relativeFret", pos.relativeFret)
                    .field("physicalFret", pos.physicalFret)
                    .field("midi", pos.midi)
                    .field("pitch", pos.pitch.toString())
                    .field("pitchClass", pos.pitchClass)
                    .endObject();
            }
            out.endArray();
        }
    }
    out.endObject();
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

void writeInstrumentText(const core::ResolvedInstrument& instrument,
                         const std::optional<core::ChordAnalysis>& analysis) {
    std::cout << std::format("track {} ({})  staff {}  measure {}  kind {}\n", instrument.track + 1,
                             instrument.trackName, instrument.staff + 1, instrument.measure + 1,
                             core::nameOf(instrument.kind));
    if (!instrument.supportsHarmony) {
        std::cout << std::format("limitation: {}\n", instrument.limitation);
        return;
    }
    if (instrument.showFrettingControls && instrument.tuning) {
        std::cout << std::format("tuning {}  capo {}  frets 0..{}  reentrant {}",
                                 instrument.tuning->toString(), instrument.capo,
                                 instrument.availableFrets, instrument.reentrant ? "yes" : "no");
        if (instrument.lowestSoundingPitch) {
            std::cout << std::format("  lowest {} (MIDI {})",
                                     instrument.lowestSoundingPitch->toString(),
                                     *instrument.lowestSoundingMidi);
        }
        std::cout << '\n';
    } else if (instrument.kind == core::InstrumentKind::Keyboard) {
        std::cout << std::format(
            "keyboard keys {}  lowest {} (MIDI {})\n", instrument.keyboardPositions.size(),
            instrument.lowestSoundingPitch->toString(), *instrument.lowestSoundingMidi);
    }
    if (analysis) {
        writeChordText(*analysis);
        if (instrument.showFrettingControls) {
            const auto positions = instrument.positionsForChord(*analysis);
            std::cout << std::format("positions ({}):", positions.size());
            for (const core::StringPosition& pos : positions) {
                std::cout << std::format(" s{}:f{}({})", pos.string, pos.relativeFret,
                                         pos.pitch.toString());
            }
            std::cout << '\n';
        } else if (instrument.kind == core::InstrumentKind::Keyboard) {
            const auto keys = instrument.keyboardPositionsForChord(*analysis);
            std::cout << std::format("keys ({}):", keys.size());
            for (const core::KeyboardPosition& key : keys) {
                std::cout << std::format(" {}", key.pitch.toString());
            }
            std::cout << '\n';
        }
    }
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

int runChordWithSong(bool json, const ChordOptions& options,
                     const std::optional<core::ChordAnalysis>& analysis) {
    const auto song = openSong(options.songFile);
    if (!song) {
        return fail(song.error());
    }
    if (options.track < 1 || options.track > song->trackCount()) {
        return usageError(
            std::format("track {} out of range (1..{})", options.track, song->trackCount()));
    }
    const core::Track& track = song->track(options.track - 1);
    if (options.staff < 1 || options.staff > track.staffCount()) {
        return usageError(
            std::format("staff {} out of range (1..{})", options.staff, track.staffCount()));
    }
    if (options.measure < 1 || options.measure > song->measureCount()) {
        return usageError(
            std::format("measure {} out of range (1..{})", options.measure, song->measureCount()));
    }
    if (options.maxFret < 0) {
        return usageError("--max-fret must be non-negative");
    }
    const core::ResolvedInstrument resolved = core::resolveChordInstrument(
        *song, options.track - 1, options.measure - 1, options.staff - 1, options.maxFret);
    if (json) {
        writeChordAndInstrumentJson(resolved, analysis);
    } else {
        writeInstrumentText(resolved, analysis);
    }
    return kExitOk;
}

int runChord(bool json, const ChordOptions& options) {
    if (options.vocabulary && (options.hasName || !options.songFile.empty())) {
        return usageError(Failure{
            .message = "cannot combine --vocabulary with a chord symbol or --song",
            .hint = "pass either a chord symbol, --song, or --vocabulary",
        });
    }
    if (!options.vocabulary && !options.hasName && options.songFile.empty()) {
        return usageError(Failure{
            .message = "missing chord symbol",
            .hint = "pass a chord symbol such as Cmaj7, --song, or --vocabulary",
        });
    }
    if (options.vocabulary) {
        return runChordVocabulary(json);
    }
    std::optional<core::ChordAnalysis> analysis;
    if (options.hasName) {
        analysis = core::describeChordName(options.name);
        if (!analysis) {
            return usageError(std::format("unrecognised chord symbol: {}", options.name));
        }
    }
    if (!options.songFile.empty()) {
        return runChordWithSong(json, options, analysis);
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
    auto nameOption = std::make_shared<CLI::Option*>(nullptr);
    auto* chordCommand =
        app.add_subcommand("chord", "Describe a chord symbol or list the chord vocabulary");
    chordCommand->preparse_callback(
        [chordCommand, options, nameOption, attached = std::make_shared<bool>(false)](std::size_t) {
            if (*attached) {
                return;
            }
            *attached = true;
            *nameOption = chordCommand->add_option(
                "name", options->name, "Chord symbol such as Cmaj7, C/E, Cadd9, G7b9, or C5");
            chordCommand->add_flag("--vocabulary", options->vocabulary,
                                   "List the built-in chord vocabulary");
            chordCommand->add_option("--song", options->songFile,
                                     "Resolve the instrument at a measure of a song file");
            chordCommand->add_option("--track", options->track, "1-based track index (default 1)");
            chordCommand->add_option("--staff", options->staff, "1-based staff index (default 1)");
            chordCommand->add_option("--measure", options->measure,
                                     "1-based measure index (default 1)");
            chordCommand->add_option("--max-fret", options->maxFret,
                                     "Highest physical fret on the neck (default 24)");
        });
    chordCommand->callback([&context, options, nameOption] {
        options->hasName = *nameOption != nullptr && (*nameOption)->count() > 0;
        context.exitCode = runChord(context.json, *options);
    });
}

} // namespace ghostnote::cli
