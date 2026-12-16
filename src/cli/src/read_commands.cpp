// SPDX-License-Identifier: AGPL-3.0-or-later
// read and find: a song's measures in the compact notation of ADR-0231, each
// line an edit step that writes it back, and the beats, sections and issues
// that match what is asked for, in the same notation.
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/steps/compact_notation.hpp>
#include <ghostnote/steps/names.hpp>

#include "common.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::cli {

using steps::beatText;
using steps::hasMark;
using steps::markNames;
using steps::readLines;
using steps::ReadRange;
using steps::StaffMeasure;
using steps::staffName;

namespace {

struct RangeOptions {
    std::string file;
    std::vector<std::size_t> measures; // FIRST LAST
    std::vector<std::size_t> tracks;
    PageOptions page;
};

struct FindOptions {
    RangeOptions range;
    std::string notes;
    std::string technique;
    std::string section;
    bool sections = false;
    bool issues = false;
};

// The measures and tracks asked for, or why they are not in the song.
std::expected<ReadRange, Failure> rangeOf(const core::Song& song, const RangeOptions& options) {
    const auto measures = readMeasures(options.measures, song.measureCount());
    if (!measures) {
        return std::unexpected(measures.error());
    }
    ReadRange range;
    range.first = measures->first;
    range.last = measures->last;
    for (const std::size_t track : options.tracks) {
        if (track >= song.trackCount()) {
            std::vector<std::string> tracks;
            for (std::size_t t = 0; t < song.trackCount(); ++t) {
                tracks.push_back(std::format("{}", t));
            }
            return std::unexpected(
                Failure{.message = std::format("no track {}: the song has {} tracks", track,
                                               song.trackCount()),
                        .hint = "--tracks counts them from 0",
                        .valid = std::move(tracks)});
        }
    }
    range.tracks = options.tracks;
    if (range.tracks.empty()) {
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            range.tracks.push_back(t);
        }
    }
    return range;
}

void addRangeOptions(CLI::App& command, RangeOptions& options, std::string_view items) {
    addSongFile(command, options.file);
    command.add_option("--measures", options.measures, "The first and last measure, from 0")
        ->expected(2);
    command.add_option("--tracks", options.tracks, "The tracks, from 0 (default: every track)");
    command.add_option("--max-bytes", options.page.maxBytes,
                       std::format("The bytes the reply may take, {} to {} (default: {}); the "
                                   "line more: says how many {} are left",
                                   kLeastReplyBytes, kMostReplyBytes, kReplyBytes, items));
    command.add_option("--from", options.page.from,
                       std::format("The first of the {} to print, from 0, as more: says", items));
}

int runRead(bool json, const RangeOptions& options) {
    const auto song = openSong(options.file);
    if (!song) {
        return fail(song.error());
    }
    const auto range = rangeOf(*song, options);
    if (!range) {
        return usageError(range.error());
    }
    const std::vector<std::string> lines =
        song->measureCount() == 0 ? std::vector<std::string>{} : readLines(*song, *range);
    if (const auto failure = pageFailure(options.page, lines.size(), "lines")) {
        return usageError(*failure);
    }
    // The reply with the lines from..end, and how many more there are.
    const auto reply = [&](const ReplyPage& page) {
        if (!json) {
            std::string text;
            for (std::size_t i = page.from; i < page.end; ++i) {
                (text += lines[i]) += '\n';
            }
            return page.more == 0 ? text : text + moreText(page, "lines");
        }
        JsonWriter out;
        out.beginObject()
            .field("measures", song->measureCount())
            .field("first", range->first)
            .field("last", range->last)
            .key("lines")
            .beginArray();
        for (std::size_t i = page.from; i < page.end; ++i) {
            out.value(lines[i]);
        }
        out.endArray();
        writeMore(out, page);
        out.endObject();
        return out.text() + '\n';
    };
    // The bytes of each line: with its end, or as a JSON string with a comma.
    std::vector<std::size_t> sizes;
    sizes.reserve(lines.size());
    for (const std::string& line : lines) {
        sizes.push_back((json ? JsonWriter().value(line).text().size() : line.size()) + 1);
    }
    const std::size_t fixed = reply(ReplyPage{}).size();
    std::cout << reply(replyPage(sizes, options.page.from, options.page.maxBytes, fixed));
    return kExitOk;
}

// ---- find ---------------------------------------------------------------------

// The notes --notes asks for: a pitch ("E4"), a pitch in any octave ("E",
// "F#"), a string and fret ("6:3"), or a drum's key ("d38").
struct NoteFilter {
    std::optional<int> midi;
    std::optional<int> pitchClass;
    std::optional<core::FretPosition> position;
    bool drum = false; // a key of the drum kit, on percussion tracks only

    [[nodiscard]] bool matches(const core::Note& note, bool percussion) const {
        if (drum != percussion && midi) {
            return false;
        }
        if (position) {
            return note.position == position;
        }
        if (midi) {
            return note.pitch.midiNumber() == *midi;
        }
        return note.pitch.midiNumber() % core::kSemitonesPerOctave == *pitchClass;
    }
};

std::optional<NoteFilter> noteFilterOf(std::string_view text) {
    NoteFilter filter;
    if (const std::size_t colon = text.find(':'); colon != std::string_view::npos) {
        int string = 0;
        int fret = 0;
        const std::string_view left = text.substr(0, colon);
        const std::string_view right = text.substr(colon + 1);
        if (std::from_chars(left.data(), left.data() + left.size(), string).ptr !=
                left.data() + left.size() ||
            std::from_chars(right.data(), right.data() + right.size(), fret).ptr !=
                right.data() + right.size() ||
            left.empty() || right.empty() || string < 1 || string > 127 || fret < 0 || fret > 127) {
            return std::nullopt;
        }
        filter.position = core::FretPosition{.string = static_cast<std::int8_t>(string),
                                             .fret = static_cast<std::int8_t>(fret)};
        return filter;
    }
    if (text.size() > 1 && text.front() == 'd') {
        int key = -1;
        const std::string_view digits = text.substr(1);
        if (std::from_chars(digits.data(), digits.data() + digits.size(), key).ptr ==
                digits.data() + digits.size() &&
            core::isMidi(key)) {
            filter.midi = key;
            filter.drum = true;
            return filter;
        }
        return std::nullopt;
    }
    if (const auto pitch = core::Pitch::parse(text)) {
        filter.midi = pitch->midiNumber();
        return filter;
    }
    if (const auto pitch = core::Pitch::parse(std::string(text) + "4")) {
        filter.pitchClass = pitch->midiNumber() % core::kSemitonesPerOctave;
        return filter;
    }
    return std::nullopt;
}

// A section: its name and the measures it spans.
struct Section {
    std::string name;
    std::size_t first = 0;
    std::size_t last = 0;
};

std::vector<Section> sectionsOf(const core::Song& song) {
    std::vector<Section> sections;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const std::string& name = song.measureHeader(m).section;
        if (name.empty()) {
            continue;
        }
        if (!sections.empty()) {
            sections.back().last = m - 1;
        }
        sections.push_back(Section{.name = name, .first = m, .last = song.measureCount() - 1});
    }
    return sections;
}

// Where a beat or an issue is, as the steps name it: the staff, the measure,
// the beat from 0, and the voice from 1 when it is not the first.
std::string placeText(std::size_t track, std::size_t staff, std::size_t measure,
                      std::optional<std::size_t> beat, std::size_t voice) {
    std::string text = std::format("{} {}", staffName(track, staff), measure);
    if (beat) {
        text += std::format(" {}", *beat);
    }
    if (voice > 0) {
        text += std::format(" v{}", voice + 1);
    }
    return text;
}

std::string issueDetail(const core::Song& song, const core::Issue& issue) {
    if (issue.kind != core::IssueKind::VoiceIncomplete &&
        issue.kind != core::IssueKind::VoiceOverfull) {
        return issue.note ? std::format(", note {}", *issue.note) : std::string();
    }
    const core::Voice& voice =
        song.track(issue.track).staff(issue.staff).measure(issue.measure).voices[issue.voice];
    const core::TimeSignature time = song.measureHeader(issue.measure).timeSignature;
    const core::Fraction gap = core::voiceGap(voice, time);
    if (gap < core::Fraction(0)) {
        return std::format(": {} long", (core::Fraction(0) - gap).toString());
    }
    std::string text = std::format(": {} short", gap.toString());
    if (const auto rests = core::restsToFill(voice, time)) {
        text += ", rests";
        for (const core::Duration& rest : *rests) {
            (text += ' ') += rest.toString();
        }
    }
    return text;
}

int runFind(bool json, const FindOptions& options) {
    const bool anything = !options.notes.empty() || !options.technique.empty() ||
                          options.sections || !options.section.empty() || options.issues;
    if (!anything) {
        return usageError(
            Failure{.message = "find: say what to find",
                    .hint = "--notes <pitch|pitch class|string:fret|dKEY>, --technique <mark>, "
                            "--sections, --section <name> or --issues"});
    }
    std::optional<NoteFilter> notes;
    if (!options.notes.empty()) {
        notes = noteFilterOf(options.notes);
        if (!notes) {
            return usageError(Failure{
                .message = std::format("--notes: not a note: {}", options.notes),
                .hint = "a pitch (E4), a pitch in any octave (E, F#), a string and fret (6:3) "
                        "or a drum's key (d38)"});
        }
    }
    if (!options.technique.empty() &&
        std::ranges::find(markNames(), options.technique) == markNames().end()) {
        return usageError(
            Failure{.message = std::format("--technique: not a mark: {}", options.technique),
                    .hint = "a mark as read writes it: of a note (pm, h, b...), of a beat (cresc, "
                            "strum...), a dynamic, or grace",
                    .valid = std::vector<std::string>(markNames().begin(), markNames().end())});
    }
    const auto song = openSong(options.range.file);
    if (!song) {
        return fail(song.error());
    }
    auto range = rangeOf(*song, options.range);
    if (!range) {
        return usageError(range.error());
    }
    const std::vector<Section> sections = sectionsOf(*song);
    if (!options.section.empty()) {
        const auto section = std::ranges::find(sections, options.section, &Section::name);
        if (section == sections.end()) {
            std::vector<std::string> names;
            for (const Section& each : sections) {
                names.push_back(each.name);
            }
            return usageError(Failure{
                .message = std::format("--section: the song has no section {}", options.section),
                .hint = names.empty() ? "the song has no sections: the edit step section names "
                                        "one"
                                      : "find --sections lists them",
                .valid = std::move(names)});
        }
        range->first = std::max(range->first, section->first);
        range->last = std::min(range->last, section->last);
    }

    // The matches, each as the reply prints it (a line, or a JSON object),
    // with the array of the JSON reply it goes in.
    enum class Array : std::uint8_t { Sections, Beats, Issues };
    struct Match {
        Array array = Array::Sections;
        std::string item;
    };
    std::vector<Match> matches;
    const bool listSections = options.sections || (!options.section.empty() && !notes &&
                                                   options.technique.empty() && !options.issues);
    const bool listBeats = notes || !options.technique.empty();
    if (listSections) {
        for (const Section& section : sections) {
            if (!options.section.empty() && section.name != options.section) {
                continue;
            }
            matches.push_back(
                {.array = Array::Sections,
                 .item = json ? JsonWriter()
                                    .beginObject()
                                    .field("name", section.name)
                                    .field("first", section.first)
                                    .field("last", section.last)
                                    .endObject()
                                    .text()
                              : std::format("section {} {}: measures {} to {}", section.first,
                                            section.name, section.first, section.last)});
        }
    }
    if (listBeats) {
        for (std::size_t m = range->first; m <= range->last && m < song->measureCount(); ++m) {
            for (const std::size_t t : range->tracks) {
                const core::Track& track = song->track(t);
                for (std::size_t s = 0; s < track.staffCount(); ++s) {
                    const core::Measure& measure = track.staff(s).measure(m);
                    for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
                        const auto& beats = measure.voices[v].beats;
                        for (std::size_t b = 0; b < beats.size(); ++b) {
                            const core::Beat& beat = beats[b];
                            const bool percussion =
                                track.instrument().kind == core::InstrumentKind::Percussion;
                            const auto noteMatches = [&](const core::Note& note) {
                                return notes->matches(note, percussion);
                            };
                            const bool graceMatches =
                                notes &&
                                std::ranges::any_of(beat.graces, [&](const core::Grace& g) {
                                    return std::ranges::any_of(g.notes, noteMatches);
                                });
                            if (notes && !std::ranges::any_of(beat.notes, noteMatches) &&
                                !graceMatches) {
                                continue;
                            }
                            if (!options.technique.empty() && !hasMark(beat, options.technique)) {
                                continue;
                            }
                            const std::string text = beatText(
                                *song, StaffMeasure{.track = t, .staff = s, .measure = m}, v, b);
                            matches.push_back(
                                {.array = Array::Beats,
                                 .item =
                                     json ? JsonWriter()
                                                .beginObject()
                                                .field("track", t)
                                                .field("staff", s)
                                                .field("measure", m)
                                                .field("voice", v + 1)
                                                .field("beat", b)
                                                .field("text", text)
                                                .endObject()
                                                .text()
                                          : std::format("{}: {}", placeText(t, s, m, b, v), text)});
                        }
                    }
                }
            }
        }
    }
    if (options.issues) {
        for (const core::Issue& issue : core::validate(*song)) {
            if (issue.measure < range->first || issue.measure > range->last ||
                std::ranges::find(range->tracks, issue.track) == range->tracks.end()) {
                continue;
            }
            if (!json) {
                matches.push_back(
                    {.array = Array::Issues,
                     .item = std::format("{}: {}{}",
                                         placeText(issue.track, issue.staff, issue.measure,
                                                   issue.beat, issue.voice),
                                         core::issueName(issue.kind), issueDetail(*song, issue))});
                continue;
            }
            JsonWriter out;
            out.beginObject()
                .field("kind", core::issueName(issue.kind))
                .field("track", issue.track)
                .field("staff", issue.staff)
                .field("measure", issue.measure)
                .field("voice", issue.voice + 1);
            if (issue.beat) {
                out.field("beat", *issue.beat);
            }
            if (issue.note) {
                out.field("note", *issue.note);
            }
            out.endObject();
            matches.push_back({.array = Array::Issues, .item = out.text()});
        }
    }
    if (const auto failure = pageFailure(options.range.page, matches.size(), "matches")) {
        return usageError(*failure);
    }

    // The reply with the matches from..end: the lines, how many matches in
    // all and how many more after these; or the JSON arrays, the count and
    // "more".
    const auto reply = [&](const ReplyPage& page) {
        if (!json) {
            std::string text;
            for (std::size_t i = page.from; i < page.end; ++i) {
                (text += matches[i].item) += '\n';
            }
            text += matches.size() == 1 ? std::string("1 match\n")
                                        : std::format("{} matches\n", matches.size());
            return page.more == 0 ? text : text + moreText(page, "matches");
        }
        JsonWriter out;
        out.beginObject();
        const auto array = [&](Array which, std::string_view name) {
            out.key(name).beginArray();
            for (std::size_t i = page.from; i < page.end; ++i) {
                if (matches[i].array == which) {
                    out.raw(matches[i].item);
                }
            }
            out.endArray();
        };
        if (listSections) {
            array(Array::Sections, "sections");
        }
        if (listBeats) {
            array(Array::Beats, "beats");
        }
        if (options.issues) {
            array(Array::Issues, "issues");
        }
        out.field("count", matches.size());
        writeMore(out, page);
        out.endObject();
        return out.text() + '\n';
    };
    std::vector<std::size_t> sizes;
    sizes.reserve(matches.size());
    for (const Match& match : matches) {
        sizes.push_back(match.item.size() + 1); // a line's end, or a comma
    }
    const std::size_t fixed = reply(ReplyPage{}).size();
    std::cout << reply(
        replyPage(sizes, options.range.page.from, options.range.page.maxBytes, fixed));
    return kExitOk;
}

} // namespace

void addReadCommands(CLI::App& app, Context& context) {
    auto read = std::make_shared<RangeOptions>();
    auto* readCommand = app.add_subcommand(
        "read", "Print measures in the compact notation (ADR-0231): one line per measure and "
                "staff, each an edit step that writes it back");
    addRangeOptions(*readCommand, *read, "lines");
    readCommand->callback([&context, read] { context.exitCode = runRead(context.json, *read); });

    auto find = std::make_shared<FindOptions>();
    auto* findCommand = app.add_subcommand(
        "find", "Print the beats with a note or a technique, the sections and the issues of a "
                "song: the matches only, in the notation read prints");
    addRangeOptions(*findCommand, find->range, "matches");
    findCommand->add_option("--notes", find->notes,
                            "Beats with this note: a pitch (E4), a pitch in any octave (E), a "
                            "string and fret (6:3) or a drum's key (d38)");
    findCommand->add_option("--technique", find->technique,
                            "Beats with this mark, as read writes it (pm, h, b, cresc...)");
    findCommand->add_flag("--sections", find->sections, "The sections and their measures");
    findCommand->add_option("--section", find->section,
                            "Only the measures of this section (alone: the section itself)");
    findCommand->add_flag("--issues", find->issues, "What validation finds wrong");
    findCommand->callback([&context, find] { context.exitCode = runFind(context.json, *find); });
}

} // namespace ghostnote::cli
