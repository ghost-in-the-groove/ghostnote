// SPDX-License-Identifier: AGPL-3.0-or-later
// File subcommands: new (create a .ghost song), dump (print one), import (read a
// foreign format, optionally saving it as .ghost) and export (write one).
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/text_tab.hpp>

#include "common.hpp"
#include "names.hpp"
#include "song_report.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <cctype>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace ghostnote::cli {

namespace {

struct NewOptions {
    std::string file;
    std::string title;
    std::vector<std::string> tracks;
    std::size_t measures = 4;
    std::string time = "4/4";
    std::string key = "C major";
    int tempo = 120;
    bool force = false;
};

int runNew(bool json, const NewOptions& options) {
    const auto time = readTimeSignature(options.time);
    if (!time) {
        return usageError(time.error());
    }
    const auto key = readKey(options.key);
    if (!key) {
        return usageError(key.error());
    }
    core::Song song;
    song.info().title = options.title;
    song.setStartTempo(core::Tempo(options.tempo));
    for (const auto& id : options.tracks) {
        const auto* preset = core::findInstrumentPreset(id);
        if (preset == nullptr) {
            return usageError(Failure{.message = std::format("unknown instrument preset: {}", id),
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

    if (!options.force && std::filesystem::exists(options.file)) {
        return fail(std::format("{} already exists (use --force to replace it)", options.file));
    }
    try {
        io::saveNative(song, options.file);
    } catch (const std::exception& error) {
        return fail(error.what());
    }
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("file", options.file)
            .field("title", song.info().title)
            .field("tracks", song.trackCount())
            .field("measures", song.measureCount())
            .endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << std::format("created {}: {} track(s), {} measure(s)\n", options.file,
                                 song.trackCount(), song.measureCount());
    }
    return kExitOk;
}

void writeWarnings(JsonWriter& json, const std::vector<std::string>& warnings) {
    json.key("warnings").beginArray();
    for (const std::string& warning : warnings) {
        json.value(warning);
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
        for (const std::string& warning : opened->warnings) {
            std::cout << "warning: " << warning << '\n';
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

enum class Foreign { MusicXml, Midi, GuitarPro, TextTab };

// The foreign format a path names by its extension.
std::optional<Foreign> foreignFormat(const std::filesystem::path& path) {
    const std::string extension = lowercase(files::utf8(path.extension()));
    if (extension == ".musicxml" || extension == ".xml" || extension == ".mxl") {
        return Foreign::MusicXml;
    }
    if (extension == ".mid" || extension == ".midi" || extension == ".smf" || extension == ".kar") {
        return Foreign::Midi;
    }
    if (extension == ".gp" || extension == ".gpx" || extension == ".gp5" || extension == ".gp4" ||
        extension == ".gp3") {
        return Foreign::GuitarPro;
    }
    if (extension == ".txt") {
        return Foreign::TextTab;
    }
    return std::nullopt;
}

constexpr std::string_view kImportTypes =
    ".musicxml, .xml, .mxl, .mid, .midi, .smf, .kar, .gp, .gpx, .gp5, .gp4, .gp3 and .txt";
constexpr std::string_view kExportTypes = ".musicxml, .xml, .mxl, .mid, .midi and .smf";

// How the JSON output and the text output name a format.
std::string_view formatId(Foreign format) {
    switch (format) {
    case Foreign::Midi:
        return "midi";
    case Foreign::GuitarPro:
        return "guitarpro";
    case Foreign::TextTab:
        return "text";
    case Foreign::MusicXml:
        break;
    }
    return "musicxml";
}

std::string_view formatName(Foreign format) {
    switch (format) {
    case Foreign::Midi:
        return "MIDI";
    case Foreign::GuitarPro:
        return "Guitar Pro";
    case Foreign::TextTab:
        return "text tablature";
    case Foreign::MusicXml:
        break;
    }
    return "MusicXML";
}

int runImport(bool json, const ImportOptions& options) {
    const std::filesystem::path path(options.file);
    const auto format = foreignFormat(path);
    if (!format) {
        return usageError(
            std::format("cannot import {}: supported files are {}", options.file, kImportTypes));
    }
    const bool reading =
        !options.tunings.empty() || !options.time.empty() || options.beatColumns > 0;
    if (reading && *format != Foreign::TextTab) {
        return usageError(
            Failure{.message = std::format("cannot read {} with --tuning, --time or --beat-columns",
                                           options.file),
                    .hint = "they tell how to read text tablature (.txt); other files say it"});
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
    const auto imported = *format == Foreign::Midi        ? io::importMidiFile(path)
                          : *format == Foreign::GuitarPro ? io::importGuitarProFile(path)
                          : *format == Foreign::TextTab   ? io::importTextTabFile(path, chosen)
                                                          : io::importMusicXmlFile(path);
    if (!imported) {
        return fail(std::format("{}: {}", options.file, imported.error().message));
    }
    const core::Song& song = imported->song;
    if (!options.out.empty()) {
        if (!options.force && std::filesystem::exists(options.out)) {
            return fail(std::format("{} already exists (use --force to replace it)", options.out));
        }
        try {
            io::saveNative(song, options.out);
        } catch (const std::exception& error) {
            return fail(error.what());
        }
    }
    if (json) {
        JsonWriter out;
        out.beginObject().field("file", options.file).field("format", formatId(*format)).key("out");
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
        std::cout << std::format("imported {} ({})\n", options.file, formatName(*format));
        printSongText(song);
        for (const std::string& warning : imported->warnings) {
            std::cout << "warning: " << warning << '\n';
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
    bool stringChannels = false; // MIDI: a channel a string (ADR-0258)
};

int runExport(bool json, const ExportOptions& options) {
    const std::filesystem::path out(options.out);
    const auto format = foreignFormat(out);
    // Karaoke files are read for their words; Ghostnote writes lyrics as plain MIDI.
    if (!format || *format == Foreign::GuitarPro || *format == Foreign::TextTab ||
        lowercase(files::utf8(out.extension())) == ".kar") {
        return usageError(
            std::format("cannot export to {}: supported files are {}", options.out, kExportTypes));
    }
    const bool midi = *format == Foreign::Midi;
    if (options.stringChannels && !midi) {
        return usageError(std::format("cannot export {} a channel a string: --string-channels "
                                      "writes MIDI (.mid, .midi)",
                                      options.out));
    }
    const auto song = io::loadNative(options.file);
    if (!song) {
        return fail(std::format("{}: {}", options.file, song.error().message));
    }
    if (!options.force && std::filesystem::exists(out)) {
        return fail(std::format("{} already exists (use --force to replace it)", options.out));
    }
    std::vector<std::string> warnings;
    try {
        warnings = midi ? io::exportMidiFile(
                              *song, out, io::MidiOptions{.stringChannels = options.stringChannels})
                        : io::exportMusicXmlFile(*song, out);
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
        for (const std::string& warning : warnings) {
            std::cout << "warning: " << warning << '\n';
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
    newCommand->callback(
        [&context, created] { context.exitCode = runNew(context.json, *created); });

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
    exportCommand->callback(
        [&context, exported] { context.exitCode = runExport(context.json, *exported); });
}

} // namespace ghostnote::cli
