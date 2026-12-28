// SPDX-License-Identifier: AGPL-3.0-or-later
// Render subcommand: staves in standard notation, tablature or both, as the
// notation engine lays them out on one line (ADR-0012) or on pages (ADR-0014),
// printed as display lists or written as SVG.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/compression.hpp>
#include <ghostnote/io/write_file.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/cursor.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/font_outlines.hpp>
#include <ghostnote/notation/layout_issues.hpp>
#include <ghostnote/notation/layout_marks.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/pdf.hpp>
#include <ghostnote/notation/score_notes.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/staff_size.hpp>
#include <ghostnote/notation/svg.hpp>
#include <ghostnote/notation/symbol.hpp>
#include <ghostnote/notation/symbol_colours.hpp>
#include <ghostnote/notation/symbol_drawings.hpp>
#include <ghostnote/notation/symbol_note.hpp>

#include "common.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ghostnote::cli {

namespace {

using notation::kRoleCount;
using notation::Role;
using notation::roleName;

struct RenderOptions {
    std::string file;
    std::size_t track = 0;
    std::size_t staff = 0;
    std::vector<std::string> tracks; // "all" or indices: every staff of these tracks
    std::size_t first = 0;
    std::size_t count = notation::kAllMeasures;
    std::string view = "standard";
    // TRACK=VIEW: a track of `tracks` shown another way than `view` (ADR-0418).
    std::vector<std::string> trackViews;
    std::string tabRhythm = "auto";
    // SYMBOL=DRAWING: how the symbols with several drawings are drawn (ADR-0476).
    std::string symbols;
    bool playedStrokes = false; // what the playing styles decide too (ADR-0495)
    // A palette or SYMBOL=COLOUR: their colours in SVG and PDF.
    std::string symbolColours;
    // TRACK=MODE: a track of `tracks` with another tab rhythm mode than `tabRhythm` (SE-21).
    std::vector<std::string> trackTabRhythms;
    std::string layout = "line";
    // The song's layout settings unless given (ADR-0153).
    std::optional<std::string> paper;
    std::optional<double> staffSpace; // mm
    bool fitStaves = false;           // a smaller staff space for many staves (ADR-0171) or a
                                      // measure wider than the page (ADR-0176)
    std::optional<double> margin;     // mm
    double width = 0.0;       // staff spaces, for the scroll and strips layouts; 0: the paper's
    double stripHeight = 0.0; // staff spaces, for the strips layout; 0: the paper's height
    std::size_t measuresPerSystem = 0;
    bool noCredits = false;
    bool issues = false; // report what the layout could not keep (ADR-0150)
    bool marks = false;  // report where the layout is adjusted (ADR-0152)
    bool gaps = false;   // report where the short voices' gaps show (ADR-0021)
    std::string svg;
    std::string pdf;
    bool force = false; // replace files that are there
    std::string scoreStyle = "Bravura";
    std::string staffStroke = "auto";
    std::string metadata;
    double cursorAt = -1.0;       // seconds; negative for no cursor
    std::vector<double> timeAt;   // page (from 0), x and y in staff spaces; empty for none
    std::vector<double> symbolAt; // the same, for the symbol drawn there
    std::vector<double> noteAt;   // the same, for the note a click puts there (ADR-0200)
};

/// The playback cursor at `seconds`, as JSON ("null" when no page shows the
/// measure played then), the played measure it is in and, when playback
/// leaves the order of the page after it, the measure it goes to (ADR-0198).
struct CursorReport {
    std::string json = "null";
    std::string text;
};

CursorReport cursorReport(const core::Song& song, std::span<const notation::DisplayList> pages,
                          double seconds) {
    const audio::Sequence sequence(song);
    const std::size_t played = sequence.playedMeasureAt(seconds);
    if (played >= sequence.measures().size()) {
        return {.json = "null", .text = std::format("cursor at {} s: after the end\n", seconds)};
    }
    const audio::PlayedMeasure& measure = sequence.measures()[played];
    const double fraction = sequence.shareAt(played, seconds);
    const std::optional<notation::Cursor> cursor =
        notation::cursorAt(pages, measure.measure, fraction);
    if (!cursor) {
        return {.json = "null",
                .text = std::format("cursor at {} s: measure {} is not shown\n", seconds,
                                    measure.measure + 1)};
    }
    const std::optional<std::size_t> jump = sequence.jumpAfter(played);
    JsonWriter out;
    out.beginObject()
        .field("seconds", seconds)
        .field("played", played)
        .field("measure", measure.measure)
        .field("page", cursor->page)
        .field("x", cursor->x)
        .field("y", cursor->y)
        .field("height", cursor->height);
    // The keys of the notes that light up, in the order of the page, once each
    // where two views show them.
    out.key("notes").beginArray();
    const double offset =
        fraction * song.measureHeader(measure.measure).timeSignature.measureLength().toDouble();
    std::vector<core::RollNoteRef> lit;
    for (const notation::ScoreNote& note :
         notation::scoreNotes(pages[cursor->page], song, measure.measure)) {
        if (song.audible(note.ref.track) && notation::soundsAt(note, offset) &&
            std::ranges::find(lit, note.ref) == lit.end()) {
            lit.push_back(note.ref);
            out.value(note.key);
        }
    }
    out.endArray();
    if (jump) {
        out.field("jumpsTo", *jump);
    }
    out.endObject();
    return {.json = out.text(),
            .text = std::format("cursor at {} s: measure {}, page {}, x {}, y {}{}\n", seconds,
                                measure.measure + 1, cursor->page + 1, jsonNumber(cursor->x),
                                jsonNumber(cursor->y),
                                jump ? std::format(", then measure {}", *jump + 1) : "")};
}

/// When playback would start for a click at `at` (page, x, y), as JSON, with
/// the measure ("null" for both away from every measure).
CursorReport timeReport(const core::Song& song, std::span<const notation::DisplayList> pages,
                        std::span<const double> at) {
    const double page = at[0];
    const double x = at[1];
    const double y = at[2];
    std::optional<notation::MeasurePosition> position;
    if (page >= 0.0 && page == std::floor(page) && page < static_cast<double>(pages.size())) {
        position = notation::measurePositionAt(pages[static_cast<std::size_t>(page)], x, y);
    }
    std::optional<double> seconds;
    if (position) {
        seconds = audio::Sequence(song).secondsAt(position->measure, position->fraction);
    }
    JsonWriter out;
    out.beginObject().field("page", page).field("x", x).field("y", y);
    if (!position || !seconds) {
        out.key("measure").null().key("seconds").null().endObject();
        return {.json = out.text(),
                .text = std::format("time at page {}, x {}, y {}: no measure there\n",
                                    jsonNumber(page + 1.0), jsonNumber(x), jsonNumber(y))};
    }
    out.field("measure", position->measure).field("seconds", *seconds).endObject();
    return {.json = out.text(),
            .text = std::format("time at page {}, x {}, y {}: measure {}, {} s\n",
                                jsonNumber(page + 1.0), jsonNumber(x), jsonNumber(y),
                                position->measure + 1, jsonNumber(*seconds))};
}

/// What the layout of `pages` could not keep (ADR-0150): overlaps, and on pages
/// laid out with `page` the measures wider than the page and the systems that
/// start at a measure `layouts` keeps with the one before (ADR-0152), as a JSON
/// array and a line each.
CursorReport issuesReport(std::span<const notation::DisplayList> pages,
                          const notation::EngravingFont& font,
                          const std::optional<notation::PageLayoutOptions>& page,
                          std::span<const core::MeasureLayout> layouts) {
    const std::vector<notation::LayoutIssue> issues =
        page ? notation::layoutIssues(pages, font, *page, layouts)
             : notation::overlaps(pages, font);
    CursorReport report{.json = "[", .text = {}};
    for (std::size_t i = 0; i < issues.size(); ++i) {
        const notation::LayoutIssue& issue = issues[i];
        const bool overlap = issue.kind == notation::LayoutIssueKind::Overlap;
        const std::string roles =
            overlap ? std::format(R"(["{}","{}"])", roleName(issue.first), roleName(issue.second))
                    : std::string("[]");
        report.json += std::format(
            R"({}{{"kind":"{}","page":{},"measure":{},"roles":{},"box":[{},{},{},{}]}})",
            i == 0 ? "" : ",", notation::issueKindName(issue.kind), issue.page, issue.measure,
            roles, jsonNumber(issue.box.x), jsonNumber(issue.box.y), jsonNumber(issue.box.width),
            jsonNumber(issue.box.height));
        switch (issue.kind) {
        case notation::LayoutIssueKind::Overlap:
            report.text +=
                std::format("issue: {} overlaps {} in measure {} on page {} at x {}, y {}\n",
                            roleName(issue.first), roleName(issue.second), issue.measure + 1,
                            issue.page + 1, jsonNumber(issue.box.x), jsonNumber(issue.box.y));
            break;
        case notation::LayoutIssueKind::MeasureTooWide:
            report.text +=
                std::format("issue: measure {} on page {} is {} staff spaces too wide\n",
                            issue.measure + 1, issue.page + 1, jsonNumber(issue.box.width));
            break;
        case notation::LayoutIssueKind::KeepBroken:
            report.text += std::format(
                "issue: measure {} on page {} starts a system, though kept with the one before\n",
                issue.measure + 1, issue.page + 1);
            break;
        }
    }
    report.json += ']';
    if (issues.empty()) {
        report.text = "issues: none\n";
    }
    return report;
}

/// Where `pages`, laid out from `song` with `staves`, hold layout adjustments
/// (ADR-0152): the marks an editor shows over them, as a JSON array and a line
/// each.
CursorReport marksReport(std::span<const notation::DisplayList> pages, const core::Song& song,
                         std::span<const notation::StaffSelection> staves) {
    CursorReport report{.json = "[", .text = {}};
    bool first = true;
    for (std::size_t p = 0; p < pages.size(); ++p) {
        for (const notation::LayoutMark& mark : notation::layoutMarks(pages[p], song, staves)) {
            const std::string_view kind = notation::markKindName(mark.kind);
            report.json +=
                std::format(R"({}{{"kind":"{}","page":{},"measure":{},"x":{},"y":{},"value":{}}})",
                            first ? "" : ",", kind, p, mark.measure, jsonNumber(mark.x),
                            jsonNumber(mark.y), mark.value);
            first = false;
            report.text +=
                std::format("mark: {} at measure {} on page {}, x {}, y {}{}\n", kind,
                            mark.measure + 1, p + 1, jsonNumber(mark.x), jsonNumber(mark.y),
                            mark.value != 0 ? std::format(" ({})", mark.value) : std::string());
        }
    }
    report.json += ']';
    if (first) {
        report.text = "marks: none\n";
    }
    return report;
}

/// Where the gaps of the short voices of the tracks `staves` show on `pages`
/// (ADR-0021): the marks an editor shows over them, as a JSON array and a line
/// each.
CursorReport gapsReport(std::span<const notation::DisplayList> pages, const core::Song& song,
                        std::span<const notation::StaffSelection> staves,
                        const notation::EngravingFont& font) {
    std::vector<std::size_t> tracks;
    for (const notation::StaffSelection& staff : staves) {
        if (std::ranges::find(tracks, staff.track) == tracks.end()) {
            tracks.push_back(staff.track);
        }
    }
    const std::vector<core::Issue> issues = core::voiceLengthIssues(song, tracks);
    CursorReport report{.json = "[", .text = {}};
    bool first = true;
    for (std::size_t p = 0; p < pages.size(); ++p) {
        for (const notation::GapMark& gap : notation::gapMarks(pages[p], song, issues, font)) {
            report.json += std::format(
                R"({}{{"page":{},"track":{},"staff":{},"measure":{},"voice":{},"x":{},"y":{},"width":{},"height":{})",
                first ? "" : ",", p, gap.track, gap.staff, gap.measure, gap.voice,
                jsonNumber(gap.box.x), jsonNumber(gap.box.y), jsonNumber(gap.box.width),
                jsonNumber(gap.box.height));
            if (gap.polyphonic) {
                report.json += std::format(R"(,"barY":{},"barHeight":{})", jsonNumber(gap.barY),
                                           jsonNumber(gap.barHeight));
            }
            report.json += '}';
            first = false;
            report.text += std::format(
                "gap: measure {}, track {}, staff {}, voice {} on page {}, x {}, y {}, width {}, "
                "height {}\n",
                gap.measure + 1, gap.track + 1, gap.staff + 1, gap.voice + 1, p + 1,
                jsonNumber(gap.box.x), jsonNumber(gap.box.y), jsonNumber(gap.box.width),
                jsonNumber(gap.box.height));
        }
    }
    report.json += ']';
    if (first) {
        report.text = "gaps: none\n";
    }
    return report;
}

/// The symbol that is edited where it is drawn (ADR-0130), or else the one of
/// a guitar (ADR-0476) with the note it is written for, at `at` (page, x, y),
/// as JSON, with its role "null" when there is none there.
CursorReport symbolReport(const core::Song& song, std::span<const notation::DisplayList> pages,
                          const notation::EngravingFont& font, std::span<const double> at) {
    const double page = at[0];
    const double x = at[1];
    const double y = at[2];
    std::optional<notation::Symbol> symbol;
    const notation::DisplayList* list = nullptr;
    if (page >= 0.0 && page == std::floor(page) && page < static_cast<double>(pages.size())) {
        list = &pages[static_cast<std::size_t>(page)];
        symbol = notation::symbolAt(*list, {x, y}, notation::kEditedRoles, font);
        if (!symbol) {
            symbol = notation::symbolAt(*list, {x, y}, notation::kGuitarRoles, font);
        }
    }
    JsonWriter out;
    out.beginObject().field("page", page).field("x", x).field("y", y).key("role");
    if (!symbol) {
        out.null().endObject();
        return {.json = out.text(),
                .text = std::format("symbol at page {}, x {}, y {}: none there\n",
                                    jsonNumber(page + 1.0), jsonNumber(x), jsonNumber(y))};
    }
    out.string(notation::roleName(symbol->role))
        .field("measure", symbol->measure)
        .key("box")
        .beginArray()
        .value(symbol->box.x)
        .value(symbol->box.y)
        .value(symbol->box.width)
        .value(symbol->box.height)
        .endArray()
        .key("staff");
    if (symbol->staff) {
        const notation::StaffBox& on = list->staves[*symbol->staff];
        out.beginObject().field("track", on.track).field("staff", on.staff).endObject();
    } else {
        out.null();
    }
    if (const std::optional<notation::SymbolKind> kind = notation::symbolKind(symbol->role)) {
        out.field("symbol", notation::symbolName(*kind)).key("note");
        const auto near = notation::caretUnder(*list, song, *symbol, {x, y}, core::Caret{}, font);
        if (const auto note = near ? notation::symbolNote(song, *near, *kind) : std::nullopt) {
            out.beginObject()
                .field("measure", note->measure)
                .field("voice", note->voice)
                .field("beat", note->beat)
                .field("string", note->string)
                .endObject();
        } else {
            out.null();
        }
    }
    out.endObject();
    return {.json = out.text(),
            .text = std::format("symbol at page {}, x {}, y {}: {} of measure {}\n",
                                jsonNumber(page + 1.0), jsonNumber(x), jsonNumber(y),
                                notation::roleName(symbol->role), symbol->measure + 1)};
}

/// The note a click at `at` (page, x, y) puts on a standard staff (ADR-0200),
/// as JSON, with "written" null when it puts none there.
CursorReport noteReport(const core::Song& song, std::span<const notation::DisplayList> pages,
                        const notation::EngravingFont& font, std::span<const double> at) {
    const double page = at[0];
    const double x = at[1];
    const double y = at[2];
    std::optional<notation::NotePlace> place;
    if (page >= 0.0 && page == std::floor(page) && page < static_cast<double>(pages.size())) {
        place = notation::notePlaceAt(pages[static_cast<std::size_t>(page)], song, {x, y},
                                      core::Caret{}, font);
    }
    JsonWriter out;
    out.beginObject().field("page", page).field("x", x).field("y", y).key("written");
    if (!place) {
        out.null().endObject();
        return {.json = out.text(),
                .text = std::format("note at page {}, x {}, y {}: none there\n",
                                    jsonNumber(page + 1.0), jsonNumber(x), jsonNumber(y))};
    }
    const int octave = place->written >= 0 ? place->written / 7 : -((-place->written + 6) / 7);
    const std::string written = std::format(
        "{}{}", "CDEFGAB"[static_cast<std::size_t>(place->written - 7 * octave)], octave);
    out.string(written)
        .field("track", place->caret.track)
        .field("staff", place->caret.staff)
        .field("measure", place->caret.measure)
        .field("beat", place->caret.beat)
        .key("head");
    out.beginArray().value(place->head.x).value(place->head.y).endArray();
    out.endObject();
    return {.json = out.text(),
            .text = std::format("note at page {}, x {}, y {}: {} on measure {}, beat {}, track {}, "
                                "staff {}\n",
                                jsonNumber(page + 1.0), jsonNumber(x), jsonNumber(y), written,
                                place->caret.measure + 1, place->caret.beat + 1,
                                place->caret.track + 1, place->caret.staff + 1)};
}

void writePoint(JsonWriter& json, const notation::Point& p) {
    json.beginArray().value(p.x).value(p.y).endArray();
}

std::string_view viewName(notation::StaffView view) {
    return view == notation::StaffView::Tablature ? "tablature" : "standard";
}

std::string_view alignName(notation::TextAlign align) {
    switch (align) {
    case notation::TextAlign::Left:
        return "left";
    case notation::TextAlign::Right:
        return "right";
    case notation::TextAlign::Centre:
        break;
    }
    return "centre";
}

std::array<std::size_t, kRoleCount> countRoles(const notation::DisplayList& list) {
    std::array<std::size_t, kRoleCount> counts{};
    const auto count = [&counts](const auto& items) {
        for (const auto& item : items) {
            ++counts[static_cast<std::size_t>(item.role)];
        }
    };
    count(list.glyphs);
    count(list.lines);
    count(list.texts);
    count(list.curves);
    count(list.polygons);
    counts[static_cast<std::size_t>(Role::Beam)] += list.beams.size();
    return counts;
}

// The display list's fields, written into the object that holds them.
void writeDisplayList(JsonWriter& json, const notation::DisplayList& list) {
    const auto counts = countRoles(list);
    json.field("width", list.width)
        .field("top", list.top)
        .field("bottom", list.bottom)
        .key("counts")
        .beginObject();
    for (std::size_t r = 0; r < kRoleCount; ++r) {
        json.field(roleName(static_cast<Role>(r)), counts[r]);
    }
    json.endObject().key("systems").beginArray();
    for (const auto& box : list.systems) {
        json.beginObject()
            .field("firstMeasure", box.firstMeasure)
            .field("measureCount", box.measureCount)
            .field("x", box.x)
            .field("y", box.y)
            .field("width", box.width)
            .field("height", box.height)
            .field("top", box.top)
            .field("bottom", box.bottom)
            .endObject();
    }
    json.endArray().key("staves").beginArray();
    for (const auto& box : list.staves) {
        json.beginObject()
            .field("track", box.track)
            .field("staff", box.staff)
            .field("view", viewName(box.view))
            .field("x", box.x)
            .field("y", box.y)
            .field("width", box.width)
            .field("height", box.height)
            .field("lines", box.lines)
            .endObject();
    }
    json.endArray().key("measures").beginArray();
    for (const auto& box : list.measures) {
        json.beginObject()
            .field("index", box.index)
            .field("x", box.x)
            .field("width", box.width)
            .field("y", box.y)
            .field("height", box.height)
            .endObject();
    }
    json.endArray().key("columns").beginArray();
    for (const auto& column : list.columns) {
        json.beginObject()
            .field("measure", column.measure)
            .field("start", column.start.toString())
            .field("x", column.x)
            .endObject();
    }
    json.endArray().key("glyphs").beginArray();
    for (const auto& item : list.glyphs) {
        json.beginObject()
            .field("glyph", notation::glyphName(item.glyph))
            .field("role", roleName(item.role))
            .field("measure", item.measure)
            .key("at");
        writePoint(json, item.origin);
        if (item.scale != 1.0) {
            json.field("scale", item.scale);
        }
        json.endObject();
    }
    json.endArray().key("lines").beginArray();
    for (const auto& item : list.lines) {
        json.beginObject()
            .field("role", roleName(item.role))
            .field("measure", item.measure)
            .key("from");
        writePoint(json, item.from);
        json.key("to");
        writePoint(json, item.to);
        json.field("thickness", item.thickness);
        if (item.dash > 0.0) {
            json.field("dash", item.dash);
        }
        json.endObject();
    }
    json.endArray().key("beams").beginArray();
    for (const auto& item : list.beams) {
        json.beginObject().field("measure", item.measure).key("left");
        writePoint(json, item.left);
        json.key("right");
        writePoint(json, item.right);
        json.field("thickness", item.thickness).endObject();
    }
    json.endArray().key("texts").beginArray();
    for (const auto& item : list.texts) {
        json.beginObject()
            .field("text", item.text)
            .field("role", roleName(item.role))
            .field("measure", item.measure)
            .key("at");
        writePoint(json, item.origin);
        json.field("size", item.size)
            .field("align", alignName(item.align))
            .field("face", faceName(item.face))
            .field("knockout", item.knockout)
            .endObject();
    }
    json.endArray().key("curves").beginArray();
    for (const auto& item : list.curves) {
        json.beginObject()
            .field("role", roleName(item.role))
            .field("measure", item.measure)
            .key("from");
        writePoint(json, item.from);
        json.key("control1");
        writePoint(json, item.control1);
        json.key("control2");
        writePoint(json, item.control2);
        json.key("to");
        writePoint(json, item.to);
        json.field("thickness", item.thickness)
            .field("endThickness", item.endThickness)
            .endObject();
    }
    json.endArray().key("polygons").beginArray();
    for (const auto& item : list.polygons) {
        json.beginObject()
            .field("role", roleName(item.role))
            .field("measure", item.measure)
            .key("points")
            .beginArray();
        for (const auto& p : item.points) {
            writePoint(json, p);
        }
        json.endArray().endObject();
    }
    json.endArray();
}

// How the SVG finds the font file: relative to the SVG when possible, so the
// pair can be moved together.
std::string fontUrl(const std::filesystem::path& font, const std::filesystem::path& svg) {
    std::error_code error;
    const std::filesystem::path base = std::filesystem::absolute(svg, error).parent_path();
    const std::filesystem::path relative =
        error ? std::filesystem::path{} : std::filesystem::relative(font, base, error);
    if (error || relative.empty()) {
        return "file:///" + files::genericUtf8(std::filesystem::absolute(font, error));
    }
    return files::genericUtf8(relative);
}

// "score.svg" for page 2 of several: "score-2.svg".
std::filesystem::path pagePath(const std::filesystem::path& svg, std::size_t page,
                               std::size_t pages) {
    if (pages <= 1 && page == 0) {
        return svg;
    }
    std::filesystem::path path = svg;
    std::filesystem::path name = svg.stem();
    name += files::pathFromUtf8("-" + std::to_string(page + 1));
    name += svg.extension();
    path.replace_filename(name);
    return path;
}

constexpr notation::TabRhythm tabRhythmNamed(std::string_view name) noexcept {
    return name == "show"   ? notation::TabRhythm::Show
           : name == "hide" ? notation::TabRhythm::Hide
                            : notation::TabRhythm::Auto;
}

constexpr std::string_view tabRhythmName(notation::TabRhythm mode) noexcept {
    switch (mode) {
    case notation::TabRhythm::Auto:
        return "auto";
    case notation::TabRhythm::Show:
        return "show";
    case notation::TabRhythm::Hide:
        return "hide";
    }
    return "auto";
}

// "vibrato=string|above, bend=height|level...".
std::string symbolChoicesHelp() {
    std::string text;
    for (const notation::SymbolChoice& choice : notation::kSymbolChoices) {
        text += std::format("{}{}=", text.empty() ? "" : ", ", choice.symbol);
        for (const std::string_view drawing : choice.drawings()) {
            text += std::format("{}{}", text.ends_with('=') ? "" : "|", drawing);
        }
    }
    return text;
}

// "a, b, c": the names of `items`.
template <class Items, class Name = std::identity>
std::string listed(const Items& items, Name name = {}) {
    std::string text;
    for (const auto& item : items) {
        text += std::format("{}{}", text.empty() ? "" : ", ", std::invoke(name, item));
    }
    return text;
}

// The staves to lay out, or a usage error.
std::expected<std::vector<notation::StaffSelection>, std::string>
selectStaves(const core::Song& song, const RenderOptions& options) {
    const bool standard = options.view != "tab";
    const bool tablature = options.view != "standard";
    std::vector<notation::StaffSelection> selection;
    if (options.tracks.empty() && !options.trackViews.empty()) {
        return std::unexpected(std::string("--track-view needs --tracks"));
    }
    if (options.tracks.empty() && !options.trackTabRhythms.empty()) {
        return std::unexpected(std::string("--track-tab-rhythm needs --tracks"));
    }
    const notation::TabRhythm defaultTabRhythm = tabRhythmNamed(options.tabRhythm);
    if (options.tracks.empty()) {
        if (options.track >= song.trackCount()) {
            return std::unexpected(
                std::format("no track {}: the song has {}", options.track, song.trackCount()));
        }
        const std::size_t staves = song.track(options.track).staffCount();
        if (options.staff >= staves) {
            return std::unexpected(
                std::format("no staff {}: track {} has {}", options.staff, options.track, staves));
        }
        if (tablature && !song.track(options.track).staff(options.staff).isFretted()) {
            return std::unexpected(std::format("staff {} of track {} has no tuning: no tablature",
                                               options.staff, options.track));
        }
        if (standard) {
            selection.push_back({.track = options.track,
                                 .staff = options.staff,
                                 .view = notation::StaffView::Standard});
        }
        if (tablature) {
            selection.push_back({.track = options.track,
                                 .staff = options.staff,
                                 .view = notation::StaffView::Tablature,
                                 .tabRhythm = defaultTabRhythm});
        }
        return selection;
    }
    // Whole tracks: tablature where the staff has a tuning, notation otherwise.
    std::vector<std::size_t> tracks;
    for (const std::string& text : options.tracks) {
        if (text == "all") {
            for (std::size_t t = 0; t < song.trackCount(); ++t) {
                tracks.push_back(t);
            }
            continue;
        }
        std::size_t index = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), index);
        if (error != std::errc{} || end != text.data() + text.size()) {
            return std::unexpected(std::format("--tracks: not a track index: {}", text));
        }
        if (index >= song.trackCount()) {
            return std::unexpected(
                std::format("no track {}: the song has {}", index, song.trackCount()));
        }
        tracks.push_back(index);
    }
    const auto viewNamed = [](std::string_view name) {
        return name == "standard" ? notation::TrackView::Standard
               : name == "tab"    ? notation::TrackView::Tablature
                                  : notation::TrackView::Both;
    };
    std::vector<notation::TrackView> views(tracks.size(), viewNamed(options.view));
    for (const std::string& text : options.trackViews) {
        const std::size_t equals = text.find('=');
        const std::string_view name = equals == std::string::npos
                                          ? std::string_view{}
                                          : std::string_view(text).substr(equals + 1);
        std::size_t index = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + equals, index);
        if (equals == std::string::npos || error != std::errc{} || end != text.data() + equals ||
            (name != "standard" && name != "tab" && name != "both")) {
            return std::unexpected(std::format(
                "--track-view: not TRACK=VIEW with a view of standard, tab or both: {}", text));
        }
        const auto at = std::ranges::find(tracks, index);
        if (at == tracks.end()) {
            return std::unexpected(
                std::format("--track-view: track {} is not one of --tracks", index));
        }
        views[static_cast<std::size_t>(at - tracks.begin())] = viewNamed(name);
    }
    std::vector<notation::TabRhythm> tabRhythms(tracks.size(), defaultTabRhythm);
    for (const std::string& text : options.trackTabRhythms) {
        const std::size_t equals = text.find('=');
        const std::string_view name = equals == std::string::npos
                                          ? std::string_view{}
                                          : std::string_view(text).substr(equals + 1);
        std::size_t index = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + equals, index);
        if (equals == std::string::npos || error != std::errc{} || end != text.data() + equals ||
            (name != "auto" && name != "show" && name != "hide")) {
            return std::unexpected(std::format(
                "--track-tab-rhythm: not TRACK=MODE with a mode of auto, show or hide: {}", text));
        }
        const auto at = std::ranges::find(tracks, index);
        if (at == tracks.end()) {
            return std::unexpected(
                std::format("--track-tab-rhythm: track {} is not one of --tracks", index));
        }
        tabRhythms[static_cast<std::size_t>(at - tracks.begin())] = tabRhythmNamed(name);
    }
    return notation::selectTracks(song, tracks, views, tabRhythms);
}

// The song's layout settings, with what the options give instead (ADR-0153).
core::LayoutSettings layoutSettings(const RenderOptions& options, const core::Song& song) {
    core::LayoutSettings settings = song.layoutSettings();
    if (options.paper) {
        const notation::Paper paper =
            *options.paper == "letter" ? notation::kLetter : notation::kA4;
        settings.paperWidth = paper.width;
        settings.paperHeight = paper.height;
    }
    settings.staffSpace = options.staffSpace.value_or(settings.staffSpace);
    settings.margin = options.margin.value_or(settings.margin);
    return settings;
}

// The view the options ask for (ADR-0243): pages, strips or one scroll, the
// staff space fitted with --fit-staves.
notation::ViewOptions viewOptions(const RenderOptions& options) {
    notation::ViewOptions view{.fit = options.fitStaves,
                               .firstMeasure = options.first,
                               .measureCount = options.count,
                               .measuresPerSystem = options.measuresPerSystem,
                               .credits = !options.noCredits};
    if (options.layout == "scroll" || options.layout == "strips") {
        view.flow = options.layout == "strips" ? notation::Flow::Strips : notation::Flow::Scroll;
        view.width = options.width;
        view.stripHeight = options.stripHeight;
    }
    return view;
}

int runRender(bool json, RenderOptions options) {
    const auto style = notation::ScoreStyle::named(options.scoreStyle, options.staffStroke);
    if (!style) {
        return usageError("unknown score style or staff stroke");
    }
    if (*style != notation::ScoreStyle{} && (options.pdf.empty() || !options.metadata.empty())) {
        return usageError("score styles need --pdf and the default metadata");
    }
    const auto song = openSong(options.file);
    if (!song) {
        return fail(song.error());
    }
    auto selection = selectStaves(*song, options);
    if (!selection) {
        return usageError(selection.error());
    }
    if (selection->empty()) {
        return usageError("no staves to render");
    }
    const auto drawings = notation::SymbolDrawings::parse(options.symbols);
    if (!drawings) {
        return usageError(std::format("--symbols: not SYMBOL=DRAWING,... as in {}: {}",
                                      symbolChoicesHelp(), options.symbols));
    }
    for (notation::StaffSelection& staff : *selection) {
        staff.drawings = *drawings;
        staff.drawings.playedStrokes = options.playedStrokes;
    }
    const auto colours = notation::SymbolColours::parse(options.symbolColours);
    if (!colours) {
        return usageError(
            std::format("--symbol-colours: not a palette ({}) or SYMBOL=COLOUR,..., a symbol of {} "
                        "and a colour of {} or #rrggbb: {}",
                        listed(notation::kSymbolPalettes, &notation::SymbolPalette::name),
                        listed(notation::kSymbolKindNames), listed(notation::kSymbolToneNames),
                        options.symbolColours));
    }
    // The measure layouts the pages read (ADR-0152), for the issues.
    const core::MeasureLayouts& stored = song->measureLayouts(notation::layoutScope(*selection));
    const std::span<const core::MeasureLayout> layouts =
        stored ? std::span(*stored) : std::span<const core::MeasureLayout>{};
    if (options.first >= song->measureCount()) {
        return usageError(
            std::format("no measure {}: the song has {}", options.first, song->measureCount()));
    }
    const bool paged = options.layout != "line";
    const core::LayoutSettings settings = layoutSettings(options, *song);
    const notation::Paper paper{.width = settings.paperWidth, .height = settings.paperHeight};
    double staffSpace = settings.staffSpace; // mm, smaller where it is fitted
    const double margin = settings.margin;
    if (options.fitStaves && !paged) {
        staffSpace = notation::fittedStaffSpace(*song, *selection, paper, staffSpace, margin);
    }
    const std::filesystem::path metadata =
        options.metadata.empty() ? defaultFontMetadata() : std::filesystem::path(options.metadata);
    const auto font = notation::EngravingFont::fromMetadataFile(metadata);
    if (!font) {
        return fail(font.error().message);
    }
    std::vector<notation::DisplayList> pages;
    std::optional<notation::PageLayoutOptions> laidOut;
    if (paged) {
        const notation::ViewOptions view = viewOptions(options);
        const notation::PageLayoutOptions page = notation::pageOptions(settings);
        if ((view.width > 0.0 ? view.width : page.width) <= 2 * page.margin) {
            return usageError("the margins leave no room on the page");
        }
        // Laid out as the app lays out its view, at the staff space that fits
        // the staves and the widest measure with --fit-staves (ADR-0171,
        // ADR-0176).
        notation::FittedPages fitted =
            notation::layoutView(*song, *selection, *font, settings, view);
        staffSpace = fitted.staffSpace;
        laidOut = fitted.options;
        pages = std::move(fitted.pages);
    } else {
        pages.push_back(
            notation::layoutSystem(*song, *selection, *font,
                                   {.firstMeasure = options.first, .measureCount = options.count}));
    }
    // Pages and strips are written one file each.
    const bool split = options.layout == "page" || options.layout == "strips";
    // Every file asked for may be written before any of them is.
    std::vector<std::filesystem::path> svgFiles;
    for (std::size_t p = 0; !options.svg.empty() && p < pages.size(); ++p) {
        svgFiles.push_back(split ? pagePath(options.svg, p, pages.size())
                                 : std::filesystem::path(options.svg));
    }
    std::vector<std::filesystem::path> targets = svgFiles;
    if (!options.pdf.empty()) {
        targets.emplace_back(options.pdf);
    }
    for (const std::filesystem::path& target : targets) {
        if (const auto refused = refusedOutput(target, options.force, options.file)) {
            return fail(*refused);
        }
    }
    std::vector<std::string> written;
    if (!options.svg.empty()) {
        std::filesystem::path otf = metadata;
        otf.replace_extension(".otf");
        for (std::size_t p = 0; p < pages.size(); ++p) {
            const std::filesystem::path& out = svgFiles[p];
            notation::SvgOptions svg;
            svg.colours = *colours;
            svg.fontFamily = font->name();
            svg.fontUrl = fontUrl(otf, out);
            if (paged) {
                svg.margin = 0.0; // the page has its own
            }
            try {
                io::writeFile(out, notation::toSvg(pages[p], svg));
            } catch (const std::exception& error) {
                return fail(error.what());
            }
            written.push_back(files::genericUtf8(out));
        }
    }
    std::size_t pdfBytes = 0;
    if (!options.pdf.empty()) {
        // One document of every page, glyphs drawn from the font's outlines.
        std::filesystem::path otf = metadata;
        otf.replace_extension(".otf");
        const auto outlines = notation::FontOutlines::fromFile(otf);
        if (!outlines) {
            return fail(outlines.error());
        }
        std::optional<notation::FontOutlines> alternative;
        std::optional<notation::ChordFont> chords;
        if (style->face != notation::ScoreFace::Bravura) {
            const auto base = metadata.parent_path();
            const auto metrics =
                notation::EngravingFont::fromMetadataFile(base / (options.scoreStyle + ".json"));
            if (!metrics) {
                return fail(metrics.error().message);
            }
            auto face = notation::FontOutlines::fromFile(base / (options.scoreStyle + ".otf"));
            if (!face) {
                return fail(face.error());
            }
            face->fitTo(*metrics, *font);
            alternative = std::move(*face);
            if (!style->spec().chords.empty()) {
                auto letters = notation::ChordFont::fromFile(
                    base / (std::string(style->spec().chords) + ".otf"));
                if (!letters) {
                    return fail(letters.error());
                }
                chords = std::move(*letters);
            }
        }
        const notation::PdfOptions pdf{.staffSpace = staffSpace * 72.0 / 25.4,
                                       .margin = paged ? 0.0 : 2.0, // pages have their own
                                       .title = song->info().title,
                                       .compress = io::zlibCompress,
                                       .style = *style,
                                       .colours = *colours,
                                       .alternative = alternative ? &*alternative : nullptr,
                                       .chords = chords ? &*chords : nullptr};
        const std::string document = notation::toPdf(pages, *outlines, pdf);
        const std::filesystem::path out(options.pdf);
        try {
            io::writeFile(out, document);
        } catch (const std::exception& error) {
            return fail(error.what());
        }
        pdfBytes = document.size();
    }
    std::size_t shown = 0;
    std::size_t systems = 0;
    for (const notation::DisplayList& page : pages) {
        shown += page.measures.size();
        systems += page.systems.size();
    }
    if (json) {
        JsonWriter out;
        out.beginObject().field("file", options.file);
        if (options.tracks.empty()) {
            out.field("track", options.track).field("staff", options.staff);
        } else {
            out.key("tracks").beginArray();
            std::size_t previous = notation::kAllMeasures;
            for (const notation::StaffSelection& each : *selection) {
                if (each.track != previous) {
                    out.value(each.track);
                    previous = each.track;
                }
            }
            out.endArray();
        }
        out.field("first", options.first).field("count", shown).key("svg");
        if (written.empty()) {
            out.null();
        } else if (split) {
            out.beginArray();
            for (const std::string& file : written) {
                out.value(file);
            }
            out.endArray();
        } else {
            out.string(options.svg);
        }
        out.key("pdf");
        if (options.pdf.empty()) {
            out.null();
        } else {
            out.beginObject()
                .field("file", options.pdf)
                .field("pages", pages.size())
                .field("bytes", pdfBytes);
            if (*style != notation::ScoreStyle{}) {
                out.field("scoreStyle", options.scoreStyle)
                    .field("staffStroke", options.staffStroke);
            }
            out.endObject();
        }
        out.field("view", options.view).field("layout", options.layout);
        if (options.fitStaves) {
            out.field("staffSpace", staffSpace);
        }
        if (!options.symbols.empty()) {
            out.key("symbols").beginObject();
            for (const notation::SymbolChoice& choice : notation::kSymbolChoices) {
                out.field(choice.symbol, drawings->chosen(choice.symbol));
            }
            out.endObject();
        }
        if (!options.symbolColours.empty()) {
            out.key("symbolColours").beginObject();
            for (const notation::SymbolKind kind : notation::kSymbolKinds) {
                out.field(notation::symbolName(kind), (*colours)[kind].toString());
            }
            out.endObject();
        }
        if (options.tabRhythm != "auto" || !options.trackTabRhythms.empty()) {
            out.field("tabRhythm", options.tabRhythm);
            out.key("tabRhythms").beginArray();
            for (const notation::StaffSelection& each : *selection) {
                if (each.view == notation::StaffView::Tablature) {
                    out.beginObject()
                        .field("track", each.track)
                        .field("staff", each.staff)
                        .field("choice", tabRhythmName(each.tabRhythm))
                        .field("shown", notation::showsTabRhythm(each, *selection))
                        .endObject();
                }
            }
            out.endArray();
        }
        if (options.cursorAt >= 0.0) {
            out.key("cursor").raw(cursorReport(*song, pages, options.cursorAt).json);
        }
        if (!options.timeAt.empty()) {
            out.key("timeAt").raw(timeReport(*song, pages, options.timeAt).json);
        }
        if (!options.symbolAt.empty()) {
            out.key("symbolAt").raw(symbolReport(*song, pages, *font, options.symbolAt).json);
        }
        if (!options.noteAt.empty()) {
            out.key("noteAt").raw(noteReport(*song, pages, *font, options.noteAt).json);
        }
        if (options.issues) {
            out.key("issues").raw(issuesReport(pages, *font, laidOut, layouts).json);
        }
        if (options.marks) {
            out.key("marks").raw(marksReport(pages, *song, *selection).json);
        }
        if (options.gaps) {
            out.key("gaps").raw(gapsReport(pages, *song, *selection, *font).json);
        }
        if (paged) {
            out.key("pages").beginArray();
            for (const notation::DisplayList& page : pages) {
                out.beginObject();
                writeDisplayList(out, page);
                out.endObject();
            }
            out.endArray();
        } else {
            writeDisplayList(out, pages.front());
        }
        out.endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    const std::string what = options.tracks.empty()
                                 ? std::format("track {}, staff {}", options.track, options.staff)
                                 : std::format("{} staves", selection->size());
    if (paged) {
        const bool strips = options.layout == "strips";
        std::cout << std::format(
            "{}: {} ({}), measures {} to {} of {}: {} {} on {} {}\n", options.file, what,
            options.view, options.first, options.first + shown - 1, song->measureCount(), systems,
            systems == 1 ? "system" : "systems", pages.size(),
            pages.size() == 1 ? (strips ? "strip" : "page") : (strips ? "strips" : "pages"));
    } else {
        const notation::DisplayList& list = pages.front();
        std::cout << std::format("{}: {} ({}), measures {} to {} of {}: {} x {} staff spaces\n",
                                 options.file, what, options.view, options.first,
                                 options.first + shown - 1, song->measureCount(),
                                 jsonNumber(list.width), jsonNumber(list.bottom - list.top));
    }
    if (options.fitStaves) {
        std::cout << std::format("  staff space {} mm\n", jsonNumber(staffSpace));
    }
    std::array<std::size_t, kRoleCount> counts{};
    for (const notation::DisplayList& page : pages) {
        const auto pageCounts = countRoles(page);
        for (std::size_t r = 0; r < kRoleCount; ++r) {
            counts[r] += pageCounts[r];
        }
    }
    for (std::size_t r = 0; r < kRoleCount; ++r) {
        if (counts[r] > 0) {
            std::cout << std::format("  {} {}\n", roleName(static_cast<Role>(r)), counts[r]);
        }
    }
    for (const std::string& file : written) {
        std::cout << std::format("saved {}\n", file);
    }
    if (!options.pdf.empty()) {
        std::cout << std::format("saved {} ({} {}, {} bytes)\n", options.pdf, pages.size(),
                                 pages.size() == 1 ? "page" : "pages", pdfBytes);
    }
    if (options.cursorAt >= 0.0) {
        std::cout << cursorReport(*song, pages, options.cursorAt).text;
    }
    if (!options.timeAt.empty()) {
        std::cout << timeReport(*song, pages, options.timeAt).text;
    }
    if (!options.symbolAt.empty()) {
        std::cout << symbolReport(*song, pages, *font, options.symbolAt).text;
    }
    if (!options.noteAt.empty()) {
        std::cout << noteReport(*song, pages, *font, options.noteAt).text;
    }
    if (options.issues) {
        std::cout << issuesReport(pages, *font, laidOut, layouts).text;
    }
    if (options.marks) {
        std::cout << marksReport(pages, *song, *selection).text;
    }
    if (options.gaps) {
        std::cout << gapsReport(pages, *song, *selection, *font).text;
    }
    return kExitOk;
}

} // namespace

void addRenderCommands(CLI::App& app, Context& context) {
    auto options = std::make_shared<RenderOptions>();
    auto* render = app.add_subcommand(
        "render", "Lay out staves in standard notation, tablature or both, on one line or on "
                  "pages: print the display list or write SVG or PDF");
    declareWhenCalled(*render, [render, options] {
        addSongFile(*render, options->file);
        auto* track = render->add_option("--track", options->track, "Track index (0 = first)")
                          ->capture_default_str();
        auto* staff = render->add_option("--staff", options->staff, "Staff index in the track")
                          ->capture_default_str();
        render
            ->add_option("--tracks", options->tracks,
                         "Whole tracks instead of one staff: indices (0,2) or all")
            ->delimiter(',')
            ->excludes(track)
            ->excludes(staff);
        render->add_option("--first", options->first, "First measure index")->capture_default_str();
        render->add_option("--count", options->count, "Measures (default: to the end)")
            ->check(CLI::PositiveNumber);
        render
            ->add_option("--view", options->view,
                         "standard, tab (fretted staves only) or both, notation above tab")
            ->check(CLI::IsMember({"standard", "tab", "both"}))
            ->capture_default_str();
        render
            ->add_option("--track-view", options->trackViews,
                         "TRACK=VIEW: a track shown another way than --view")
            ->delimiter(',');
        render->add_option("--tab-rhythm", options->tabRhythm, "Tablature rhythm")
            ->check(CLI::IsMember({"auto", "show", "hide"}))
            ->capture_default_str();
        render
            ->add_option("--track-tab-rhythm", options->trackTabRhythms,
                         "TRACK=MODE: tab rhythm for a track of --tracks")
            ->delimiter(',');
        render->add_option("--symbols", options->symbols,
                           "SYMBOL=DRAWING,... for the symbols with several, as vibrato=above");
        render->add_flag("--played-strokes", options->playedStrokes,
                         "The playing style's strokes too, faint");
        render->add_option("--symbol-colours", options->symbolColours,
                           "Palette, or SYMBOL=COLOUR,..., of SVG and PDF, as vibrato=blue");
        render
            ->add_option("--layout", options->layout,
                         "line (one line, natural spacing), page (systems on pages), scroll "
                         "(systems on one endless page) or strips (that page cut between systems)")
            ->check(CLI::IsMember({"line", "page", "scroll", "strips"}))
            ->capture_default_str();
        render
            ->add_option("--paper", options->paper,
                         "Page size (default: the song's, A4 unless set)")
            ->check(CLI::IsMember({"a4", "letter"}));
        render
            ->add_option("--staff-space", options->staffSpace,
                         "Staff space in mm (default: the song's, 1.75 unless set)")
            ->check(CLI::Range(0.5, 10.0));
        render->add_flag("--fit-staves", options->fitStaves,
                         "Shrink staves to fit two systems a page and a measure a line");
        render
            ->add_option("--margin", options->margin,
                         "Page margins in mm (default: the song's, 15 unless set)")
            ->check(CLI::Range(0.0, 100.0));
        render
            ->add_option("--width", options->width,
                         "Width of scroll and strips in staff spaces (default: the paper's)")
            ->check(CLI::PositiveNumber);
        render
            ->add_option("--strip-height", options->stripHeight,
                         "Height of a strip in staff spaces (default: the paper's)")
            ->check(CLI::PositiveNumber);
        render->add_option("--measures-per-system", options->measuresPerSystem,
                           "Measures in every system (default: as many as space evenly)");
        render
            ->add_option("--cursor-at", options->cursorAt,
                         "Report where the playback cursor is this many seconds in")
            ->check(CLI::NonNegativeNumber);
        render
            ->add_option("--time-at", options->timeAt,
                         "Report when playback would start for a click at PAGE X Y (the page from "
                         "0, x and y in staff spaces)")
            ->expected(3);
        render
            ->add_option("--symbol-at", options->symbolAt,
                         "Report the symbol at PAGE X Y: a clef, key, time, tempo, section, chord, "
                         "beat's text or a guitar's, with its note")
            ->expected(3);
        render
            ->add_option("--note-at", options->noteAt,
                         "Report the note a click at PAGE X Y puts on a standard staff: its place, "
                         "measure, beat and notehead")
            ->expected(3);
        render->add_flag("--no-credits", options->noCredits,
                         "Leave out the title, credits and page numbers");
        render->add_flag("--issues", options->issues,
                         "Report overlaps and measures wider than the page");
        render->add_flag("--marks", options->marks,
                         "Report adjusted spacing, room, breaks and measures kept together");
        render->add_flag("--gaps", options->gaps,
                         "Report the gaps short voices leave after their last beat");
        render->add_option("--svg", options->svg,
                           "Write one SVG per page or strip (name-1.svg, ...)");
        render->add_option("--pdf", options->pdf, "Write all pages or the line to one PDF");
        render->add_flag("--force", options->force,
                         "Replace the --svg and --pdf files if they exist");
        render->add_option(
            "--score-style", options->scoreStyle,
            "PDF engraving: Bravura, Leland, FinaleMaestro, Petaluma, MuseJazz or FinaleBroadway");
        render->add_option("--staff-stroke", options->staffStroke,
                           "PDF staff lines: auto, straight, fine or heavy");
        render->add_option("--metadata", options->metadata,
                           "SMuFL metadata (default: fonts/Bravura.json)");
    });
    render->callback([&context, options] { context.exitCode = runRender(context.json, *options); });
}

} // namespace ghostnote::cli
