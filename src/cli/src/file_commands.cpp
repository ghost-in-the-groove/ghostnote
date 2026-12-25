// SPDX-License-Identifier: AGPL-3.0-or-later
// File subcommands: new (create a .ghost song), dump (print one), import (read a
// foreign format, optionally saving it as .ghost) and export (write one).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/core/personal_templates.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/song_templates.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/open.hpp>
#include <ghostnote/io/song_template_io.hpp>
#include <ghostnote/io/text_tab.hpp>
#include <ghostnote/steps/names.hpp>

#include "common.hpp"
#include "song_report.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ghostnote::cli {

using steps::instrumentPresetIds;

namespace {

struct NewOptions {
    std::string file;
    std::string title;
    std::string templateId;
    std::string libraryPath;
    std::vector<std::string> tracks;
    std::size_t measures = 4;
    std::string time = "4/4";
    std::string key = "C major";
    int tempo = 120;
    bool force = false;
    std::string shaped; // the first option given of those a template decides
};

std::vector<std::string> builtInTemplateIdStrings() {
    std::vector<std::string> ids;
    for (const std::string_view id : core::builtInSongTemplateIds()) {
        ids.emplace_back(id);
    }
    return ids;
}

void writeTemplateSummaries(JsonWriter& out,
                            const std::vector<core::BuiltInTemplateSummary>& summaries) {
    out.key("templates").beginArray();
    for (const auto& tmpl : summaries) {
        out.beginObject()
            .field("id", tmpl.id)
            .field("name", tmpl.name)
            .field("description", tmpl.description)
            .key("tracks")
            .beginArray();
        for (const std::string& trackName : tmpl.trackNames) {
            out.value(trackName);
        }
        out.endArray()
            .field("trackCount", tmpl.trackCount)
            .field("measures", tmpl.measureCount)
            .field("time", tmpl.timeSignature)
            .field("key", tmpl.keySignature.toString())
            .field("tempo", tmpl.tempoBpm)
            .key("sections")
            .beginArray();
        for (const auto& sec : tmpl.sections) {
            out.beginObject()
                .field("name", sec.name)
                .field("startMeasure", sec.startMeasure)
                .field("measures", sec.measureCount)
                .endObject();
        }
        out.endArray().endObject();
    }
    out.endArray();
}

void printTemplateSummaries(const std::vector<core::BuiltInTemplateSummary>& summaries) {
    for (const auto& tmpl : summaries) {
        std::cout << std::format("{} ({}): {} track(s), {} measure(s), {} {}, {} BPM\n", tmpl.id,
                                 tmpl.name, tmpl.trackCount, tmpl.measureCount, tmpl.timeSignature,
                                 tmpl.keySignature.toString(), tmpl.tempoBpm);
    }
}

// The personal song templates of a folder of .ghosttemplate files, or of one
// such file, taken the way the app takes them (ADR-0459): the files it could
// not take are named, the others kept.
struct TemplateLibraryLoad {
    core::PersonalTemplateLibrary library;
    std::vector<std::string> problems;
};

std::expected<TemplateLibraryLoad, Failure> loadTemplateLibrary(const std::string& location) {
    const std::filesystem::path path = files::pathFromUtf8(location);
    std::error_code ec;
    std::vector<io::PersonalTemplateFileEntry> entries;
    TemplateLibraryLoad result;
    if (std::filesystem::is_regular_file(path, ec)) {
        auto loaded = io::loadPersonalTemplateFile(path);
        if (!loaded) {
            return std::unexpected(Failure{
                .message = std::format("cannot read the song template: {}", loaded.error().message),
                .hint = "the app lists such a file as a problem and keeps the other templates"});
        }
        entries.push_back(std::move(*loaded));
    } else if (std::filesystem::is_directory(path, ec)) {
        io::PersonalTemplateDirectoryLoad loaded = io::loadPersonalTemplatesDirectory(path);
        if (!loaded.ok) {
            return std::unexpected(Failure{
                .message = std::format("cannot read the song template folder: {}", loaded.error),
                .hint = "pass the folder of .ghosttemplate files the app keeps"});
        }
        for (const io::TemplateFileProblem& problem : loaded.problems) {
            result.problems.push_back(std::format("{}: {}", problem.fileName, problem.message));
        }
        entries = std::move(loaded.templates);
    } else {
        return std::unexpected(
            Failure{.message = std::format("no song template folder or file at {}", location),
                    .hint = "pass the folder of .ghosttemplate files, or one of them"});
    }
    for (io::PersonalTemplateFileEntry& entry : entries) {
        if (std::optional<std::string> refused =
                result.library.addLoadedEntry(std::move(entry.tmpl), std::move(entry.warnings))) {
            result.problems.push_back(
                std::format("{}: {}", files::utf8(entry.path.filename()), *refused));
        }
    }
    return result;
}

int runTemplates(bool json, const std::string& libraryPath) {
    std::vector<core::BuiltInTemplateSummary> summaries;
    std::vector<std::string> problems;
    if (libraryPath.empty()) {
        summaries = core::builtInSongTemplateSummaries();
    } else {
        auto loaded = loadTemplateLibrary(libraryPath);
        if (!loaded) {
            return fail(loaded.error());
        }
        summaries = loaded->library.personalSummaries();
        problems = std::move(loaded->problems);
    }
    if (json) {
        JsonWriter out;
        out.beginObject();
        if (!libraryPath.empty()) {
            out.field("library", libraryPath);
        }
        writeTemplateSummaries(out, summaries);
        if (!libraryPath.empty()) {
            out.key("problems").beginArray();
            for (const std::string& problem : problems) {
                out.value(problem);
            }
            out.endArray();
        }
        out.endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    printTemplateSummaries(summaries);
    for (const std::string& problem : problems) {
        std::cout << std::format("left out: {}\n", problem);
    }
    return kExitOk;
}

int runNew(bool json, const NewOptions& options) {
    if (!options.libraryPath.empty() && options.templateId.empty()) {
        return usageError("--library needs --template");
    }
    if (const auto refused = refusedSongName(options.file)) {
        return usageError(*refused);
    }
    core::Song song;
    if (!options.templateId.empty()) {
        if (!options.tracks.empty()) {
            return usageError("--template cannot be combined with --track");
        }
        if (!options.shaped.empty()) {
            return usageError(std::format("--template cannot be combined with {}", options.shaped));
        }
        std::optional<core::Song> created;
        if (!options.libraryPath.empty()) {
            auto loaded = loadTemplateLibrary(options.libraryPath);
            if (!loaded) {
                return fail(loaded.error());
            }
            created = loaded->library.instantiate(options.templateId);
        } else {
            created = core::createSongFromBuiltInTemplate(options.templateId);
        }
        if (!created) {
            return usageError(Failure{
                .message = std::format("unknown song template: {}", options.templateId),
                .hint = options.libraryPath.empty()
                            ? "--template takes a built-in template id; "
                              "ghostnote-cli templates lists them"
                            : "--template takes a built-in template id or one of the --library's; "
                              "ghostnote-cli templates --library lists them",
                .valid = builtInTemplateIdStrings()});
        }
        song = *created;
        song.info().title = options.title;
    } else {
        const auto time = readTimeSignature(options.time);
        if (!time) {
            return usageError(time.error());
        }
        const auto key = readKey(options.key);
        if (!key) {
            return usageError(key.error());
        }
        song.info().title = options.title;
        song.setStartTempo(core::Tempo(options.tempo));
        for (const auto& id : options.tracks) {
            const auto* preset = core::findInstrumentPreset(id);
            if (preset == nullptr) {
                return usageError(
                    Failure{.message = std::format("unknown instrument preset: {}", id),
                            .hint = "--track takes an instrument preset; "
                                    "ghostnote-cli instruments lists them",
                            .valid = instrumentPresetIds()});
            }
            song.addTrack(core::Track::fromPreset(*preset));
        }
        song.appendMeasures(options.measures);
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            song.measureHeader(m).timeSignature = *time;
            song.measureHeader(m).keySignature = *key;
        }
    }

    if (const auto refused = refusedOutput(options.file, options.force)) {
        return fail(*refused);
    }
    try {
        io::saveNative(song, options.file);
    } catch (const std::exception& error) {
        return fail(error.what());
    }
    if (json) {
        JsonWriter out;
        out.beginObject().field("file", options.file).field("title", song.info().title);
        if (!options.templateId.empty()) {
            out.field("template", options.templateId);
        }
        out.field("tracks", song.trackCount()).field("measures", song.measureCount()).endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << std::format("created {}: {} track(s), {} measure(s)\n", options.file,
                                 song.trackCount(), song.measureCount());
    }
    return kExitOk;
}

void writeWarnings(JsonWriter& json, const std::vector<io::Loss>& warnings) {
    json.key("warnings").beginArray();
    for (const io::Loss& warning : warnings) {
        json.value(toString(warning));
    }
    json.endArray();
}

// `"song":{...},"durationSeconds":12.5,"issues":[...]`
void writeSong(JsonWriter& json, const core::Song& song) {
    json.key("song")
        .raw(io::songToJson(song))
        .field("durationSeconds", song.durationSeconds())
        .key("issues");
    writeIssues(json, song, core::validate(song));
}

// A native file's song, and what this Ghostnote may not keep of it (ADR-0139).
int runDump(bool json, const std::string& file) {
    const auto opened = io::openNative(file);
    if (!opened) {
        return fail(std::format("{}: {}", file, opened.error().message));
    }
    const core::Song& song = opened->song;
    if (json) {
        JsonWriter out;
        out.beginObject().field("file", file);
        writeWarnings(out, opened->warnings);
        writeSong(out, song);
        out.endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << file << '\n';
        printSongText(song);
        for (const io::Loss& warning : opened->warnings) {
            std::cout << "warning: " << toString(warning) << '\n';
        }
    }
    return kExitOk;
}

struct ImportOptions {
    std::string file;
    std::string out;
    bool force = false;
    // What a text tab is read with instead of guessing (ADR-0256).
    std::vector<std::string> tunings;
    std::string time;
    int beatColumns = 0;
};

std::string lowercase(std::string text) {
    std::ranges::transform(text, text.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string importExtensionList() {
    std::vector<std::string_view> extensions;
    for (const io::SongFormatInfo& info : io::songFormats()) {
        if (info.format != io::SongFormat::Native) {
            extensions.insert(extensions.end(), info.extensions.begin(), info.extensions.end());
        }
    }
    std::string joined;
    for (std::size_t i = 0; i < extensions.size(); ++i) {
        if (i > 0) {
            joined += (i + 1 == extensions.size()) ? " and " : ", ";
        }
        joined += extensions[i];
    }
    return joined;
}

constexpr std::string_view kExportTypes = ".musicxml, .xml, .mxl, .mid, .midi and .smf";

int runImport(bool json, const ImportOptions& options) {
    const std::filesystem::path path(options.file);
    const auto format = io::songFormatFor(path);
    if (!format || format->format == io::SongFormat::Native) {
        return usageError(std::format("cannot import {}: supported files are {}", options.file,
                                      importExtensionList()));
    }
    const bool reading =
        !options.tunings.empty() || !options.time.empty() || options.beatColumns > 0;
    if (reading && format->format != io::SongFormat::TextTab) {
        return usageError(
            Failure{.message = std::format("cannot read {} with --tuning, --time or --beat-columns",
                                           options.file),
                    .hint = "they tell how to read text tablature (.txt); other files say it"});
    }
    if (const auto refused = refusedSongName(options.out)) {
        return usageError(*refused);
    }
    io::TextTabOptions chosen{.beatColumns = options.beatColumns};
    for (const std::string& text : options.tunings) {
        const auto tuning = readTuning(text);
        if (!tuning) {
            return usageError(tuning.error());
        }
        chosen.tunings.push_back(*tuning);
    }
    if (!options.time.empty()) {
        const auto time = readTimeSignature(options.time);
        if (!time) {
            return usageError(time.error());
        }
        chosen.time = *time;
    }
    const auto imported = io::openFile(path, io::OpenOptions{.textTab = chosen});
    if (!imported) {
        return fail(std::format("{}: {}", options.file, imported.error().message));
    }
    const core::Song& song = imported->song;
    if (!options.out.empty()) {
        if (const auto refused = refusedOutput(options.out, options.force, path)) {
            return fail(*refused);
        }
        try {
            io::saveNative(song, options.out);
        } catch (const std::exception& error) {
            return fail(error.what());
        }
    }
    if (json) {
        JsonWriter out;
        out.beginObject().field("file", options.file).field("format", format->id).key("out");
        if (options.out.empty()) {
            out.null();
        } else {
            out.string(options.out);
        }
        writeWarnings(out, imported->warnings);
        writeSong(out, song);
        out.endObject();
        std::cout << out.text() << '\n';
    } else {
        const std::string_view label =
            format->format == io::SongFormat::TextTab ? "text tablature" : format->name;
        std::cout << std::format("imported {} ({})\n", options.file, label);
        printSongText(song);
        for (const io::Loss& warning : imported->warnings) {
            std::cout << "warning: " << toString(warning) << '\n';
        }
        if (!options.out.empty()) {
            std::cout << std::format("saved {}\n", options.out);
        }
    }
    return kExitOk;
}

struct ExportOptions {
    std::string file;
    std::string out;
    bool force = false;
    bool stringChannels = false;  // MIDI: a channel a string (ADR-0258)
    bool asItSounds = false;      // MIDI: the notes as playback plays them (ADR-0440)
    std::vector<std::string> sfz; // MIDI as it sounds: the libraries whose keyswitches it writes
};

// The values of --sfz, each "[pitched=|guitars=|basses=]FILE", as the layers
// `ghostnote-cli render-audio` stacks.
std::expected<std::vector<audio::SfzLayerSpec>, std::string>
sfzLayers(const std::vector<std::string>& values) {
    std::vector<audio::SfzLayerSpec> layers;
    for (const std::string& value : values) {
        const auto equals = value.find('=');
        const std::string_view family(value.data(), equals == std::string::npos ? 0 : equals);
        if (family.empty() ||
            !std::ranges::all_of(family, [](char c) { return c >= 'a' && c <= 'z'; })) {
            layers.push_back({.path = value});
            continue;
        }
        const auto tracks = audio::sfzTracksFromName(family);
        if (!tracks) {
            return std::unexpected(
                std::format("--sfz plays pitched, guitars or basses tracks, not {}", family));
        }
        layers.push_back({.path = value.substr(equals + 1), .tracks = *tracks});
    }
    return layers;
}

int runExport(bool json, const ExportOptions& options) {
    const std::filesystem::path out(options.out);
    const auto format = io::songFormatFor(out);
    // Karaoke files are read for their words; Ghostnote writes lyrics as plain MIDI.
    if (!format ||
        (format->format != io::SongFormat::MusicXml && format->format != io::SongFormat::Midi) ||
        lowercase(files::utf8(out.extension())) == ".kar") {
        return usageError(
            std::format("cannot export to {}: supported files are {}", options.out, kExportTypes));
    }
    const bool midi = format->format == io::SongFormat::Midi;
    if (options.stringChannels && !midi) {
        return usageError(std::format("cannot export {} a channel a string: --string-channels "
                                      "writes MIDI (.mid, .midi)",
                                      options.out));
    }
    if (options.asItSounds && !midi) {
        return usageError(std::format("cannot export {} as it sounds: --as-it-sounds writes MIDI "
                                      "(.mid, .midi)",
                                      options.out));
    }
    if (!options.sfz.empty() && !options.asItSounds) {
        return usageError("--sfz writes the keyswitches of the library into a MIDI file as it "
                          "sounds: add --as-it-sounds");
    }
    std::vector<audio::SfzLibrary> libraries;
    if (!options.sfz.empty()) {
        const auto layers = sfzLayers(options.sfz);
        if (!layers) {
            return usageError(layers.error());
        }
        auto read = audio::readSfzLibraries(*layers);
        if (!read) {
            return fail(read.error());
        }
        libraries = *std::move(read);
    }
    const auto song = io::loadNative(options.file);
    if (!song) {
        return fail(std::format("{}: {}", options.file, song.error().message));
    }
    if (const auto refused = refusedOutput(out, options.force, options.file)) {
        return fail(*refused);
    }
    std::vector<io::Loss> warnings;
    try {
        io::MidiOptions midiOptions{.stringChannels = options.stringChannels};
        if (!libraries.empty()) {
            midiOptions.techniques = audio::trackTechniques(*song, libraries);
        }
        if (!midi) {
            warnings = io::exportMusicXmlFile(*song, out);
        } else if (options.asItSounds) {
            // The sequence is let go before the file is made; it keeps the
            // pitch events only for the strings' bends (ADR-0443).
            std::vector<core::PerformedNote> performance;
            std::vector<core::PerformedPitch> pitch;
            {
                const audio::Sequence sequence(*song, {.keepPitch = options.stringChannels});
                performance = sequence.performance();
                pitch = sequence.performedPitch();
            }
            warnings = io::exportMidiAsPlayedFile(*song, performance, pitch, out, midiOptions);
        } else {
            warnings = io::exportMidiFile(*song, out, midiOptions);
        }
    } catch (const std::exception& error) {
        return fail(error.what());
    }
    const bool compressed = lowercase(files::utf8(out.extension())) == ".mxl";
    std::error_code ignored;
    const auto bytes = std::filesystem::file_size(out, ignored);
    if (json) {
        JsonWriter report;
        report.beginObject()
            .field("file", options.file)
            .field("out", options.out)
            .field("format", midi ? "midi" : "musicxml")
            .field("compressed", compressed)
            .field("bytes", bytes);
        writeWarnings(report, warnings);
        report.endObject();
        std::cout << report.text() << '\n';
    } else {
        std::cout << std::format("exported {} to {} ({}, {} bytes)\n", options.file, options.out,
                                 midi         ? "MIDI"
                                 : compressed ? "compressed MusicXML"
                                              : "MusicXML",
                                 bytes);
        for (const io::Loss& warning : warnings) {
            std::cout << "warning: " << toString(warning) << '\n';
        }
    }
    return kExitOk;
}

} // namespace

void addFileCommands(CLI::App& app, Context& context) {
    auto created = std::make_shared<NewOptions>();
    auto* newCommand = app.add_subcommand("new", "Create a .ghost song");
    newCommand->add_option("file", created->file, "File to create, e.g. song.ghost")->required();
    newCommand->add_option("--title", created->title, "Song title");
    newCommand->add_option("--template", created->templateId,
                           "Built-in template id, e.g. rock-band");
    newCommand->add_option("--library", created->libraryPath,
                           "With --template: also take templates from this folder of "
                           ".ghosttemplate files, or one such file");
    newCommand->add_option("--track", created->tracks,
                           "Instrument preset for a new track (repeatable), e.g. electric-guitar");
    newCommand->add_option("--measures", created->measures, "Number of measures")
        ->check(CLI::Range(0, 10'000))
        ->capture_default_str();
    newCommand->add_option("--time", created->time, "Time signature")->capture_default_str();
    newCommand->add_option("--key", created->key, "Key signature")->capture_default_str();
    newCommand->add_option("--tempo", created->tempo, "Tempo in quarter notes per minute")
        ->check(CLI::Range(static_cast<int>(core::Tempo::kMinBpm),
                           static_cast<int>(core::Tempo::kMaxBpm)))
        ->capture_default_str();
    newCommand->add_flag("--force", created->force, "Replace the file if it exists");
    newCommand->callback([&context, created, newCommand] {
        for (const char* name : {"--measures", "--time", "--key", "--tempo"}) {
            if (created->shaped.empty() && newCommand->count(name) > 0) {
                created->shaped = name;
            }
        }
        context.exitCode = runNew(context.json, *created);
    });

    auto dumped = std::make_shared<std::string>();
    auto* dumpCommand = app.add_subcommand(
        "dump", "Print a .ghost song: with --json, its complete model, length and issues");
    dumpCommand->add_option("file", *dumped, "A .ghost file")->required();
    dumpCommand->callback(
        [&context, dumped] { context.exitCode = runDump(context.json, *dumped); });

    auto imported = std::make_shared<ImportOptions>();
    auto* importCommand = app.add_subcommand(
        "import", "Read a MusicXML (.musicxml, .xml, .mxl), MIDI (.mid, .midi, .smf), Guitar Pro "
                  "(.gp, .gpx, .gp5, .gp4, .gp3) or text tablature (.txt) file: with --json, the "
                  "song, what was dropped or guessed (warnings) and issues");
    importCommand->add_option("file", imported->file, "File to import")->required();
    importCommand->add_option("--out", imported->out, "Also save the song as a .ghost file");
    importCommand->add_flag("--force", imported->force, "Replace the --out file if it exists");
    importCommand
        ->add_option("--tuning", imported->tunings,
                     "Text tablature: read the staves with as many strings in this tuning, a "
                     "preset or open strings from the lowest (\"D2 A2 D3 G3 B3 E4\"); repeat "
                     "for staves of other sizes")
        ->allow_extra_args(false);
    importCommand->add_option("--time", imported->time,
                              "Text tablature: the time signature of every measure, such as 3/4");
    importCommand
        ->add_option("--beat-columns", imported->beatColumns,
                     "Text tablature: the columns a beat takes, which places the notes instead "
                     "of guessing from the spacing")
        ->check(CLI::IsMember(std::vector<int>(io::TextTabOptions::kBeatColumns.begin(),
                                               io::TextTabOptions::kBeatColumns.end())));
    importCommand->callback(
        [&context, imported] { context.exitCode = runImport(context.json, *imported); });

    auto exported = std::make_shared<ExportOptions>();
    auto* exportCommand = app.add_subcommand(
        "export", "Write a .ghost song as MusicXML (.musicxml, .xml, or compressed .mxl) or MIDI "
                  "(.mid, .midi): with --json, what the format could not hold (warnings)");
    exportCommand->add_option("file", exported->file, "A .ghost file")->required();
    exportCommand->add_option("out", exported->out, "File to write")->required();
    exportCommand->add_flag("--force", exported->force, "Replace the file if it exists");
    exportCommand->add_flag("--string-channels", exported->stringChannels,
                            "MIDI: each guitar's strings on a channel of their own, with their "
                            "frets, tuning and capo, and bends, slides and vibrato as pitch bend");
    exportCommand->add_flag("--as-it-sounds", exported->asItSounds,
                            "MIDI: the notes as playback plays them, for a DAW: let ring, "
                            "staccato, tremolo, trills, strums, accents and each note's own "
                            "velocity, start and length applied; not read back as the score");
    exportCommand
        ->add_option("--sfz", exported->sfz,
                     "With --as-it-sounds: write palm mutes, dead notes, harmonics, tapping, slap "
                     "and pop as the keyswitches and controllers of this SFZ instrument, for "
                     "every track but the percussion ones, or with guitars= or basses= only "
                     "those. Repeatable; a later one takes its tracks from the earlier. "
                     "Without one, General MIDI's muted guitar, guitar harmonics and slap "
                     "bass programs")
        ->type_name("[TRACKS=]FILE");
    exportCommand->callback(
        [&context, exported] { context.exitCode = runExport(context.json, *exported); });

    auto templatesLibrary = std::make_shared<std::string>();
    auto* templatesCommand = app.add_subcommand(
        "templates", "List built-in song templates with ensemble and structure preview");
    templatesCommand->add_option("--library", *templatesLibrary,
                                 "List the personal song templates of this folder of "
                                 ".ghosttemplate files (or of one file), as the app keeps them, "
                                 "instead of the built-in ones");
    templatesCommand->callback([&context, templatesLibrary] {
        context.exitCode = runTemplates(context.json, *templatesLibrary);
    });
}

} // namespace ghostnote::cli
