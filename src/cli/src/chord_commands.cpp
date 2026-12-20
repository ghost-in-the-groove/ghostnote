// SPDX-License-Identifier: AGPL-3.0-or-later
// Chord symbol description, instrument resolution, and built-in chord
// vocabulary (ADR-0080).
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_identify.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_library.hpp>
#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/chord_reverse.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/chord_library_io.hpp>

#include "chord_search_commands.hpp"
#include "common.hpp"
#include <CLI/CLI.hpp>

#include <charconv>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ghostnote::cli {

namespace {

constexpr std::string_view kStepNames = "CDEFGAB";

struct ChordOptions {
    std::string name;
    bool hasName = false;
    bool vocabulary = false;
    bool identify = false;
    std::string libraryFile;
    std::vector<std::string> notes;
    std::string shape;
    std::string tuning;
    std::optional<int> capo;
    std::vector<std::string> keys;
    std::string songFile;
    std::size_t track = 1;
    std::size_t staff = 1;
    std::size_t measure = 1;
    std::optional<std::size_t> toMeasure;
    std::optional<std::size_t> beat;
    std::size_t voice = 1;
    bool combineVoices = false;
    int maxFret = 24;
    bool search = false;
    std::string preset = "intermediate";
    std::optional<int> minFret;
    std::optional<int> maxSpan;
    std::optional<int> maxFingers;
    std::size_t pageOffset = 0;
    std::size_t pageSize = 24;
    std::size_t maxNodes = 250'000;
    std::size_t maxCandidates = 2'048;
    bool flats = false;
    std::string rankPreference;
    std::string prevShape;
    std::string nextShape;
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

void writeStrings(JsonWriter& json, const std::vector<std::string>& values) {
    json.beginArray();
    for (const std::string& value : values) {
        json.string(value);
    }
    json.endArray();
}

// A chord library file as the app keeps it (ADR-0459), read the way the app
// reads it: the items it could not take are named, the others listed.
int runChordLibrary(bool json, const std::string& file) {
    const std::filesystem::path path = files::pathFromUtf8(file);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return fail(Failure{.message = std::format("no chord library file at {}", file),
                            .hint = "pass the chord library's JSON file"});
    }
    auto loaded = io::loadChordLibrary(path, false);
    if (!loaded) {
        return fail(
            Failure{.message = std::format("cannot read the chord library: {}", loaded.error()),
                    .hint = "the app keeps such a file aside as .unreadable and "
                            "starts a new one at the next change"});
    }
    const core::ChordLibrary& library = loaded->library;
    if (json) {
        JsonWriter out;
        out.beginObject().field("file", file).key("items").beginArray();
        for (const core::ChordLibraryItem& item : library.personalItems()) {
            out.beginObject()
                .field("id", item.id)
                .field("name", item.name)
                .field("chordSymbol", item.chordSymbol)
                .key("relativeFrets");
            if (item.relativeFrets) {
                writeInts(out, *item.relativeFrets);
            } else {
                out.null();
            }
            out.field("tuning", item.tuning)
                .field("stringCount", item.stringCount)
                .field("capo", item.capo)
                .field("favourite", item.favourite)
                .key("tags");
            writeStrings(out, item.tags);
            out.endObject();
        }
        out.endArray().key("builtinFavourites");
        writeStrings(out, library.builtinFavouriteIds());
        out.key("problems");
        writeStrings(out, loaded->problems);
        out.endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    for (const core::ChordLibraryItem& item : library.personalItems()) {
        std::string frets;
        for (const int fret : item.relativeFrets.value_or(std::vector<int>{})) {
            frets += std::format("{}{}", frets.empty() ? "" : ",", fret);
        }
        std::cout << std::format("{:<24} {:<10} {:<16} {}{}\n", item.name, item.chordSymbol,
                                 frets.empty() ? std::string("-") : frets, item.id,
                                 item.favourite ? "  favourite" : "");
    }
    for (const std::string& id : library.builtinFavouriteIds()) {
        std::cout << std::format("favourite built-in: {}\n", id);
    }
    for (const std::string& problem : loaded->problems) {
        std::cout << std::format("left out: {}\n", problem);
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

void writeIdentifiedNoteJson(JsonWriter& out, const core::IdentifiedNote& note) {
    out.beginObject()
        .field("pitch", note.pitch.toString())
        .field("midi", note.midi)
        .field("pitchClass", note.pitchClass)
        .field("voice", note.voice + 1)
        .field("measure", note.measure + 1)
        .field("beat", note.beat + 1)
        .field("tied", note.tied)
        .endObject();
}

void writeIdentificationBodyJson(JsonWriter& out, const core::ChordMomentIdentification& moment) {
    out.field("ambiguous", moment.ambiguous).key("bassNote");
    if (moment.bassNote) {
        writeIdentifiedNoteJson(out, *moment.bassNote);
    } else {
        out.null();
    }
    out.key("notes").beginArray();
    for (const core::IdentifiedNote& note : moment.notes) {
        writeIdentifiedNoteJson(out, note);
    }
    out.endArray().key("candidates").beginArray();
    for (const core::IdentifiedChordCandidate& candidate : moment.candidates) {
        out.beginObject()
            .field("name", candidate.name)
            .field("bass", candidate.bass.toString())
            .key("inversion");
        if (candidate.inversion) {
            out.integer(*candidate.inversion);
        } else {
            out.null();
        }
        out.field("bassOutsideChord", candidate.bassOutsideChord)
            .field("exact", candidate.exact)
            .field("score", candidate.score)
            .key("missingTones");
        writeIntervals(out, candidate.missingTones);
        out.key("extraTones").beginArray();
        for (const core::ChordPitch& pitch : candidate.extraTones) {
            out.string(pitch.toString());
        }
        out.endArray().key("doubledTones").beginArray();
        for (const core::ChordPitch& pitch : candidate.doubledTones) {
            out.string(pitch.toString());
        }
        out.endArray().endObject();
    }
    out.endArray();
}

void writeIdentifiedMomentJson(JsonWriter& out, const core::ChordMomentIdentification& moment,
                               bool includePosition) {
    out.beginObject();
    if (includePosition) {
        out.field("measure", moment.measure + 1)
            .field("offset", moment.offset.toString())
            .field("duration", moment.duration.toString());
    }
    writeIdentificationBodyJson(out, moment);
    out.endObject();
}

void writeIdentifiedMomentText(const core::ChordMomentIdentification& moment,
                               bool includePosition) {
    if (includePosition) {
        std::cout << std::format("measure {}  offset {}  duration {}\n", moment.measure + 1,
                                 moment.offset.toString(), moment.duration.toString());
    }
    std::string noteNames;
    for (const core::IdentifiedNote& note : moment.notes) {
        noteNames += (noteNames.empty() ? "" : " ") + note.pitch.toString();
        if (note.tied) {
            noteNames += "(tie)";
        }
    }
    std::cout << std::format("notes: [{}]  bass: {}  ambiguous: {}\n", noteNames,
                             moment.bassNote ? moment.bassNote->pitch.toString() : "none",
                             moment.ambiguous ? "yes" : "no");
    for (const core::IdentifiedChordCandidate& candidate : moment.candidates) {
        std::cout << std::format("  {} (score {}{})\n", candidate.name, candidate.score,
                                 candidate.exact ? ", exact" : "");
    }
}

int runChordIdentify(bool json, const ChordOptions& options) {
    if (options.vocabulary || options.hasName) {
        return usageError(Failure{
            .message = "--identify cannot be combined with a chord symbol or --vocabulary",
            .hint = "pass --identify with --notes or --song",
        });
    }
    if (options.notes.empty() == options.songFile.empty()) {
        return usageError(Failure{
            .message = "--identify requires either --notes or --song",
            .hint = "use --notes C4 E4 G4 or --song FILE --measure N",
        });
    }
    if (options.voice < 1 || options.voice > core::Measure::kMaxVoices) {
        return usageError(
            std::format("voice {} out of range (1..{})", options.voice, core::Measure::kMaxVoices));
    }

    const core::ChordIdentifyOptions identifyOpts{
        .combineVoices = options.combineVoices,
        .voice = options.voice - 1,
    };

    if (!options.notes.empty()) {
        std::vector<core::Pitch> pitches;
        pitches.reserve(options.notes.size());
        for (const std::string& token : options.notes) {
            const auto parsed = core::Pitch::parse(token);
            if (!parsed) {
                return usageError(std::format("invalid pitch: {}", token));
            }
            pitches.push_back(*parsed);
        }
        const core::ChordMomentIdentification moment =
            core::identifyChordFromPitches(pitches, identifyOpts);
        if (json) {
            JsonWriter out;
            writeIdentifiedMomentJson(out, moment, false);
            std::cout << out.text() << '\n';
        } else {
            writeIdentifiedMomentText(moment, false);
        }
        return kExitOk;
    }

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

    try {
        if (options.beat) {
            if (*options.beat < 1) {
                return usageError("--beat must be >= 1");
            }
            const core::ChordMomentIdentification moment =
                core::identifyChordAtBeat(*song, options.track - 1, options.staff - 1,
                                          options.measure - 1, *options.beat - 1, identifyOpts);
            if (json) {
                JsonWriter out;
                writeIdentifiedMomentJson(out, moment, true);
                std::cout << out.text() << '\n';
            } else {
                writeIdentifiedMomentText(moment, true);
            }
            return kExitOk;
        }

        const std::size_t endMeasure = options.toMeasure.value_or(options.measure);
        if (endMeasure < options.measure || endMeasure > song->measureCount()) {
            return usageError(std::format("to-measure {} out of range ({}..{})", endMeasure,
                                          options.measure, song->measureCount()));
        }
        const std::vector<core::ChordMomentIdentification> moments =
            core::identifyChordsInPassage(*song, options.track - 1, options.staff - 1,
                                          options.measure - 1, endMeasure - 1, identifyOpts);
        if (json) {
            JsonWriter out;
            out.beginObject().key("moments").beginArray();
            for (const core::ChordMomentIdentification& moment : moments) {
                writeIdentifiedMomentJson(out, moment, true);
            }
            out.endArray().endObject();
            std::cout << out.text() << '\n';
        } else {
            for (const core::ChordMomentIdentification& moment : moments) {
                writeIdentifiedMomentText(moment, true);
            }
        }
    } catch (const std::out_of_range& err) {
        return usageError(err.what());
    }
    return kExitOk;
}

std::expected<core::Tuning, std::string> resolveTuningArg(std::string_view text) {
    if (const auto preset = core::Tuning::preset(text)) {
        return *preset;
    }
    if (const auto parsed = core::Tuning::parse(text)) {
        return *parsed;
    }
    return std::unexpected(std::format("unrecognised tuning: {}", text));
}

std::expected<core::Pitch, std::string> parseKeyToken(std::string_view token) {
    int midi = 0;
    const auto* begin = token.data();
    const auto* end = token.data() + token.size();
    const auto [ptr, ec] = std::from_chars(begin, end, midi, 10);
    if (ec == std::errc{} && ptr == end) {
        if (!core::isMidi(midi)) {
            return std::unexpected(std::format("MIDI key {} out of range (0..127)", midi));
        }
        return core::Pitch::fromMidi(midi);
    }
    if (const auto parsed = core::Pitch::parse(token)) {
        return *parsed;
    }
    return std::unexpected(std::format("invalid pitch or MIDI key: {}", token));
}

int runChordReverseShape(bool json, const ChordOptions& options) {
    if (options.hasName || options.vocabulary || options.identify || !options.keys.empty()) {
        return usageError(Failure{
            .message = "--shape cannot be combined with chord names, --vocabulary, --identify, "
                       "or --keys",
            .hint = "pass --shape SHAPE [--tuning T] [--capo N] [--song FILE]",
        });
    }
    if (options.maxFret < 0) {
        return usageError("--max-fret must be non-negative");
    }
    core::Tuning tuning = core::Tuning::standardGuitar();
    int capo = 0;
    if (!options.songFile.empty()) {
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
            return usageError(std::format("measure {} out of range (1..{})", options.measure,
                                          song->measureCount()));
        }
        const core::ResolvedInstrument resolved = core::resolveChordInstrument(
            *song, options.track - 1, options.measure - 1, options.staff - 1, options.maxFret);
        capo = resolved.capo;
        if (options.tuning.empty()) {
            if (!resolved.tuning) {
                return usageError("song track has no fretted tuning; pass --tuning explicitly");
            }
            tuning = *resolved.tuning;
        }
    }
    if (!options.tuning.empty()) {
        const auto parsedTuning = resolveTuningArg(options.tuning);
        if (!parsedTuning) {
            return usageError(parsedTuning.error());
        }
        tuning = *parsedTuning;
    }
    if (options.capo) {
        capo = *options.capo;
    }

    const auto result =
        core::searchChordFromFretShape(tuning, options.shape, capo, options.maxFret);
    if (!result) {
        return usageError(result.error());
    }
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("mode", "reverse-shape")
            .field("shape", result->shapeInput)
            .field("capo", result->capo)
            .field("tuning", tuning.toString())
            .field("silent", result->silent)
            .field("hasExactMatch", result->hasExactMatch)
            .key("strings")
            .beginArray();
        for (const core::ShapeStringPitch& str : result->strings) {
            out.beginObject()
                .field("string", str.string)
                .field("relativeFret", str.relativeFret)
                .field("physicalFret", str.physicalFret)
                .key("pitch");
            if (str.pitch) {
                out.string(str.pitch->toString());
            } else {
                out.null();
            }
            out.key("midi");
            if (str.midi) {
                out.integer(*str.midi);
            } else {
                out.null();
            }
            out.endObject();
        }
        out.endArray();
        writeIdentificationBodyJson(out, result->identification);
        out.endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << std::format("shape {}  capo {}  tuning \"{}\"\n", result->shapeInput,
                                 result->capo, tuning.toString());
        if (result->silent) {
            std::cout << "silent (all strings muted)\n";
        } else {
            writeIdentifiedMomentText(result->identification, false);
            if (!result->hasExactMatch) {
                std::cout << "no exact chord match\n";
            }
        }
    }
    return kExitOk;
}

int runChordReverseKeys(bool json, const ChordOptions& options) {
    if (options.hasName || options.vocabulary || options.identify || !options.songFile.empty() ||
        !options.tuning.empty() || options.capo.has_value()) {
        return usageError(Failure{
            .message = "--keys cannot be combined with chord names, --vocabulary, --identify, "
                       "--song, --tuning, or --capo",
            .hint = "pass --keys PITCH_OR_MIDI...",
        });
    }
    std::vector<core::Pitch> pitches;
    pitches.reserve(options.keys.size());
    for (const std::string& token : options.keys) {
        const auto parsed = parseKeyToken(token);
        if (!parsed) {
            return usageError(parsed.error());
        }
        pitches.push_back(*parsed);
    }
    const core::ReverseChordSearchResult result = core::searchChordFromKeyboard(pitches);
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("mode", "reverse-keyboard")
            .field("shape", result.shapeInput)
            .field("silent", result.silent)
            .field("hasExactMatch", result.hasExactMatch);
        writeIdentificationBodyJson(out, result.identification);
        out.endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << std::format("keys: {}\n",
                                 result.shapeInput.empty() ? "none" : result.shapeInput);
        if (result.silent) {
            std::cout << "silent (no keys pressed)\n";
        } else {
            writeIdentifiedMomentText(result.identification, false);
            if (!result.hasExactMatch) {
                std::cout << "no exact chord match\n";
            }
        }
    }
    return kExitOk;
}

int runChord(bool json, const ChordOptions& options) {
    if (options.search) {
        if (options.vocabulary || options.identify || !options.shape.empty() ||
            !options.keys.empty()) {
            return usageError(Failure{
                .message = "--search cannot be combined with --vocabulary, --identify, --shape, "
                           "or --keys",
                .hint = "pass `<chord> --search` with optional tuning/filter/page flags",
            });
        }
        const ChordSearchCliOptions searchOptions{
            .chordName = options.name,
            .hasChordName = options.hasName,
            .tuning = options.tuning,
            .capo = options.capo,
            .songFile = options.songFile,
            .track = options.track,
            .staff = options.staff,
            .measure = options.measure,
            .beat = options.beat,
            .voice = options.voice,
            .maxFret = options.maxFret,
            .preset = options.preset,
            .minFret = options.minFret,
            .searchMaxFret = std::nullopt,
            .maxSpan = options.maxSpan,
            .maxFingers = options.maxFingers,
            .pageOffset = options.pageOffset,
            .pageSize = options.pageSize,
            .maxNodes = options.maxNodes,
            .maxCandidates = options.maxCandidates,
            .flats = options.flats,
            .rankPreference = options.rankPreference,
            .prevShape = options.prevShape,
            .nextShape = options.nextShape,
        };
        return runChordSearch(json, searchOptions);
    }
    if (!options.shape.empty()) {
        return runChordReverseShape(json, options);
    }
    if (!options.keys.empty()) {
        return runChordReverseKeys(json, options);
    }
    if (options.identify) {
        return runChordIdentify(json, options);
    }
    if (!options.libraryFile.empty()) {
        if (options.hasName || options.vocabulary || !options.songFile.empty()) {
            return usageError(Failure{
                .message = "cannot combine --library with a chord symbol, --song or --vocabulary",
                .hint = "pass --library FILE alone",
            });
        }
        return runChordLibrary(json, options.libraryFile);
    }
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
    chordCommand->preparse_callback([chordCommand, options, nameOption,
                                     attached = std::make_shared<bool>(false)](std::size_t) {
        if (*attached) {
            return;
        }
        *attached = true;
        *nameOption = chordCommand->add_option(
            "name", options->name, "Chord symbol such as Cmaj7, C/E, Cadd9, G7b9, or C5");
        chordCommand->add_flag("--vocabulary", options->vocabulary,
                               "List the built-in chord vocabulary");
        chordCommand->add_option("--library", options->libraryFile,
                                 "List a chord library file: its personal chords, favourite "
                                 "built-ins and the entries it could not take");
        chordCommand->add_flag("--identify", options->identify,
                               "Identify chords from --notes or from a --song beat or passage");
        chordCommand->add_option("--notes", options->notes,
                                 "Explicit sounding pitches to identify (e.g. C4 E4 G4 A4)");
        chordCommand->add_option(
            "--shape", options->shape,
            "Search backwards from a capo-relative fretboard shape from low to high string "
            "(e.g. x32010)");
        chordCommand->add_option("--tuning", options->tuning,
                                 "Tuning preset or low-to-high string pitches for --shape");
        chordCommand->add_option("--capo", options->capo, "Capo fret for --shape (default 0)");
        chordCommand->add_option(
            "--keys", options->keys,
            "Search backwards from keyboard pitches or MIDI numbers (e.g. C4 E4 G4 or 60 64 67)");
        chordCommand->add_option("--song", options->songFile,
                                 "Resolve the instrument at a measure of a song file");
        chordCommand->add_option("--track", options->track, "1-based track index (default 1)");
        chordCommand->add_option("--staff", options->staff, "1-based staff index (default 1)");
        chordCommand->add_option("--measure", options->measure,
                                 "1-based measure index (default 1)");
        chordCommand->add_option("--to-measure", options->toMeasure,
                                 "1-based inclusive end measure for --identify passage");
        chordCommand->add_option("--beat", options->beat,
                                 "1-based beat index for --identify or --search with --song");
        chordCommand->add_option(
            "--voice", options->voice,
            "1-based voice index; --search leaves out the strings other voices hold (default 1)");
        chordCommand->add_flag("--combine-voices", options->combineVoices,
                               "Combine all voices sounding at the beat or moment");
        chordCommand->add_option("--max-fret", options->maxFret,
                                 "Highest physical fret on the neck (default 24)");
        chordCommand->add_flag("--search", options->search,
                               "Search bounded deduplicated shapes for a chord symbol");
        chordCommand->add_option("--preset", options->preset,
                                 "Filter difficulty preset (beginner, intermediate, advanced)");
        chordCommand->add_option("--min-fret", options->minFret,
                                 "Inclusive minimum fret above capo for --search");
        chordCommand->add_option("--max-span", options->maxSpan,
                                 "Maximum stopped fret span for --search");
        chordCommand->add_option("--max-fingers", options->maxFingers,
                                 "Maximum independent fingers (1..4) for --search");
        chordCommand->add_option("--from", options->pageOffset,
                                 "Zero-based candidate offset for --search paging");
        chordCommand->add_option("--page-size", options->pageSize,
                                 "Number of candidates per page for --search");
        chordCommand->add_option("--max-nodes", options->maxNodes,
                                 "Maximum search nodes to visit for --search");
        chordCommand->add_option("--max-candidates", options->maxCandidates,
                                 "Maximum candidates to retain for --search");
        chordCommand->add_flag(
            "--flats", options->flats,
            "Spell sounded pitches using flats (--search with --song follows the key signature)");
        chordCommand->add_option("--rank", options->rankPreference,
                                 "Rank search results (easy, minimal-movement, balanced)");
        chordCommand->add_option("--prev-shape", options->prevShape,
                                 "Preceding chord shape for passage movement ranking");
        chordCommand->add_option("--next-shape", options->nextShape,
                                 "Following chord shape for passage movement ranking");
    });
    chordCommand->callback([&context, options, nameOption] {
        options->hasName = *nameOption != nullptr && (*nameOption)->count() > 0;
        context.exitCode = runChord(context.json, *options);
    });
}

} // namespace ghostnote::cli
