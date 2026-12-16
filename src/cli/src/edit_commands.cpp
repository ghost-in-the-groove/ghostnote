// SPDX-License-Identifier: AGPL-3.0-or-later
// Editing subcommands: edit (a script of undoable edits applied to a new song or
// a .ghost file) and fretting (the strings and frets it would choose, ADR-0196).
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/steps/app_commands.hpp>
#include <ghostnote/steps/edit_steps.hpp>
#include <ghostnote/steps/song_changes.hpp>

#include "common.hpp"
#include "song_report.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <expected>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::cli {

using steps::AppCommand;
using steps::appCommands;
using steps::MeasureSpan;
using steps::runStep;
using steps::SongChanges;
using steps::songChanges;
using steps::StepSection;
using steps::stepSections;
using steps::StepState;
using steps::StepSyntaxError;

namespace {

// `text` broken into lines of at most `width` characters at its spaces, the
// first after `first`, the others after `rest`.
std::string wrapped(std::string_view text, std::size_t width, std::string_view first = {},
                    std::string_view rest = {}) {
    std::string lines(first);
    std::size_t column = first.size();
    bool lineEmpty = true; // no word on the line yet
    while (!text.empty()) {
        const std::size_t space = std::min(text.find(' '), text.size());
        const std::string_view word = text.substr(0, space);
        if (!lineEmpty && column + 1 + word.size() > width) {
            (lines += '\n') += rest;
            column = rest.size();
            lineEmpty = true;
        }
        if (!lineEmpty) {
            lines += ' ';
            ++column;
        }
        lines += word;
        column += word.size();
        lineEmpty = false;
        text.remove_prefix(std::min(space + 1, text.size()));
    }
    return lines + '\n';
}

// Where the lines of a section after its first start, under its description.
constexpr std::string_view kSectionIndent = "              ";

// The sections of the steps (ADR-0232), after the options of edit's help: each
// with what its steps do and their verbs.
std::string sectionsText() {
    std::string text = "\nSteps by section (edit --help SECTION shows their forms; a step's "
                       "verb shows its section):\n";
    for (const StepSection& section : stepSections()) {
        std::string line(section.about);
        if (!section.verbs.empty()) {
            line += ':';
            for (const std::string_view verb : section.verbs) {
                (line += ' ') += verb;
            }
        }
        text += wrapped(line, 100, std::format("  {:<11} ", section.name), kSectionIndent);
    }
    return text;
}

// The section `name` names, or the one with the step `name`.
const StepSection* sectionNamed(std::string_view name) {
    const auto& sections = stepSections();
    if (const auto named = std::ranges::find(sections, name, &StepSection::name);
        named != sections.end()) {
        return &*named;
    }
    const auto holding = std::ranges::find_if(sections, [name](const StepSection& section) {
        return std::ranges::contains(section.verbs, name);
    });
    return holding == sections.end() ? nullptr : &*holding;
}

// edit --help [SECTION]: with no section, edit's own help and the sections;
// with one, its steps' forms and what they share.
int printEditHelp(bool json, const CLI::App& command, const std::string& name) {
    const auto& sections = stepSections();
    if (name.empty()) {
        if (json) {
            JsonWriter out;
            out.beginObject().key("sections").beginArray();
            for (const StepSection& section : sections) {
                out.beginObject()
                    .field("name", section.name)
                    .field("about", section.about)
                    .key("verbs")
                    .beginArray();
                for (const std::string_view verb : section.verbs) {
                    out.value(verb);
                }
                out.endArray().endObject();
            }
            out.endArray().endObject();
            std::cout << out.text() << '\n';
        } else {
            std::cout << command.help() << sectionsText();
        }
        return kExitOk;
    }
    const StepSection* section = sectionNamed(name);
    if (section == nullptr) {
        Failure failure{.message = std::format("not a section of the steps: {}", name),
                        .hint = "ghostnote-cli edit --help names the sections",
                        .valid = {}};
        for (const StepSection& known : sections) {
            failure.valid.emplace_back(known.name);
        }
        return usageError(failure);
    }
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("section", section->name)
            .field("about", section->about)
            .key("forms")
            .beginArray();
        for (const std::string_view form : section->forms) {
            out.value(form);
        }
        out.endArray().field("notes", section->notes).endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    std::string text = std::format("{}: {}\n", section->name, section->about);
    for (const std::string_view form : section->forms) {
        text += std::format("  {}\n", form);
    }
    std::cout << text << wrapped(section->notes, 80);
    return kExitOk;
}

using core::Document;
using core::Song;

// `{"count":2,"next":"Add a note"}`, with "next" null when there is none.
void writeHistory(JsonWriter& json, std::size_t count, std::string_view next) {
    json.beginObject().field("count", count).key("next");
    if (next.empty()) {
        json.null();
    } else {
        json.string(next);
    }
    json.endObject();
}

void writeCaret(JsonWriter& json, const Song& song, const core::Caret& caret) {
    if (!hasCaret(song)) {
        json.null();
        return;
    }
    json.beginObject()
        .field("track", caret.track)
        .field("staff", caret.staff)
        .field("measure", caret.measure)
        .field("voice", caret.voice)
        .field("beat", caret.beat)
        .field("string", caret.string)
        .field("freeSlot", core::onFreeSlot(song, caret))
        .endObject();
}

void writeRun(JsonWriter& out, const Document& doc, const StepState& state);
std::string runText(const Document& doc, const StepState& state);

void printJson(const Document& doc, const StepState& state) {
    const Song& song = doc.song();
    JsonWriter out;
    out.beginObject()
        .field("title", song.info().title)
        .field("tempo", song.tempoAt(0).bpm())
        .key("tracks");
    writeTracks(out, song);
    out.field("measureCount", song.measureCount()).key("measures");
    writeMeasures(out, song);
    if (!song.loops().empty()) { // ADR-0197
        out.key("loops");
        writeLoops(out, song);
    }
    out.key("issues");
    writeIssues(out, song, core::validate(song));
    writeRun(out, doc, state);
    out.field("historyBytes", doc.historyBytes()).field("modified", doc.isModified()).endObject();
    std::cout << out.text() << '\n';
}

// What both replies say after the song or its changes: the caret, the input
// duration, the history and what the last steps of some kinds did.
void writeRun(JsonWriter& out, const Document& doc, const StepState& state) {
    const core::EditSession& session = state.session;
    out.key("caret");
    writeCaret(out, doc.song(), session.caret());
    out.field("input", session.input().toString()).key("undo");
    writeHistory(out, doc.undoCount(), doc.undoName());
    out.key("redo");
    writeHistory(out, doc.redoCount(), doc.redoName());
    if (state.cleared) { // what the last reset-layout step cleared
        out.key("cleared")
            .beginObject()
            .field("room", state.cleared->room)
            .field("spacing", state.cleared->spacing)
            .field("breaks", state.cleared->breaks)
            .endObject();
    }
    if (state.restsFilled) { // what the last fill-rests step filled
        out.key("restsFilled")
            .beginObject()
            .field("filled", state.restsFilled->filled)
            .field("left", state.restsFilled->left)
            .endObject();
    }
    if (state.session.typing() == core::TypingMode::Insert) { // typing inserts beats
        out.field("typing", "insert");
    }
    if (state.fretted) { // what the last fretting step moved
        out.key("fretting").beginObject().field("moved", state.fretted->moved).key("before");
        writeHandMoves(out, state.fretted->before);
        out.key("after");
        writeHandMoves(out, state.fretted->after);
        out.endObject();
    }
}

void printText(const Document& doc, const StepState& state) {
    printSongText(doc.song());
    std::cout << runText(doc, state);
}

// What both replies print after the song or its changes, as writeRun().
std::string runText(const Document& doc, const StepState& state) {
    const core::EditSession& session = state.session;
    std::string text;
    if (const core::Caret& caret = session.caret(); hasCaret(doc.song())) {
        text += std::format(
            "caret: track {}, staff {}, measure {}, voice {}, beat {}{}, string {}; input {}\n",
            caret.track, caret.staff, caret.measure, caret.voice, caret.beat,
            core::onFreeSlot(doc.song(), caret) ? " (free slot)" : "", caret.string,
            session.input().toString());
    }
    text += std::format("undo: {} ({} step(s)), redo: {} ({} step(s)){}\n",
                        doc.canUndo() ? doc.undoName() : "-", doc.undoCount(),
                        doc.canRedo() ? doc.redoName() : "-", doc.redoCount(),
                        doc.isModified() ? ", modified" : "");
    if (state.cleared) {
        text += std::format("cleared: room before {} beat(s), the spacing of {} measure(s), "
                            "{} break(s)\n",
                            state.cleared->room, state.cleared->spacing, state.cleared->breaks);
    }
    if (state.restsFilled) {
        text += std::format("rests: {} voice(s) filled, {} left short\n", state.restsFilled->filled,
                            state.restsFilled->left);
    }
    if (state.fretted) {
        text += std::format("fretting: {} note(s) moved; hand before: {}; after: {}\n",
                            state.fretted->moved, handMovesText(state.fretted->before),
                            handMovesText(state.fretted->after));
    }
    if (state.session.typing() == core::TypingMode::Insert) {
        text += "typing: insert\n";
    }
    return text;
}

// "3-4, 7": the measures changed, as spans.
std::string spansText(const std::vector<MeasureSpan>& spans) {
    std::string text;
    for (const MeasureSpan& span : spans) {
        if (!text.empty()) {
            text += ", ";
        }
        text += span.first == span.last ? std::format("{}", span.first)
                                        : std::format("{}-{}", span.first, span.last);
    }
    return text;
}

// The reply of edit --changes (ADR-0232): what the steps changed in the song,
// the issues they raised and cleared, then the run as the whole reply ends.
// The issues, raised then cleared, as many as fit in `maxBytes` (ADR-0234),
// and how many more when they do not all fit.
void printChanges(bool json, const Song& before, const Document& doc, const StepState& state,
                  std::size_t maxBytes) {
    const Song& song = doc.song();
    const SongChanges changes = songChanges(before, song);
    const std::span<const core::Issue> raised = changes.raised;
    const std::span<const core::Issue> cleared = changes.cleared;
    // The reply with the first page.end issues of raised then cleared.
    const auto reply = [&](const ReplyPage& page) {
        const std::size_t raisedShown = std::min(page.end, raised.size());
        const std::size_t clearedShown = page.end - raisedShown;
        if (json) {
            JsonWriter out;
            out.beginObject().key("changed").beginObject().key("measures").beginArray();
            for (const MeasureSpan& span : changes.measures) {
                out.beginArray().value(span.first).value(span.last).endArray();
            }
            out.endArray();
            if (changes.measureCount) {
                out.key("measureCount")
                    .beginArray()
                    .value(changes.measureCount->first)
                    .value(changes.measureCount->second)
                    .endArray();
            }
            out.key("tracks").beginArray();
            for (const std::size_t track : changes.tracks) {
                out.value(track);
            }
            out.endArray();
            if (changes.trackCount) {
                out.key("trackCount")
                    .beginArray()
                    .value(changes.trackCount->first)
                    .value(changes.trackCount->second)
                    .endArray();
            }
            out.key("song").beginArray();
            for (const std::string_view part : changes.song) {
                out.value(part);
            }
            out.endArray().endObject().key("issues").beginObject().key("raised");
            writeIssues(out, song, raised.first(raisedShown));
            out.key("cleared");
            writeIssues(out, before, cleared.first(clearedShown));
            if (page.more > 0) {
                out.key("more")
                    .beginObject()
                    .field("raised", raised.size() - raisedShown)
                    .field("cleared", cleared.size() - clearedShown)
                    .endObject();
            }
            out.endObject();
            writeRun(out, doc, state);
            out.field("modified", doc.isModified()).endObject();
            return out.text() + '\n';
        }
        std::string text = "changed:";
        if (changes.nothing()) {
            text += " nothing";
        }
        if (!changes.measures.empty()) {
            text += " measures " + spansText(changes.measures) + ';';
        }
        if (changes.measureCount) {
            text += std::format(" {} measures, were {};", changes.measureCount->second,
                                changes.measureCount->first);
        }
        if (!changes.tracks.empty()) {
            text += " tracks";
            for (const std::size_t track : changes.tracks) {
                text += std::format(" {}", track);
            }
            text += ';';
        }
        if (changes.trackCount) {
            text += std::format(" {} tracks, were {};", changes.trackCount->second,
                                changes.trackCount->first);
        }
        for (const std::string_view part : changes.song) {
            (text += ' ') += part;
            text += ';';
        }
        if (text.ends_with(';')) {
            text.pop_back();
        }
        text += '\n';
        for (const core::Issue& issue : raised.first(raisedShown)) {
            text += "raised: " + issueText(song, issue) + '\n';
        }
        for (const core::Issue& issue : cleared.first(clearedShown)) {
            text += "cleared: " + issueText(before, issue) + '\n';
        }
        if (page.more > 0) {
            text += std::format("more: {} raised, {} cleared, not listed (find --issues lists "
                                "the song's)\n",
                                raised.size() - raisedShown, cleared.size() - clearedShown);
        }
        return text + runText(doc, state);
    };
    // The bytes of each issue: its line, or its JSON object and a comma.
    std::vector<std::size_t> sizes;
    sizes.reserve(raised.size() + cleared.size());
    for (std::size_t i = 0; i < raised.size() + cleared.size(); ++i) {
        const bool wasRaised = i < raised.size();
        const Song& in = wasRaised ? song : before;
        const core::Issue& issue = wasRaised ? raised[i] : cleared[i - raised.size()];
        if (json) {
            JsonWriter one;
            writeIssues(one, in, std::span(&issue, 1));
            sizes.push_back(one.text().size() - 1); // less "[]", and a comma
        } else {
            const std::string_view label = wasRaised ? "raised: " : "cleared: ";
            sizes.push_back(label.size() + issueText(in, issue).size() + 1);
        }
    }
    const std::size_t fixed = reply(ReplyPage{}).size();
    std::cout << reply(replyPage(sizes, 0, maxBytes, fixed));
}

struct EditOptions {
    std::string in;                // start from this file instead of a new song
    std::string out;               // save the result here
    std::vector<std::string> from; // songs open beside it, that copy steps copy from
    std::vector<std::string> steps;
    bool changes = false;               // reply with what changed alone (ADR-0232)
    std::size_t maxBytes = kReplyBytes; // what that reply may take (ADR-0234)
    std::string help;                   // the section --help asks for, empty for none
};

/// Opens the songs open beside the one edited, all at once on the shared
/// workers (ADR-0160): what opening one says is lost goes to stderr. Returns
/// the message of the first that does not open.
std::expected<std::vector<Song>, std::string> openSources(const std::vector<std::string>& files) {
    std::vector<std::optional<std::expected<io::ImportResult, io::FormatError>>> opened(
        files.size());
    core::forEachIndex(0, files.size(), core::threadsFor(0, files.size(), 2, files.size()),
                       [&](std::size_t i) { opened[i] = io::openNative(files[i]); });
    std::vector<Song> songs;
    songs.reserve(files.size());
    for (std::size_t i = 0; i < files.size(); ++i) {
        auto& result = *opened[i];
        if (!result) {
            return std::unexpected(std::format("{}: {}", files[i], result.error().message));
        }
        for (const std::string& warning : result->warnings) {
            std::cerr << std::format("warning: {}: {}\n", files[i], warning);
        }
        songs.push_back(std::move(result->song));
    }
    return songs;
}

int runEdit(bool json, const EditOptions& options) {
    if (const auto failure = pageFailure(PageOptions{.maxBytes = options.maxBytes}, 0, "issues")) {
        return usageError(*failure);
    }
    Document doc;
    if (!options.in.empty()) {
        auto loaded = io::openNative(options.in);
        if (!loaded) {
            return fail(std::format("{}: {}", options.in, loaded.error().message));
        }
        // On stderr, which leaves --json's output alone: what a newer Ghostnote
        // added is lost when the song is saved here (ADR-0139).
        for (const std::string& warning : loaded->warnings) {
            std::cerr << std::format("warning: {}: {}\n", options.in, warning);
        }
        doc = Document(std::move(loaded->song));
    }
    // What --changes compares the result with: a copy that shares every
    // measure (ADR-0051), so it costs little.
    const std::optional<Song> before =
        options.changes ? std::optional<Song>(doc.song()) : std::nullopt;
    const auto& steps = options.steps;
    StepState state;
    auto sources = openSources(options.from);
    if (!sources) {
        return fail(sources.error());
    }
    state.sources = std::move(*sources);
    state.fontMetadata = defaultFontMetadata();
    for (std::size_t i = 0; i < steps.size(); ++i) {
        try {
            runStep(doc, steps[i], state);
        } catch (const StepSyntaxError& error) {
            return usageError(
                Failure{.message = std::format("step {} ({}): {}", i + 1, steps[i], error.what()),
                        .hint = error.hint(),
                        .valid = error.valid()});
        } catch (const std::exception& error) {
            return fail(std::format("step {} ({}): {}", i + 1, steps[i], error.what()));
        }
    }
    if (!options.out.empty()) {
        try {
            io::saveNative(doc.song(), options.out);
        } catch (const std::exception& error) {
            return fail(error.what());
        }
        doc.markSaved();
    }
    if (before) {
        printChanges(json, *before, doc, state, options.maxBytes);
    } else if (json) {
        printJson(doc, state);
    } else {
        printText(doc, state);
    }
    return kExitOk;
}

struct FrettingOptions {
    std::string file;
    std::vector<std::size_t> measures; // FIRST LAST
    std::vector<std::size_t> tracks;
};

// The strings and frets fretting would choose for a song, without changing it.
int runFretting(bool json, const FrettingOptions& options) {
    auto song = openSong(options.file);
    if (!song) {
        return fail(song.error());
    }
    core::Fretting what{.tracks = options.tracks};
    if (!options.measures.empty()) {
        const auto measures = readMeasures(options.measures, song->measureCount());
        if (!measures) {
            return usageError(measures.error());
        }
        what.first = measures->first;
        what.count = measures->last - measures->first + 1;
    }
    core::FrettingResult result;
    try {
        result = core::chooseFrets(*song, what);
    } catch (const std::out_of_range& error) {
        return usageError(error.what());
    }
    if (json) {
        JsonWriter out;
        out.beginObject().field("file", options.file).key("before");
        writeHandMoves(out, result.before);
        out.key("after");
        writeHandMoves(out, result.after);
        out.key("moves").beginArray();
        for (const core::FretMove& move : result.moves) {
            out.beginObject()
                .field("track", move.track)
                .field("staff", move.staff)
                .field("measure", move.measure)
                .field("voice", move.voice)
                .field("beat", move.beat);
            if (move.grace) {
                out.field("grace", *move.grace);
            }
            out.field("note", move.note)
                .key("from")
                .beginObject()
                .field("string", move.from.string)
                .field("fret", move.from.fret)
                .endObject()
                .key("to")
                .beginObject()
                .field("string", move.to.string)
                .field("fret", move.to.fret)
                .endObject()
                .endObject();
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    std::cout << std::format("hand before: {}\nhand after: {}\n{} note(s) moved\n",
                             handMovesText(result.before), handMovesText(result.after),
                             result.moves.size());
    for (const core::FretMove& move : result.moves) {
        std::cout << std::format(
            "track {} measure {} voice {} beat {}{}: string {} fret {} -> string {} fret {}\n",
            move.track + 1, move.measure + 1, move.voice + 1, move.beat + 1,
            move.grace ? " (grace)" : "", move.from.string, move.from.fret, move.to.string,
            move.to.fret);
    }
    return kExitOk;
}

// The app's commands and how ghostnote-cli reaches each (ADR-0233).
int runAppCommands(bool json) {
    const auto commands = appCommands();
    std::size_t bySteps = 0;
    for (const AppCommand& command : commands) {
        if (!command.steps.empty()) {
            ++bySteps;
        }
    }
    if (json) {
        JsonWriter out;
        out.beginObject().key("commands").beginArray();
        for (const AppCommand& command : commands) {
            out.beginObject().field("id", command.id);
            if (command.steps.empty()) {
                out.field("window", command.window);
            } else {
                out.field("steps", command.steps);
            }
            if (!command.command.empty()) {
                out.field("command", command.command);
            }
            out.endObject();
        }
        out.endArray()
            .field("bySteps", bySteps)
            .field("window", commands.size() - bySteps)
            .endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    std::string text;
    for (const AppCommand& command : commands) {
        text += std::format("{:<28} ", command.id);
        text += command.steps.empty() ? std::format("needs the window: {}", command.window)
                                      : std::string(command.steps);
        if (!command.command.empty()) {
            text += std::format(" (ghostnote-cli {})", command.command);
        }
        text += '\n';
    }
    text += std::format("{} commands: {} by steps, {} need the window\n", commands.size(), bySteps,
                        commands.size() - bySteps);
    std::cout << text;
    return kExitOk;
}

} // namespace

void addEditCommands(CLI::App& app, Context& context) {
    auto options = std::make_shared<EditOptions>();
    auto* editCommand = app.add_subcommand(
        "edit", "Apply undoable edits to a song and print the result and its history");
    editCommand->add_option("--in", options->in, "Start from this .ghost file (default: new song)");
    editCommand->add_option("--out", options->out, "Save the result to this .ghost file");
    // One file each time it is given, so that the steps after it stay steps.
    editCommand
        ->add_option("--from", options->from,
                     "Another .ghost file open beside it, which \"copy ... from <n>\" "
                     "copies from: the first is song 1 (repeat for more)")
        ->allow_extra_args(false);
    auto* changes =
        editCommand->add_flag("--changes", options->changes,
                              "Reply with what changed alone: the measures, tracks and rest of "
                              "the song, the issues raised and cleared, the caret and the history");
    editCommand
        ->add_option("--max-bytes", options->maxBytes,
                     std::format("The bytes the --changes reply may take, {} to {} (default: "
                                 "{}); the issues past them are counted, not listed",
                                 kLeastReplyBytes, kMostReplyBytes, kReplyBytes))
        ->needs(changes);
    editCommand->add_option("steps", options->steps,
                            "Steps in order, each quoted (\"note 0 0 6 3 4\")");
    // --help takes a section of the steps (ADR-0232), so it is an option of
    // edit's own in place of the parser's flag.
    editCommand->set_help_flag();
    auto* help = editCommand
                     ->add_option("-h,--help", options->help,
                                  "This help and the sections of the steps; with a section (or "
                                  "a step's verb), the forms of its steps")
                     ->expected(0, 1);
    editCommand->callback([&context, options, editCommand, help] {
        context.exitCode = help->count() > 0
                               ? printEditHelp(context.json, *editCommand, options->help)
                               : runEdit(context.json, *options);
    });

    app.add_subcommand("app-commands",
                       "List the app's commands and the edit steps that do each, or why it "
                       "needs the window")
        ->callback([&context] { context.exitCode = runAppCommands(context.json); });

    auto fretting = std::make_shared<FrettingOptions>();
    auto* frettingCommand = app.add_subcommand(
        "fretting",
        "Show the strings and frets that keep the fretting hand from jumping (ADR-0196)");
    addSongFile(*frettingCommand, fretting->file);
    frettingCommand
        ->add_option("--measures", fretting->measures,
                     "The first and last measure, from 0 (default: every measure)")
        ->expected(2);
    frettingCommand->add_option("--track", fretting->tracks,
                                "A track (0 = first; repeat for more; default: every track)");
    frettingCommand->callback(
        [&context, fretting] { context.exitCode = runFretting(context.json, *fretting); });
}

} // namespace ghostnote::cli
