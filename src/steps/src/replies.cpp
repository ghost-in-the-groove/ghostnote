// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song_outline.hpp>
#include <ghostnote/steps/compact_notation.hpp>
#include <ghostnote/steps/replies.hpp>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <format>
#include <utility>
namespace ghostnote::steps {
using core::Document;
using core::MeasureSpan;
using core::Song;
std::optional<Failure> pageFailure(const PageOptions& options, std::size_t count,
                                   std::string_view items) {
    if (options.maxBytes < kLeastReplyBytes || options.maxBytes > kMostReplyBytes) {
        return Failure{.message = std::format("--max-bytes {}: a reply takes {} to {} bytes",
                                              options.maxBytes, kLeastReplyBytes, kMostReplyBytes),
                       .hint = std::format("{} when --max-bytes is not given", kReplyBytes)};
    }
    if (options.from > 0 && options.from >= count) {
        return Failure{
            .message = std::format("--from {}: the reply has {} {}", options.from, count, items),
            .hint = std::format("--from counts the {} from 0, as the line more: says", items)};
    }
    return std::nullopt;
}

std::string moreText(const ReplyPage& page, std::string_view items) {
    return std::format("more: {} {}, {} bytes: --from {}\n", page.more, items, page.moreBytes,
                       page.end);
}

void writeMore(JsonWriter& json, const ReplyPage& page) {
    if (page.more == 0) {
        return;
    }
    json.key("more")
        .beginObject()
        .field("count", page.more)
        .field("bytes", page.moreBytes)
        .field("from", page.end)
        .endObject();
}

namespace {
// `"name":3`, or `"name":null` without a value.
void writeOptional(JsonWriter& json, std::string_view name,
                   const std::optional<std::size_t>& value) {
    json.key(name);
    if (value) {
        json.value(*value);
    } else {
        json.null();
    }
}

} // namespace
void writeHandMoves(JsonWriter& json, const core::HandMoves& moves) {
    json.beginObject()
        .field("shifts", moves.shifts)
        .field("frets", moves.frets)
        .field("stretches", moves.stretches)
        .endObject();
}

std::string handMovesText(const core::HandMoves& moves) {
    return std::format("{} shift{} over {} fret{}, {} stretch{}", moves.shifts,
                       moves.shifts == 1 ? "" : "s", moves.frets, moves.frets == 1 ? "" : "s",
                       moves.stretches, moves.stretches == 1 ? "" : "es");
}

namespace {

bool isVoiceLength(core::IssueKind kind) {
    return kind == core::IssueKind::VoiceIncomplete || kind == core::IssueKind::VoiceOverfull;
}

// The voice an issue of its length is about, and its measure's time signature.
std::pair<const core::Voice&, core::TimeSignature> voiceOf(const core::Song& song,
                                                           const core::Issue& issue) {
    return {song.track(issue.track).staff(issue.staff).measure(issue.measure).voices[issue.voice],
            song.measureHeader(issue.measure).timeSignature};
}

} // namespace

void writeIssues(JsonWriter& json, const core::Song& song, std::span<const core::Issue> issues) {
    json.beginArray();
    for (const auto& issue : issues) {
        json.beginObject()
            .field("kind", core::issueName(issue.kind))
            .field("track", issue.track)
            .field("staff", issue.staff)
            .field("measure", issue.measure)
            .field("voice", issue.voice);
        writeOptional(json, "beat", issue.beat);
        writeOptional(json, "note", issue.note);
        // How much a voice is short (positive) or long (negative), and the
        // rests that would fill a short one (null when none can).
        if (isVoiceLength(issue.kind)) {
            const auto [voice, time] = voiceOf(song, issue);
            json.field("gap", core::voiceGap(voice, time).toString()).key("rests");
            if (const auto rests = core::restsToFill(voice, time)) {
                json.beginArray();
                for (const core::Duration& rest : *rests) {
                    json.value(rest.toString());
                }
                json.endArray();
            } else {
                json.null();
            }
        }
        json.endObject();
    }
    json.endArray();
}

std::string issueText(const core::Song& song, const core::Issue& issue) {
    std::string text =
        std::format("{} (track {}, staff {}, measure {}, voice {})", core::issueName(issue.kind),
                    issue.track, issue.staff, issue.measure, issue.voice);
    if (isVoiceLength(issue.kind)) {
        const auto [voice, time] = voiceOf(song, issue);
        const core::Fraction gap = core::voiceGap(voice, time);
        if (gap > core::Fraction(0)) {
            text += std::format(": {} short", gap.toString());
            if (const auto rests = core::restsToFill(voice, time)) {
                text += ", rests";
                for (const core::Duration& rest : *rests) {
                    (text += ' ') += rest.toString();
                }
            }
        } else {
            text += std::format(": {} long", (core::Fraction(0) - gap).toString());
        }
    }
    return text;
}

namespace {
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

} // namespace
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
std::string changesReply(bool json, const Song& before, const Document& doc, const StepState& state,
                         std::size_t maxBytes, core::SongChanges* details) {
    const Song& song = doc.song();
    core::SongChanges changes = core::songChanges(before, song);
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
            for (const core::TrackChange& change : changes.tracks) {
                out.beginObject().field("track", change.track).key("parts").beginArray();
                for (const std::string_view part : change.parts) {
                    out.value(part);
                }
                out.endArray().endObject();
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
            for (const core::TrackChange& change : changes.tracks) {
                text += std::format(" {} (", change.track);
                for (const std::string_view part : change.parts) {
                    (text += part) += ", ";
                }
                text.replace(text.size() - 2, 2, ")");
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
    auto text = reply(replyPage(sizes, 0, maxBytes, fixed));
    if (details) {
        *details = std::move(changes);
    }
    return text;
}

namespace {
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

// ---- find ---------------------------------------------------------------------

// The notes --notes asks for: a pitch ("E4"), a pitch in any octave ("E",
// "F#"), a string and fret ("6:3"), or a drum's key ("d38").
struct NoteFilter {
    std::optional<int> midi;    // a pitch, on the tracks that are not percussion
    std::optional<int> drumKey; // a key of the drum kit, on percussion tracks
    std::optional<int> pitchClass;
    std::optional<core::FretPosition> position;

    [[nodiscard]] bool matches(const core::Note& note, bool percussion) const {
        if (position) {
            return note.position == position;
        }
        if (midi || drumKey) {
            const std::optional<int>& wanted = percussion ? drumKey : midi;
            return wanted && note.pitch.midiNumber() == *wanted;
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
    // "d38" is a key of the drum kit and "d5" also the note D5: each kind of
    // track takes its own.
    if (text.size() > 1 && text.front() == 'd') {
        int key = -1;
        const std::string_view digits = text.substr(1);
        if (std::from_chars(digits.data(), digits.data() + digits.size(), key).ptr ==
                digits.data() + digits.size() &&
            core::isMidi(key)) {
            filter.drumKey = key;
        }
    }
    if (const auto pitch = core::Pitch::parse(text)) {
        filter.midi = pitch->midiNumber();
    }
    if (filter.midi || filter.drumKey) {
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

// A row of the song's outline: the section that starts at the measure, if any,
// and what changes there.
std::string outlineRow(const core::OutlineRow& row, bool json) {
    if (json) {
        JsonWriter out;
        out.beginObject().field("measure", row.measure);
        if (!row.section.empty()) {
            out.field("name", row.section).field("last", row.last);
        }
        if (row.tempo) {
            out.field("tempo", row.tempo->bpm());
            if (row.tempo->beatUnit() != core::Duration{}) {
                out.field("beat", row.tempo->beatUnit().toString());
            }
        }
        if (row.time) {
            out.field("time", row.time->toString());
        }
        if (row.key) {
            out.field("key", row.key->toString());
        }
        out.endObject();
        return out.text();
    }
    std::string text = row.section.empty()
                           ? std::format("measure {}:", row.measure)
                           : std::format("section {} {}: measures {} to {}", row.measure,
                                         row.section, row.measure, row.last);
    if (row.tempo) {
        text += std::format(" tempo {}", row.tempo->bpm());
        if (row.tempo->beatUnit() != core::Duration{}) {
            text += std::format(" beat {}", row.tempo->beatUnit().toString());
        }
    }
    if (row.time) {
        text += std::format(" time {}", row.time->toString());
    }
    if (row.key) {
        text += std::format(" key {}", row.key->toString());
    }
    return text;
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

} // namespace
std::expected<std::string, Failure> readReply(const core::Song& input, const RangeOptions& options,
                                              bool json) {
    const auto* song = &input;
    const auto range = rangeOf(*song, options);
    if (!range) {
        return std::unexpected(range.error());
    }
    const std::vector<std::string> lines =
        song->measureCount() == 0 ? std::vector<std::string>{} : readLines(*song, *range);
    if (const auto failure = pageFailure(options.page, lines.size(), "lines")) {
        return std::unexpected(*failure);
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
    return reply(replyPage(sizes, options.page.from, options.page.maxBytes, fixed));
}

std::optional<Failure> findFailure(const FindOptions& options) {
    const bool anything = !options.notes.empty() || !options.technique.empty() ||
                          options.sections || options.outline || !options.section.empty() ||
                          options.issues;
    if (!anything) {
        return (Failure{.message = "find: say what to find",
                        .hint = "--notes <pitch|pitch class|string:fret|dKEY>, --technique <mark>, "
                                "--sections, --outline, --section <name> or --issues"});
    }
    std::optional<NoteFilter> notes;
    if (!options.notes.empty()) {
        notes = noteFilterOf(options.notes);
        if (!notes) {
            return (Failure{
                .message = std::format("--notes: not a note: {}", options.notes),
                .hint = "a pitch (E4), a pitch in any octave (E, F#), a string and fret (6:3) "
                        "or a drum's key (d38)"});
        }
    }
    if (!options.technique.empty() &&
        std::ranges::find(markNames(), options.technique) == markNames().end()) {
        return (Failure{.message = std::format("--technique: not a mark: {}", options.technique),
                        .hint =
                            "a mark as read writes it: of a note (pm, h, b...), of a beat (cresc, "
                            "strum...), a dynamic, or grace",
                        .valid = std::vector<std::string>(markNames().begin(), markNames().end())});
    }
    return std::nullopt;
}
std::expected<std::string, Failure> findReply(const core::Song& input, const FindOptions& options,
                                              bool json) {
    if (auto error = findFailure(options)) {
        return std::unexpected(std::move(*error));
    }
    const auto* song = &input;
    const auto notes =
        options.notes.empty() ? std::optional<NoteFilter>{} : noteFilterOf(options.notes);
    auto range = rangeOf(*song, options.range);
    if (!range) {
        return std::unexpected(range.error());
    }
    const std::vector<Section> sections = sectionsOf(*song);
    if (!options.section.empty()) {
        const auto section = std::ranges::find(sections, options.section, &Section::name);
        if (section == sections.end()) {
            std::vector<std::string> names;
            for (const Section& each : sections) {
                names.push_back(each.name);
            }
            return std::unexpected(Failure{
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
    enum class Array : std::uint8_t { Sections, Outline, Beats, Issues };
    struct Match {
        Array array = Array::Sections;
        std::string item;
    };
    std::vector<Match> matches;
    const bool listSections =
        options.sections || (!options.section.empty() && !notes && options.technique.empty() &&
                             !options.issues && !options.outline);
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
    if (options.outline) {
        for (const core::OutlineRow& row : core::songOutline(*song)) {
            if (row.measure >= range->first && row.measure <= range->last) {
                matches.push_back({.array = Array::Outline, .item = outlineRow(row, json)});
            }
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
        return std::unexpected(*failure);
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
        if (options.outline) {
            array(Array::Outline, "outline");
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
    return reply(replyPage(sizes, options.range.page.from, options.range.page.maxBytes, fixed));
}

} // namespace ghostnote::steps
