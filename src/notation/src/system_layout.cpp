// SPDX-License-Identifier: AGPL-3.0-or-later
// A system: staves laid out together, their columns spaced as one (ADR-0012),
// at their natural spacing or stretched to a width (ADR-0014).
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "layout_common.hpp"
#include "technique_rows.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::notation {

namespace detail {

namespace {

using core::Fraction;

constexpr double kMeasureNumberSize = 1.5; // font size of a system's first measure number
constexpr double kMeasureNumberY = -2.0;   // its baseline, above the clef
constexpr double kMeasureNumberGap = 0.3;  // between it and a mark it goes over or beside
constexpr double kTrackNameSize = 1.9;     // font size of the track names of the first system
constexpr double kTrackNameGap = 1.0;      // between a track name and its staves
constexpr double kVoltaLowest = -3.0;      // the bracket of an alternate ending at least this high
constexpr double kVoltaHook = 2.0;         // the length of its hooks
constexpr double kVoltaInset = 0.2;        // between its hooks and the barlines
constexpr double kVoltaLabelInset = 0.4;   // between its start hook and its numbers
constexpr double kVoltaSize = 1.7;         // font size of its numbers and of repeat counts
constexpr double kVoltaCountGap = 0.5;     // at least between its numbers and a repeat count
constexpr double kVoltaLeastScale = 0.6;   // of its numbers in a bracket too short for them
constexpr double kVoltaTextGap = 0.3;      // between the bracket and its numbers
constexpr double kVoltaInkGap = 0.5;       // at least between its numbers and the staff's ink
constexpr double kTempoLowest = -1.5;      // the baseline of a tempo mark at least this high
constexpr double kTempoInkGap = 0.6;       // at least between a tempo mark and the ink below
constexpr double kTempoSize = 2.0;         // font size of its text
constexpr double kTempoNoteScale = 0.9;    // of its note, from the staff's size
constexpr double kTempoNoteLift = 0.5;     // the note's head above the text's baseline
constexpr double kTempoDotGap = 0.2;       // between the note and its dot
constexpr double kTempoTextGap = 0.4;      // between the note (or dot) and "= 120"
constexpr double kRampWordGap = 0.8;       // between "= 120" and "accel."
constexpr double kFeelGap = 1.0;           // between a tempo mark and a triplet feel mark
constexpr double kFeelEqualsGap = 0.4;     // on each side of the triplet feel mark's "="
constexpr double kFeelNoteGap = 0.2;       // between its unbeamed notes
constexpr double kTempoMarkGap = 0.5;      // at least between two marks on one line
constexpr double kTempoRowGap = 0.4;       // between a line of marks and the one above
constexpr double kRampGap = 0.5;           // around the dashed line of a gradual change
constexpr double kRampMinLine = 1.0;       // shorter dashed lines are left out
constexpr double kRampLift = 0.5;          // the dashed line above the baseline
constexpr double kRampThickness = 0.1;
constexpr double kRampDash = 0.6;           // length of a dash and of a gap
constexpr double kNavigationLowest = -1.5;  // the line of signs and jumps at least this high
constexpr double kNavigationInkGap = 0.6;   // at least between them and the ink below
constexpr double kNavigationSize = 1.9;     // font size of a jump's text
constexpr double kNavigationScale = 0.85;   // of a segno or coda, from the staff's size
constexpr double kNavigationInset = 0.4;    // between the barline and the first sign
constexpr double kNavigationGap = 0.25;     // between two signs
constexpr double kNavigationTextGap = 1.0;  // between two texts closing one measure
constexpr double kNavigationLineGap = 0.3;  // between a line of them and the one above
constexpr double kSectionLowest = -2.0;     // the bottom of a section's box at least this high
constexpr double kSectionInkGap = 0.6;      // at least between its box and the ink below
constexpr double kSectionSize = 2.0;        // font size of its name
constexpr double kSectionPad = 0.45;        // between the name and its box
constexpr double kSectionGap = 0.5;         // between two boxes on one line
constexpr double kSectionLineGap = 0.4;     // between a line of boxes and the one above
constexpr double kBraceRoom = 1.8;          // left of a system's staves for a grand staff's brace
constexpr double kBraceGap = 0.3;           // between the brace and the line starting the system
constexpr std::size_t kMeasuresPerJob = 32; // measured together on one thread
constexpr std::size_t kParallelMeasures = 64;

// The columns of every staff merged by start into `merged`: a column holds
// the ink of all.
void merge(const std::vector<std::vector<ColumnInk>>& staves, std::vector<ColumnInk>& all,
           std::vector<ColumnInk>& merged) {
    merged.clear();
    if (staves.size() == 1) {
        merged = staves.front();
        return;
    }
    all.clear();
    for (const std::vector<ColumnInk>& columns : staves) {
        all.insert(all.end(), columns.begin(), columns.end());
    }
    std::ranges::stable_sort(all, {}, &ColumnInk::start);
    for (const ColumnInk& column : all) {
        if (merged.empty() || merged.back().start != column.start) {
            merged.push_back(column);
            continue;
        }
        ColumnInk& into = merged.back();
        into.room = roomOf(into.room, column.room);
        into.left = std::min(into.left, column.left);
        into.right = std::max(into.right, column.right);
        into.longest = std::max(into.longest, column.longest);
        if (column.above) {
            into.aboveLeft =
                into.above ? std::min(into.aboveLeft, column.aboveLeft) : column.aboveLeft;
            into.aboveRight =
                into.above ? std::max(into.aboveRight, column.aboveRight) : column.aboveRight;
            into.above = true;
        }
        if (column.below) {
            into.belowLeft =
                into.below ? std::min(into.belowLeft, column.belowLeft) : column.belowLeft;
            into.belowRight =
                into.below ? std::max(into.belowRight, column.belowRight) : column.belowRight;
            into.below = true;
        }
        if (column.pedal) {
            into.pedalLeft =
                into.pedal ? std::min(into.pedalLeft, column.pedalLeft) : column.pedalLeft;
            into.pedalRight =
                into.pedal ? std::max(into.pedalRight, column.pedalRight) : column.pedalRight;
            into.pedal = true;
        }
    }
}

// Makes springs [from, to) together at least `need` long at any stretch: each
// takes its share by its ideal space.
void stretchTo(std::vector<Spring>& springs, std::size_t from, std::size_t to, double need) {
    double ideal = 0.0;
    for (std::size_t k = from; k < to; ++k) {
        ideal += springs[k].ideal;
    }
    if (need <= 0.0 || ideal <= 0.0) {
        return;
    }
    for (std::size_t k = from; k < to; ++k) {
        springs[k].ink = std::max(springs[k].ink, need * springs[k].ideal / ideal);
    }
}

// Chord symbols keep apart from each other and from the barlines, not from the
// notes under them (ADR-0080).
void spaceChords(const std::vector<ColumnInk>& columns, MeasureWidth& width) {
    std::optional<std::size_t> previous;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (!columns[i].above) {
            continue;
        }
        if (previous) {
            stretchTo(width.springs, *previous, i,
                      columns[*previous].aboveRight + kChordGap - columns[i].aboveLeft);
        } else {
            width.lead = std::max(width.lead, -columns[i].aboveLeft - kChordBarlineReach);
        }
        previous = i;
    }
    if (previous) {
        stretchTo(width.springs, *previous, width.springs.size(),
                  columns[*previous].aboveRight + kChordEndGap);
    }
}

// Syllables keep apart from each other and from the barlines, not from the
// notes over them (ADR-0084).
void spaceLyrics(const std::vector<ColumnInk>& columns, MeasureWidth& width) {
    std::optional<std::size_t> previous;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (!columns[i].below) {
            continue;
        }
        if (previous) {
            stretchTo(width.springs, *previous, i,
                      columns[*previous].belowRight + kLyricGap - columns[i].belowLeft);
        } else {
            width.lead = std::max(width.lead, -columns[i].belowLeft - kLyricBarlineReach);
        }
        previous = i;
    }
    if (previous) {
        stretchTo(width.springs, *previous, width.springs.size(),
                  columns[*previous].belowRight + kLyricEndGap);
    }
}

// The marks of the sustain pedal keep a little line between them and before
// the barline, not apart from the notes over them (ADR-0092).
void spacePedals(const std::vector<ColumnInk>& columns, MeasureWidth& width) {
    std::optional<std::size_t> previous;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (!columns[i].pedal) {
            continue;
        }
        if (previous) {
            stretchTo(width.springs, *previous, i,
                      columns[*previous].pedalRight + kPedalRoom - columns[i].pedalLeft);
        }
        previous = i;
    }
    if (previous && columns[*previous].pedalRight > 0.0) { // a line on to the barline
        stretchTo(width.springs, *previous, width.springs.size(),
                  columns[*previous].pedalRight + kPedalRoom);
    }
}

// The room before each column (ADR-0152), in the spring before it or, for the
// first column, in the lead, which is all ink: only positive room adds to it.
void addRoom(const std::vector<ColumnInk>& columns, MeasureWidth& width) {
    constexpr double kQuarter = 0.25;
    if (columns.front().room > 0) {
        width.lead += kQuarter * columns.front().room;
    }
    for (std::size_t i = 1; i < columns.size(); ++i) {
        width.springs[i - 1].room = kQuarter * columns[i].room;
    }
}

// The density of measure `m`: the layout's, times the measure's own spacing in
// `layouts`, those of the staves' scope (ADR-0152).
double densityOf(const core::MeasureLayouts& layouts, std::size_t m, double density) {
    return layouts ? density * (*layouts)[m].spacing / core::MeasureLayout::kDefaultSpacing
                   : density;
}

// The springs of a measure `length` long with these columns: each column gets
// its ideal space, times `density` (ADR-0153), unless the ink of its neighbour
// needs more, and the room before it (ADR-0152).
void springsOf(const std::vector<ColumnInk>& columns, const Fraction& length, double emptyWidth,
               double density, MeasureWidth& width) {
    width.springs.clear();
    if (columns.empty()) {
        width.lead = 0.0;
        width.tail = kEndGap;
        width.springs.push_back(Spring{.ideal = idealSpace(length) * density, .ink = emptyWidth});
        return;
    }
    width.springs.reserve(columns.size());
    width.lead = std::max(0.0, -columns.front().left);
    width.tail = 0.0;
    for (std::size_t i = 0; i + 1 < columns.size(); ++i) {
        const ColumnInk& column = columns[i];
        const ColumnInk& next = columns[i + 1];
        width.springs.push_back(Spring{.ideal = idealSpace(next.start - column.start) * density,
                                       .ink = column.right + kMinNoteGap - next.left});
    }
    const ColumnInk& last = columns.back();
    width.springs.push_back(
        Spring{.ideal = idealSpace(std::max(last.longest, length - last.start)) * density,
               .ink = last.right + kEndGap});
    spaceChords(columns, width);
    spaceLyrics(columns, width);
    spacePedals(columns, width);
    addRoom(columns, width);
}

// Positions of the columns of a measure starting at `start` at `stretch`;
// returns where the closing barline goes.
double space(const std::vector<ColumnInk>& columns, const MeasureWidth& width, double start,
             double gap, double stretch, std::vector<ColumnPosition>& positions) {
    positions.clear();
    double x = start + gap + width.lead;
    for (std::size_t i = 0; i < width.springs.size(); ++i) {
        if (i < columns.size()) {
            positions.push_back(ColumnPosition{.start = columns[i].start, .x = x});
        }
        x += springLength(width.springs[i], stretch);
    }
    return x + width.tail;
}

// The name of each track right-aligned before its staves (the staff boxes of
// `system`, `indent` from its left), centred on them.
void nameTracks(DisplayList& system, const core::Song& song, std::span<const StaffSelection> staves,
                double indent) {
    for (std::size_t s = 0; s < staves.size();) {
        std::size_t end = s + 1;
        while (end < staves.size() && staves[end].track == staves[s].track) {
            ++end;
        }
        const std::string& name = song.track(staves[s].track).name();
        if (!name.empty()) {
            const StaffBox& top = system.staves[s];
            const StaffBox& bottom = system.staves[end - 1];
            TextItem text;
            text.text = name;
            text.origin = {indent - kTrackNameGap,
                           (top.y + bottom.y + bottom.height) / 2 + capHeight(kTrackNameSize) / 2};
            text.size = kTrackNameSize;
            text.align = TextAlign::Right;
            text.role = Role::TrackName;
            text.measure = static_cast<std::uint32_t>(
                system.measures.empty() ? 0 : system.measures.front().index);
            system.texts.push_back(std::move(text));
        }
        s = end;
    }
}

// The grand staves among `staves`: runs [first, last) of two or more staves of
// one track, one after the other, in standard notation.
std::vector<std::pair<std::size_t, std::size_t>>
grandStaves(std::span<const StaffSelection> staves) {
    std::vector<std::pair<std::size_t, std::size_t>> groups;
    for (std::size_t s = 0; s < staves.size();) {
        std::size_t end = s + 1;
        while (end < staves.size() && staves[s].view == StaffView::Standard &&
               staves[end].view == StaffView::Standard && staves[end].track == staves[s].track &&
               staves[end].staff != staves[end - 1].staff) {
            ++end;
        }
        if (end - s > 1) {
            groups.emplace_back(s, end);
        }
        s = end;
    }
    return groups;
}

// Joins each grand staff of `system` (its staff boxes are placed): every
// barline of a staff goes on down to the next staff, and a brace as high as
// them all stands left of the system's start.
void braceStaves(DisplayList& system, std::span<const StaffSelection> staves,
                 const EngravingFont& font) {
    const BoundingBox& box = font.metrics(Glyph::Brace).box;
    const double glyphHeight = box.northEast.y - box.southWest.y;
    for (const auto& [first, last] : grandStaves(staves)) {
        const std::size_t count = system.lines.size();
        for (std::size_t s = first; s + 1 < last; ++s) {
            const StaffBox& upper = system.staves[s];
            const double bottom = upper.y + upper.height;
            const double next = system.staves[s + 1].y;
            for (std::size_t i = 0; i < count; ++i) {
                const LineItem line = system.lines[i];
                if (line.role == Role::Barline && line.from.x == line.to.x &&
                    line.from.y == upper.y && line.to.y == bottom) {
                    system.lines.push_back(LineItem{.from = {line.from.x, bottom},
                                                    .to = {line.from.x, next},
                                                    .thickness = line.thickness,
                                                    .role = Role::Barline,
                                                    .measure = line.measure});
                }
            }
        }
        const double top = system.staves[first].y;
        const double bottom = system.staves[last - 1].y + system.staves[last - 1].height;
        const double scale = glyphHeight > 0.0 ? (bottom - top) / glyphHeight : 1.0;
        system.glyphs.push_back(GlyphItem{
            .origin = {-kBraceGap - box.northEast.x * scale, bottom + box.southWest.y * scale},
            .scale = scale,
            .measure = static_cast<std::uint32_t>(
                system.measures.empty() ? 0 : system.measures.front().index),
            .glyph = Glyph::Brace,
            .role = Role::Brace});
    }
}

// How far a start repeat right after the barline before measure m reaches
// back: over that barline's last line, which it replaces.
double overlap(const core::Song& song, std::size_t m, const EngravingFont& font) {
    return song.measureHeader(m - 1).repeatEnd() ? font.defaults().thickBarlineThickness
                                                 : font.defaults().thinBarlineThickness;
}

// The numbers of an alternate ending: "1., 2.". With `runs`, three or more in
// a row are written as the first and the last with a dash between: "1.-5.".
std::string endingLabel(std::uint8_t endings, bool runs) {
    const auto has = [endings](int time) {
        return ((static_cast<unsigned>(endings) >> static_cast<unsigned>(time - 1)) & 1U) != 0;
    };
    std::string label;
    for (int time = 1; time <= core::MeasureHeader::kMaxEnding; ++time) {
        if (!has(time)) {
            continue;
        }
        if (!label.empty()) {
            label += ", ";
        }
        label += std::to_string(time) + ".";
        int last = time;
        while (runs && last < core::MeasureHeader::kMaxEnding && has(last + 1)) {
            ++last;
        }
        if (last >= time + 2) {
            label += "\xe2\x80\x93" + std::to_string(last) + "."; // an en dash
            time = last;
        }
    }
    return label;
}

// The brackets of alternate endings and the counts of repeats played more
// than twice above the first staff of `system`, whose measures are
// `measures`, closed by barlines ending at `barlineEnds`.
void markRepeats(DisplayList& system, const core::Song& song, std::span<const MeasureBox> measures,
                 std::span<const double> barlineEnds, const EngravingFont& font) {
    const auto endingsOf = [&song](std::size_t m) {
        return song.measureHeader(m).alternateEndings;
    };
    const bool marked = std::ranges::any_of(measures, [&song](const MeasureBox& box) {
        const core::MeasureHeader& header = song.measureHeader(box.index);
        return header.alternateEndings != 0 || header.repeatTimes > 2;
    });
    if (!marked) {
        return;
    }
    // Every bracket of the system at one height, above the first staff's ink.
    const double y =
        std::min(kVoltaLowest, system.top - kVoltaInkGap -
                                   (kTextAscent + kTextDescent) * kVoltaSize - kVoltaTextGap);
    const double baseline = y + kVoltaTextGap + kTextAscent * kVoltaSize;
    const double thickness = font.defaults().repeatEndingLineThickness;
    const auto line = [&](Point from, Point to, std::size_t m) {
        system.lines.push_back(LineItem{.from = from,
                                        .to = to,
                                        .thickness = thickness,
                                        .role = Role::Volta,
                                        .measure = static_cast<std::uint32_t>(m)});
    };
    const auto text = [&](std::string content, Point at, double size, TextAlign align, Role role,
                          std::size_t m) {
        TextItem item;
        item.text = std::move(content);
        item.origin = at;
        item.size = size;
        item.align = align;
        item.role = role;
        item.measure = static_cast<std::uint32_t>(m);
        system.texts.push_back(std::move(item));
    };
    double highest = y - thickness / 2;
    // Where the numbers of the bracket over each measure end.
    std::vector<double> numbered(measures.size(), std::numeric_limits<double>::lowest());
    // A run of measures with the same endings is one bracket. It has no start
    // hook or numbers when it goes on from the system before, no end hook
    // when it goes on into the next one or no end repeat closes it.
    for (std::size_t i = 0; i < measures.size();) {
        const std::size_t m = measures[i].index;
        const std::uint8_t endings = endingsOf(m);
        std::size_t end = i + 1;
        while (end < measures.size() && endingsOf(measures[end].index) == endings) {
            ++end;
        }
        if (endings != 0) {
            const MeasureBox& from = measures[i];
            const MeasureBox& to = measures[end - 1];
            const bool continued = i == 0 && m > 0 && endingsOf(m - 1) == endings;
            const bool goesOn = end == measures.size() && to.index + 1 < song.measureCount() &&
                                endingsOf(to.index + 1) == endings;
            // From the barline before it, over signature changes.
            const double left =
                continued ? from.x : (i > 0 ? barlineEnds[i - 1] : from.x) + kVoltaInset;
            const double right = to.x + to.width - (goesOn ? 0.0 : kVoltaInset);
            line({left, y}, {right, y}, m);
            if (!continued) {
                line({left, y}, {left, y + kVoltaHook}, m);
                const double starts = left + kVoltaLabelInset;
                const double room = right - kVoltaLabelInset - starts;
                // A list too long for the bracket at its least size says its
                // runs by their ends.
                std::string label = endingLabel(endings, false);
                if (textWidth(label, kVoltaSize) * kVoltaLeastScale > room) {
                    label = endingLabel(endings, true);
                }
                const double width = textWidth(label, kVoltaSize);
                const double scale = std::clamp(room / width, kVoltaLeastScale, 1.0);
                text(std::move(label), {starts, baseline}, kVoltaSize * scale, TextAlign::Left,
                     Role::Volta, m);
                std::fill(numbered.begin() + static_cast<std::ptrdiff_t>(i),
                          numbered.begin() + static_cast<std::ptrdiff_t>(end),
                          starts + width * scale);
            }
            if (!goesOn && song.measureHeader(to.index).repeatEnd()) {
                line({right, y}, {right, y + kVoltaHook}, to.index);
            }
        }
        i = end;
    }
    // "x3" over the end repeat, inside the end hook of an ending there, or over
    // its bracket when the numbers leave no room beside them.
    for (std::size_t i = 0; i < measures.size(); ++i) {
        const std::size_t m = measures[i].index;
        const core::MeasureHeader& header = song.measureHeader(m);
        if (header.repeatTimes <= 2) {
            continue;
        }
        const bool hooked = header.alternateEndings != 0 &&
                            (m + 1 == song.measureCount() || endingsOf(m + 1) != endingsOf(m));
        const double x = hooked ? measures[i].x + measures[i].width - kVoltaInset - kVoltaLabelInset
                                : barlineEnds[i];
        std::string count = "x" + std::to_string(header.repeatTimes);
        Point at{x, baseline};
        if (x - textWidth(count, kVoltaSize) < numbered[i] + kVoltaCountGap) {
            at.y = y - thickness / 2 - kVoltaTextGap - kTextDescent * kVoltaSize;
            highest = std::min(highest, at.y - kTextAscent * kVoltaSize);
        }
        text(std::move(count), at, kVoltaSize, TextAlign::Right, Role::Repeat, m);
    }
    system.top = std::min(system.top, highest);
}

// "D.S. al Coda": where a jump goes and what ends the music after it.
std::string jumpText(const core::MeasureHeader& header) {
    constexpr std::array<std::string_view, 4> kTo{"", "D.C.", "D.S.", "D.S.S."};
    constexpr std::array<std::string_view, 4> kThen{"", " al Fine", " al Coda", " al Double Coda"};
    return std::string(kTo.at(static_cast<std::size_t>(header.jump))) +
           std::string(kThen.at(static_cast<std::size_t>(header.jumpThen)));
}

// Signs and jumps above everything over the first staff of `system`, under its
// tempo marks (ADR-0049): segno and coda signs at the start of their measure
// (two of them for segno segno and double coda), and the texts that close a
// measure ("Fine", "To Coda", "D.S. al Coda") ending at its barline, the jump
// last. They share one line; a mark that would overlap one on the line goes
// on the first line above where it fits.
void markNavigation(DisplayList& system, const core::Song& song,
                    std::span<const MeasureBox> measures, std::span<const double> barlineEnds,
                    const EngravingFont& font) {
    struct Mark {
        double left = 0.0;
        double right = 0.0;
        double height = 0.0;
        std::size_t measure = 0;
        Glyph glyph{};    // a sign, or
        std::string text; // a text when not empty
    };
    std::vector<Mark> marks;
    for (std::size_t i = 0; i < measures.size(); ++i) {
        const std::size_t m = measures[i].index;
        const core::MeasureHeader& header = song.measureHeader(m);
        // The signs, from the barline before the measure.
        double x = (i > 0 ? barlineEnds[i - 1] : measures[i].x) + kNavigationInset;
        const auto sign = [&](Glyph glyph, int count) {
            const BoundingBox& box = font.metrics(glyph).box;
            for (int c = 0; c < count; ++c) {
                const double width = box.width() * kNavigationScale;
                marks.push_back(Mark{.left = x,
                                     .right = x + width,
                                     .height = box.height() * kNavigationScale,
                                     .measure = m,
                                     .glyph = glyph,
                                     .text = {}});
                x += width + kNavigationGap;
            }
        };
        if (header.segno || header.segnoSegno) {
            sign(Glyph::Segno, header.segnoSegno ? 2 : 1);
        }
        if (header.coda || header.doubleCoda) {
            sign(Glyph::Coda, header.doubleCoda ? 2 : 1);
        }
        // The texts, right to left from the barline after it.
        double right = barlineEnds[i];
        const auto text = [&](std::string content) {
            const double width = textWidth(content, kNavigationSize);
            marks.push_back(Mark{.left = right - width,
                                 .right = right,
                                 .height = (kTextAscent + kTextDescent) * kNavigationSize,
                                 .measure = m,
                                 .glyph = {},
                                 .text = std::move(content)});
            right -= width + kNavigationTextGap;
        };
        if (header.jump != core::JumpTo::None) {
            text(jumpText(header));
        }
        if (header.toDoubleCoda) {
            text("To Double Coda");
        }
        if (header.toCoda) {
            text("To Coda");
        }
        if (header.fine) {
            text("Fine");
        }
    }
    if (marks.empty()) {
        return;
    }

    // Lines from the bottom: the signs first, then the texts, each left to
    // right on the lowest line where it overlaps no mark already there.
    std::ranges::stable_sort(
        marks, {}, [](const Mark& mark) { return std::pair(!mark.text.empty(), mark.left); });
    struct Line {
        std::vector<std::pair<double, double>> taken{}; // left and right of its marks
        double height = 0.0;                            // of its tallest mark
    };
    std::vector<Line> lines;
    std::vector<std::size_t> lineOf(marks.size());
    for (std::size_t k = 0; k < marks.size(); ++k) {
        const Mark& mark = marks[k];
        const auto fits = [&mark](const Line& line) {
            return std::ranges::none_of(line.taken, [&mark](const auto& span) {
                // Two signs of one measure stand exactly that far apart.
                return mark.left < span.second + kNavigationGap - kEpsilon &&
                       span.first < mark.right + kNavigationGap - kEpsilon;
            });
        };
        const auto line =
            static_cast<std::size_t>(std::ranges::find_if(lines, fits) - lines.begin());
        if (line == lines.size()) {
            lines.emplace_back();
        }
        lines[line].taken.emplace_back(mark.left, mark.right);
        lines[line].height = std::max(lines[line].height, mark.height);
        lineOf[k] = line;
    }
    std::vector<double> baselines(lines.size());
    baselines[0] = std::min(kNavigationLowest,
                            system.top - kNavigationInkGap - kTextDescent * kNavigationSize);
    for (std::size_t line = 1; line < baselines.size(); ++line) {
        baselines[line] = baselines[line - 1] - lines[line - 1].height - kNavigationLineGap;
    }
    double highest = baselines.back() - lines.back().height;
    for (std::size_t k = 0; k < marks.size(); ++k) {
        Mark& mark = marks[k];
        const double baseline = baselines[lineOf[k]];
        highest = std::min(highest, baseline - mark.height);
        if (mark.text.empty()) {
            const BoundingBox& box = font.metrics(mark.glyph).box;
            system.glyphs.push_back(
                GlyphItem{.origin = {mark.left - box.southWest.x * kNavigationScale,
                                     baseline + box.southWest.y * kNavigationScale},
                          .scale = kNavigationScale,
                          .measure = static_cast<std::uint32_t>(mark.measure),
                          .glyph = mark.glyph,
                          .role = Role::Navigation});
        } else {
            TextItem item;
            item.text = std::move(mark.text);
            item.origin = {mark.right, baseline};
            item.size = kNavigationSize;
            item.align = TextAlign::Right;
            item.face = TextFace::Italic;
            item.role = Role::Navigation;
            item.measure = static_cast<std::uint32_t>(mark.measure);
            system.texts.push_back(std::move(item));
        }
    }
    system.top = std::min(system.top, highest);
}

// `name` cut to `room` with an ellipsis, whole characters of it, when wider.
std::string sectionName(const std::string& name, double room) {
    const auto wide = [room](std::string_view text) {
        return textWidth(text, kSectionSize, TextFace::Bold) > room;
    };
    if (!wide(name)) {
        return name;
    }
    constexpr std::string_view kEllipsis = "\xE2\x80\xA6";
    std::string cut = name;
    do {
        // The bytes of a character that follow its first are 10xxxxxx.
        while (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0U) == 0x80U) {
            cut.pop_back();
        }
        if (!cut.empty()) {
            cut.pop_back();
        }
    } while (!cut.empty() && wide(cut + std::string(kEllipsis)));
    return cut + std::string(kEllipsis);
}

// The sections of `system` (ADR-0062), above everything else over its first
// staff: each name in a box from the start of its measure, on the lowest line
// where the box clears the boxes already there. A name that would run past the
// end of the system, into the margin or off the page, ends with the system
// instead, as far back as its start allows (ADR-0176). One wider than the
// system, as a short last one, runs past its end as far as the page goes,
// `room` from the system's start (0 with no page), and is cut when wider still.
void markSections(DisplayList& system, const core::Song& song, std::span<const MeasureBox> measures,
                  std::span<const double> barlineEnds, const EngravingFont& font, double room) {
    const double page = std::max(system.width, room);
    const double height = (kTextAscent + kTextDescent) * kSectionSize + 2 * kSectionPad;
    const double thickness = font.defaults().thinBarlineThickness;
    const double lowest = std::min(kSectionLowest, system.top - kSectionInkGap - thickness / 2);
    std::vector<double> lineEnds; // the right of the last box on each line
    double highest = 0.0;
    for (std::size_t i = 0; i < measures.size(); ++i) {
        const std::size_t m = measures[i].index;
        if (song.measureHeader(m).section.empty()) {
            continue;
        }
        const std::string name = sectionName(song.measureHeader(m).section, page - 2 * kSectionPad);
        const double width = textWidth(name, kSectionSize, TextFace::Bold) + 2 * kSectionPad;
        const double end = width > system.width ? page : system.width;
        const double left =
            std::max(0.0, std::min((i > 0 ? barlineEnds[i - 1] : measures[i].x) + kNavigationInset,
                                   end - width));
        const double right = left + width;
        const auto line = static_cast<std::size_t>(
            std::ranges::find_if(lineEnds,
                                 [left](double lineEnd) { return lineEnd + kSectionGap <= left; }) -
            lineEnds.begin());
        if (line == lineEnds.size()) {
            lineEnds.push_back(right);
        } else {
            lineEnds[line] = right;
        }
        const double bottom = lowest - static_cast<double>(line) * (height + kSectionLineGap);
        const double top = bottom - height;
        highest = std::min(highest, top - thickness / 2);

        TextItem item;
        item.text = name;
        item.origin = {left + kSectionPad, bottom - kSectionPad - kTextDescent * kSectionSize};
        item.size = kSectionSize;
        item.align = TextAlign::Left;
        item.face = TextFace::Bold;
        item.role = Role::Section;
        item.measure = static_cast<std::uint32_t>(m);
        system.texts.push_back(std::move(item));
        const auto side = [&](Point from, Point to) {
            system.lines.push_back(LineItem{.from = from,
                                            .to = to,
                                            .thickness = thickness,
                                            .role = Role::Section,
                                            .measure = static_cast<std::uint32_t>(m)});
        };
        const double half = thickness / 2;
        side({left - half, top}, {right + half, top});
        side({left - half, bottom}, {right + half, bottom});
        side({left, top}, {left, bottom});
        side({right, top}, {right, bottom});
    }
    system.top = std::min(system.top, highest);
}

// The metronome note of a beat unit.
Glyph tempoNote(core::NoteValue value) {
    switch (value) {
    case core::NoteValue::DoubleWhole:
    case core::NoteValue::Whole:
        return Glyph::MetNoteWhole;
    case core::NoteValue::Half:
        return Glyph::MetNoteHalfUp;
    case core::NoteValue::Quarter:
        return Glyph::MetNoteQuarterUp;
    case core::NoteValue::Eighth:
        return Glyph::MetNote8thUp;
    case core::NoteValue::Sixteenth:
        return Glyph::MetNote16thUp;
    default:
        return Glyph::MetNote32ndUp;
    }
}

// "120", "92.5": beats per minute to a tenth.
std::string bpmText(double bpm) {
    const double tenths = std::round(bpm * 10.0);
    if (std::fmod(tenths, 10.0) == 0.0) {
        return std::format("{}", static_cast<long long>(tenths / 10.0));
    }
    return std::format("{:.1f}", tenths / 10.0);
}

// Draws "quarter = 120" from `x` on `baseline` for measure m, raising
// `highest` to its top; returns where its text ends.
double drawTempo(DisplayList& system, const EngravingFont& font, const core::Tempo& tempo,
                 std::size_t m, double x, double baseline, double& highest) {
    const Glyph note = tempoNote(tempo.beatUnit().value());
    const BoundingBox& box = font.metrics(note).box;
    const double y = baseline - kTempoNoteLift;
    const auto place = [&](Glyph which, double at) {
        system.glyphs.push_back(GlyphItem{.origin = {at, y},
                                          .scale = kTempoNoteScale,
                                          .measure = static_cast<std::uint32_t>(m),
                                          .glyph = which,
                                          .role = Role::Tempo});
    };
    place(note, x - box.southWest.x * kTempoNoteScale);
    highest = std::min(highest, y - box.northEast.y * kTempoNoteScale);
    double end = x + box.width() * kTempoNoteScale;
    for (int d = 0; d < tempo.beatUnit().dots(); ++d) {
        const BoundingBox& dot = font.metrics(Glyph::MetAugmentationDot).box;
        end += kTempoDotGap;
        place(Glyph::MetAugmentationDot, end - dot.southWest.x * kTempoNoteScale);
        end += dot.width() * kTempoNoteScale;
    }
    TextItem text;
    text.text = "= " + bpmText(tempo.bpm());
    text.origin = {end + kTempoTextGap, baseline};
    text.size = kTempoSize;
    text.align = TextAlign::Left;
    text.face = TextFace::Bold;
    text.role = Role::Tempo;
    text.measure = static_cast<std::uint32_t>(m);
    end = text.origin.x + textWidth(text);
    system.texts.push_back(std::move(text));
    return end;
}

// True for a triplet feel of pairs of sixteenths.
bool sixteenthPairs(core::TripletFeel feel) {
    return feel == core::TripletFeel::Sixteenth || feel == core::TripletFeel::DottedSixteenth ||
           feel == core::TripletFeel::ScottishSixteenth;
}

// Draws a triplet feel mark (ADR-0104) from `x` on `baseline` for measure m:
// a pair of the feel's note value as written, "=", and the pair as played,
// in SMuFL's text-based and metronome notes; a straight pair where the feel
// ends (`feel` None after `before`). Raises `highest` to its top and returns
// where it ends.
double drawTripletFeel(DisplayList& system, const EngravingFont& font, core::TripletFeel feel,
                       core::TripletFeel before, std::size_t m, double x, double baseline,
                       double& highest) {
    using core::TripletFeel;
    const bool sixteenths = sixteenthPairs(feel == TripletFeel::None ? before : feel);
    const double y = baseline - kTempoNoteLift;
    double at = x;
    const auto put = [&](Glyph glyph, double gap = 0.0) {
        const GlyphMetrics& metrics = font.metrics(glyph);
        at += gap;
        system.glyphs.push_back(GlyphItem{.origin = {at, y},
                                          .scale = kTempoNoteScale,
                                          .measure = static_cast<std::uint32_t>(m),
                                          .glyph = glyph,
                                          .role = Role::Tempo});
        highest = std::min(highest, y - metrics.box.northEast.y * kTempoNoteScale);
        at += metrics.advanceWidth * kTempoNoteScale;
    };
    const auto pair = [&] {
        put(Glyph::TextBlackNoteShortStem);
        put(sixteenths ? Glyph::TextCont16thBeamShortStem : Glyph::TextCont8thBeamShortStem);
        put(sixteenths ? Glyph::TextBlackNoteFrac16thShortStem
                       : Glyph::TextBlackNoteFrac8thShortStem);
    };
    pair();
    at += kFeelEqualsGap;
    system.texts.push_back(TextItem{.text = "=",
                                    .origin = {at, baseline},
                                    .size = kTempoSize,
                                    .align = TextAlign::Left,
                                    .face = TextFace::Bold,
                                    .role = Role::Tempo,
                                    .measure = static_cast<std::uint32_t>(m)});
    at += textWidth("=", kTempoSize, TextFace::Bold) + kFeelEqualsGap;
    // The notes of a pair played long and short: a triplet's, or a dotted
    // note's and the note a third its length.
    const Glyph tripletLong = sixteenths ? Glyph::MetNote8thUp : Glyph::MetNoteQuarterUp;
    const Glyph tripletShort = sixteenths ? Glyph::MetNote16thUp : Glyph::MetNote8thUp;
    const Glyph dotted = sixteenths ? Glyph::MetNote16thUp : Glyph::MetNote8thUp;
    const Glyph third = sixteenths ? Glyph::MetNote32ndUp : Glyph::MetNote16thUp;
    switch (feel) {
    case TripletFeel::None:
        pair();
        break;
    case TripletFeel::Eighth:
    case TripletFeel::Sixteenth:
        put(Glyph::TextTupletBracketStartShortStem);
        put(tripletLong);
        put(Glyph::TextTuplet3ShortStem);
        put(tripletShort);
        put(Glyph::TextTupletBracketEndShortStem);
        break;
    case TripletFeel::DottedEighth:
    case TripletFeel::DottedSixteenth:
        put(dotted);
        put(Glyph::MetAugmentationDot, kTempoDotGap);
        put(third, kFeelNoteGap);
        break;
    case TripletFeel::ScottishEighth:
    case TripletFeel::ScottishSixteenth:
        put(third);
        put(dotted, kFeelNoteGap);
        put(Glyph::MetAugmentationDot, kTempoDotGap);
        break;
    }
    return at;
}

// The tempo change after the `index`th one of measure m, and its measure.
struct NextChange {
    std::size_t measure = 0;
    const core::TempoChange* change = nullptr;
};

std::optional<NextChange> changeAfter(const core::Song& song, std::size_t m, std::size_t index) {
    for (std::size_t n = m; n < song.measureCount(); ++n) {
        const auto& changes = song.measureHeader(n).tempoChanges;
        const std::size_t first = n == m ? index + 1 : 0;
        if (first < changes.size()) {
            return NextChange{.measure = n, .change = &changes[first]};
        }
    }
    return std::nullopt;
}

// "accel." or "rit." for a gradual change from `from` to `to`; empty when the
// speed stays (ADR-0082).
std::string_view rampWord(const core::Tempo& from, const core::Tempo& to) {
    const double before = from.wholesPerSecond();
    const double after = to.wholesPerSecond();
    return after > before ? "accel." : after < before ? "rit." : "";
}

// Tempo marks ("quarter = 120") above everything over the first staff of
// `system`: the tempo the song starts with, and every change to another tempo
// over the column where it happens (ADR-0042). A gradual change adds "accel."
// or "rit." and a dashed line to the next change, or to the end of the system,
// where the next system goes on with the line (ADR-0082).
void markTempo(DisplayList& system, const core::Song& song, std::span<const MeasureBox> measures,
               const EngravingFont& font) {
    struct Mark {
        std::size_t measure = 0;
        double x = 0.0;
        std::optional<core::Tempo> tempo{};      // none: only a gradual change goes on
        std::string_view word{};                 // "accel.", "rit." or none
        double rampEnd = 0.0;                    // where its dashed line ends, if beyond x
        std::optional<core::TripletFeel> feel{}; // the triplet feel starting here (ADR-0104)
        core::TripletFeel feelBefore = core::TripletFeel::None;
    };
    std::vector<Mark> marks;
    if (measures.empty()) {
        return;
    }
    const auto boxX = [](const MeasureBox& box, const core::Fraction& offset,
                         const core::Fraction& length) {
        const double at = (offset / length).toDouble();
        const auto onset = std::ranges::find_if(
            box.onsets, [at](const MeasureOnset& o) { return std::abs(o.at - at) < kEpsilon; });
        return onset != box.onsets.end() ? onset->x : box.x + at * box.width;
    };
    const double systemEnd = measures.back().x + measures.back().width;
    // Where a gradual change's line ends: at the next change in this system,
    // or at its end.
    const auto rampEnd = [&](const NextChange& next) {
        const auto box = std::ranges::find(measures, next.measure, &MeasureBox::index);
        if (box == measures.end()) {
            return systemEnd;
        }
        return boxX(*box, next.change->offset,
                    song.measureHeader(next.measure).timeSignature.measureLength());
    };
    // A gradual change from before the system that goes on in it.
    for (std::size_t m = measures.front().index; m-- > 0;) {
        const auto& changes = song.measureHeader(m).tempoChanges;
        if (changes.empty()) {
            continue;
        }
        const core::TempoChange& last = changes.back();
        const auto next = changeAfter(song, m, changes.size() - 1);
        const bool goesOn = next && (next->measure > measures.front().index ||
                                     next->change->offset > core::Fraction());
        if (last.gradual && goesOn && !rampWord(last.tempo, next->change->tempo).empty()) {
            const MeasureBox& first = measures.front();
            marks.push_back(Mark{.measure = first.index,
                                 .x = boxX(first, {}, core::Fraction(1)),
                                 .rampEnd = rampEnd(*next)});
        }
        break;
    }
    // The tempo in force before each measure, carried along the system's
    // consecutive measures: looking it up from the start of the song for each
    // made long lines quadratic.
    core::Tempo current = song.startTempo();
    std::size_t next = 0; // the measure `current` is in force before
    for (const MeasureBox& box : measures) {
        const std::size_t m = box.index;
        const core::MeasureHeader& header = song.measureHeader(m);
        const core::Fraction length = header.timeSignature.measureLength();
        const auto xAt = [&box, &length](const core::Fraction& offset) {
            const double at = (offset / length).toDouble();
            const auto onset = std::ranges::find_if(
                box.onsets, [at](const MeasureOnset& o) { return std::abs(o.at - at) < kEpsilon; });
            return onset != box.onsets.end() ? onset->x : box.x + at * box.width;
        };
        if (m != next) {
            current =
                m == 0
                    ? song.startTempo()
                    : song.tempoAt(m - 1, song.measureHeader(m - 1).timeSignature.measureLength());
        }
        next = m + 1;
        const bool changedAtStart =
            !header.tempoChanges.empty() && header.tempoChanges.front().offset == core::Fraction();
        if (m == 0 && !changedAtStart) {
            marks.push_back(Mark{.measure = m, .x = xAt({}), .tempo = current});
        }
        for (std::size_t i = 0; i < header.tempoChanges.size(); ++i) {
            const core::TempoChange& change = header.tempoChanges[i];
            Mark mark{.measure = m, .x = xAt(change.offset)};
            if (change.tempo != current || (m == 0 && change.offset == core::Fraction())) {
                mark.tempo = change.tempo;
            }
            if (change.gradual) {
                if (const auto after = changeAfter(song, m, i)) {
                    mark.word = rampWord(change.tempo, after->change->tempo);
                    mark.rampEnd = mark.word.empty() ? 0.0 : rampEnd(*after);
                }
            }
            if (mark.tempo || !mark.word.empty()) {
                marks.push_back(mark);
            }
            current = change.tempo;
        }
        // A triplet feel mark where the feel changes, after a tempo mark at
        // the start of the measure (ADR-0104).
        const core::TripletFeel feelBefore =
            m == 0 ? core::TripletFeel::None : song.measureHeader(m - 1).tripletFeel;
        if (header.tripletFeel != feelBefore) {
            const double start = xAt({});
            auto at = std::ranges::find_if(marks, [&](const Mark& mark) {
                return mark.measure == m && std::abs(mark.x - start) < kEpsilon;
            });
            if (at == marks.end()) {
                marks.push_back(Mark{.measure = m, .x = start});
                at = marks.end() - 1;
            }
            at->feel = header.tripletFeel;
            at->feelBefore = feelBefore;
        }
    }
    if (marks.empty()) {
        return;
    }
    // One baseline for the system, above the ink of everything over the staff.
    const double baseline =
        std::min(kTempoLowest, system.top - kTempoInkGap - kTextDescent * kTempoSize);
    double highest = baseline - kTextAscent * kTempoSize;
    // What each mark drew and where it ends, to lift the ones that do not fit
    // beside the mark before them.
    struct Drawn {
        std::size_t glyphs = 0; // the first of its items in the system's lists
        std::size_t texts = 0;
        std::size_t lines = 0;
        double from = 0.0;
        double to = 0.0;
    };
    std::vector<Drawn> drawn;
    drawn.reserve(marks.size());
    for (const Mark& mark : marks) {
        drawn.push_back(Drawn{.glyphs = system.glyphs.size(),
                              .texts = system.texts.size(),
                              .lines = system.lines.size(),
                              .from = mark.x,
                              .to = mark.x});
        double after = mark.x; // where what follows the mark goes
        if (mark.tempo) {
            after = drawTempo(system, font, *mark.tempo, mark.measure, mark.x, baseline, highest);
        }
        if (mark.feel) {
            after = drawTripletFeel(system, font, *mark.feel, mark.feelBefore, mark.measure,
                                    mark.tempo ? after + kFeelGap : after, baseline, highest);
        }
        if (!mark.word.empty()) {
            if (mark.tempo || mark.feel) {
                after += kRampWordGap;
            }
            system.texts.push_back(TextItem{.text = std::string(mark.word),
                                            .origin = {after, baseline},
                                            .size = kTempoSize,
                                            .align = TextAlign::Left,
                                            .face = TextFace::Italic,
                                            .role = Role::Tempo,
                                            .measure = static_cast<std::uint32_t>(mark.measure)});
            after += textWidth(mark.word, kTempoSize);
        }
        // A line going on from an earlier system starts at the measure.
        const double from =
            mark.tempo || mark.feel || !mark.word.empty() ? after + kRampGap : after;
        const double to = mark.rampEnd - kRampGap;
        drawn.back().to = after;
        // A mark that would run past the end of the system ends with it, as
        // far back as the system's start allows (ADR-0176). One with a line
        // ends where the line does, inside the system.
        if (const double past = std::min(after - system.width, mark.x);
            past > kEpsilon && to - from < kRampMinLine) {
            const Drawn& own = drawn.back();
            for (std::size_t g = own.glyphs; g < system.glyphs.size(); ++g) {
                system.glyphs[g].origin.x -= past;
            }
            for (std::size_t t = own.texts; t < system.texts.size(); ++t) {
                system.texts[t].origin.x -= past;
            }
            drawn.back().from -= past;
            drawn.back().to -= past;
        }
        if (to - from >= kRampMinLine) {
            const double y = baseline - kRampLift;
            system.lines.push_back(LineItem{.from = {from, y},
                                            .to = {to, y},
                                            .thickness = kRampThickness,
                                            .dash = kRampDash,
                                            .role = Role::Tempo,
                                            .measure = static_cast<std::uint32_t>(mark.measure)});
            drawn.back().to = to;
        }
    }
    // A mark that would run into the one before it on its line goes up a line,
    // as high as the tallest mark: two changes in short measures, or a triplet
    // feel mark before one.
    const double rowHeight = baseline - highest + kTempoRowGap;
    std::vector<double> ends; // where each line's last mark ends, from the lowest
    for (std::size_t i = 0; i < drawn.size(); ++i) {
        const Drawn& mark = drawn[i];
        std::size_t row = 0;
        while (row < ends.size() && mark.from < ends[row] + kTempoMarkGap - kEpsilon) {
            ++row;
        }
        if (row == ends.size()) {
            ends.push_back(mark.to);
        } else {
            ends[row] = mark.to;
        }
        if (row == 0) {
            continue;
        }
        const double lift = static_cast<double>(row) * rowHeight;
        const bool last = i + 1 == drawn.size();
        const auto until = [&](std::size_t Drawn::* first, std::size_t all) {
            return last ? all : drawn[i + 1].*first;
        };
        for (std::size_t g = mark.glyphs; g < until(&Drawn::glyphs, system.glyphs.size()); ++g) {
            system.glyphs[g].origin.y -= lift;
        }
        for (std::size_t t = mark.texts; t < until(&Drawn::texts, system.texts.size()); ++t) {
            system.texts[t].origin.y -= lift;
        }
        for (std::size_t l = mark.lines; l < until(&Drawn::lines, system.lines.size()); ++l) {
            system.lines[l].from.y -= lift;
            system.lines[l].to.y -= lift;
        }
    }
    if (!ends.empty()) {
        highest -= static_cast<double>(ends.size() - 1) * rowHeight;
    }
    system.top = std::min(system.top, highest);
}

// What every line starting at measure `first` starts with: the clefs, the key
// signatures after the widest clef and the time signatures after the widest
// key, each in a column over the staves. Returns where it ends.
double drawHeader(std::span<const std::unique_ptr<StaffWriter>> writers, std::size_t first) {
    double x = 0.0;
    for (const HeaderPart part : {HeaderPart::Clef, HeaderPart::Key, HeaderPart::Time}) {
        double after = x;
        for (const auto& writer : writers) {
            after = std::max(after, writer->header(first, part, x));
        }
        x = after;
    }
    return x;
}

// The signatures measure m changes to after `x`, in columns as in a header.
// Returns where they end.
double drawChanges(std::span<const std::unique_ptr<StaffWriter>> writers, std::size_t m, double x) {
    for (const HeaderPart part : {HeaderPart::Key, HeaderPart::Time}) {
        double after = x;
        for (const auto& writer : writers) {
            after = std::max(after, writer->changes(m, part, x));
        }
        x = after;
    }
    return x;
}

// Measures [first, last) with one set of writers.
void measureRange(const core::Song& song, std::span<const StaffSelection> staves,
                  const EngravingFont& font, std::size_t first, std::size_t last, double density,
                  std::span<MeasureWidth> widths) {
    const std::vector<std::unique_ptr<StaffWriter>> writers = makeWriters(song, staves, font);
    const core::MeasureLayouts& layouts = song.measureLayouts(layoutScope(staves));
    std::vector<std::vector<ColumnInk>> columns(writers.size());
    std::vector<ColumnInk> all;
    std::vector<ColumnInk> merged;
    for (std::size_t m = first; m < last; ++m) {
        MeasureWidth& width = widths[m - first];
        const core::MeasureHeader& header = song.measureHeader(m);
        double emptyWidth = 0.0;
        double opening = 0.0;
        width.header = drawHeader(writers, m);
        width.changes = m > 0 ? drawChanges(writers, m, 0.0) : 0.0;
        for (std::size_t s = 0; s < writers.size(); ++s) {
            StaffWriter& writer = *writers[s];
            if (header.repeatStart) {
                opening = std::max(opening, writer.opening(m, 0.0));
            }
            writer.collect(m, columns[s]);
            emptyWidth = std::max(emptyWidth, writer.emptyWidth());
            width.barline = std::max(
                width.barline, writer.barline(m, writer.ending(m, 0.0), closingBarline(song, m)));
            writer.clearItems();
        }
        if (header.repeatStart) {
            width.opening = kRepeatGap + opening;
            width.openingInline = m > 0 ? opening - overlap(song, m, font) : width.opening;
        }
        merge(columns, all, merged);
        springsOf(merged, song.measureHeader(m).timeSignature.measureLength(), emptyWidth,
                  densityOf(layouts, m, density), width);
    }
}

// Raises `number`, a system's measure number, until it is clear of what the
// system has where it stands.
void raiseOverInk(TextItem& number, const DisplayList& system, const EngravingFont& font) {
    // It only goes up: what it can meet starts over its foot, which the system
    // is read for once.
    Rect box = textInk(number);
    const double foot = box.y + box.height;
    const double right = box.x + box.width + kMeasureNumberGap;
    std::vector<Rect> over;
    const auto look = [&](const Rect& ink) {
        if (ink.y < foot && ink.x < right && ink.x + ink.width > box.x) {
            over.push_back(ink);
        }
    };
    for (const GlyphItem& glyph : system.glyphs) {
        look(itemInk(glyph, font));
    }
    for (const TextItem& text : system.texts) {
        // Most are the numbers on a tablature's strings, slow to measure.
        if (text.origin.y - kTextAscent * text.size < foot) {
            look(itemInk(text));
        }
    }
    for (const LineItem& line : system.lines) {
        look(itemInk(line));
    }
    for (const CurveItem& curve : system.curves) {
        look(itemInk(curve));
    }
    for (bool raised = true; raised;) {
        raised = false;
        double top = box.y;
        for (const Rect& ink : over) {
            if (ink.y < box.y + box.height && ink.y + ink.height > box.y) {
                top = std::min(top, ink.y);
                raised = true;
            }
        }
        if (raised) {
            number.origin.y = top - kMeasureNumberGap;
            box = textInk(number);
        }
    }
}

} // namespace

std::vector<std::unique_ptr<StaffWriter>> makeWriters(const core::Song& song,
                                                      std::span<const StaffSelection> staves,
                                                      const EngravingFont& font) {
    if (staves.empty()) {
        throw std::invalid_argument("layout: no staves");
    }
    const auto shows = [&](const StaffSelection& selection, StaffView view) {
        return std::ranges::any_of(staves, [&](const StaffSelection& other) {
            return other.track == selection.track && other.staff == selection.staff &&
                   other.view == view;
        });
    };
    std::vector<std::unique_ptr<StaffWriter>> writers;
    writers.reserve(staves.size());
    for (const StaffSelection& selection : staves) {
        const core::Staff& staff = song.track(selection.track).staff(selection.staff);
        if (selection.view == StaffView::Standard) {
            writers.push_back(makeStandardWriter(song, selection.track, selection.staff, font,
                                                 !shows(selection, StaffView::Tablature),
                                                 selection.drawings));
            continue;
        }
        if (!staff.isFretted()) {
            throw std::invalid_argument("layout: tablature of a staff without tuning");
        }
        writers.push_back(makeTabWriter(song, selection.track, selection.staff, font,
                                        !shows(selection, StaffView::Standard),
                                        showsTabRhythm(selection, staves), selection.drawings));
    }
    return writers;
}

std::vector<MeasureWidth> measureWidths(const core::Song& song,
                                        std::span<const StaffSelection> staves,
                                        const EngravingFont& font, std::size_t first,
                                        std::size_t last, unsigned threads, double density) {
    std::vector<MeasureWidth> widths(last - first);
    const std::size_t jobs = (widths.size() + kMeasuresPerJob - 1) / kMeasuresPerJob;
    core::forEachIndex(0, jobs, core::threadsFor(threads, widths.size(), kParallelMeasures, jobs),
                       [&](std::size_t job) {
                           const std::size_t from = first + job * kMeasuresPerJob;
                           const std::size_t to = std::min(last, from + kMeasuresPerJob);
                           measureRange(song, staves, font, from, to, density,
                                        std::span(widths).subspan(from - first, to - from));
                       });
    return widths;
}

double nameIndent(const core::Song& song, std::span<const StaffSelection> staves) {
    const bool several = std::ranges::any_of(staves, [&](const StaffSelection& selection) {
        return selection.track != staves.front().track;
    });
    if (!several) {
        return 0.0;
    }
    double widest = 0.0;
    for (const StaffSelection& selection : staves) {
        widest = std::max(widest, textWidth(song.track(selection.track).name(), kTrackNameSize));
    }
    return widest > 0.0 ? widest + kTrackNameGap : 0.0;
}

double braceRoom(std::span<const StaffSelection> staves) {
    return grandStaves(staves).empty() ? 0.0 : kBraceRoom;
}

DisplayList layoutLine(const core::Song& song, std::span<const StaffSelection> staves,
                       const EngravingFont& font, std::size_t first, std::size_t last,
                       const LineOptions& options) {
    const double stretch = options.stretch;
    const std::vector<std::unique_ptr<StaffWriter>> writers = makeWriters(song, staves, font);
    const core::MeasureLayouts& layouts = song.measureLayouts(layoutScope(staves));
    std::vector<MeasureBox> measures;
    measures.reserve(last - first);
    std::vector<ColumnBox> columnBoxes;
    double x = drawHeader(writers, first);
    std::vector<std::vector<ColumnInk>> columns(writers.size());
    std::vector<ColumnInk> all;
    std::vector<ColumnInk> merged;
    std::vector<ColumnPosition> positions;
    std::vector<double> barlineEnds;
    barlineEnds.reserve(last - first);
    MeasureWidth width;
    for (std::size_t m = first; m < last; ++m) {
        const core::MeasureHeader& header = song.measureHeader(m);
        bool changed = false;
        if (m > first) {
            const double after = drawChanges(writers, m, x);
            changed = after > x;
            x = after;
        }
        if (header.repeatStart) {
            // After the header or the changes, or in place of the barline before.
            const double from = m == first || changed ? x + kRepeatGap : x - overlap(song, m, font);
            double after = from;
            for (const auto& writer : writers) {
                after = std::max(after, writer->opening(m, from));
            }
            x = after;
        }
        double emptyWidth = 0.0;
        for (std::size_t s = 0; s < writers.size(); ++s) {
            writers[s]->collect(m, columns[s]);
            emptyWidth = std::max(emptyWidth, writers[s]->emptyWidth());
        }
        merge(columns, all, merged);
        springsOf(merged, song.measureHeader(m).timeSignature.measureLength(), emptyWidth,
                  densityOf(layouts, m, options.density), width);
        const double start = x;
        const double barline = space(merged, width, start, m == first ? kFirstNoteGap : kBarlineGap,
                                     stretch, positions);
        for (const auto& writer : writers) {
            writer->draw(positions, start, barline);
        }
        MeasureBox box{.index = m, .x = start, .width = barline - start};
        const core::Fraction length = song.measureHeader(m).timeSignature.measureLength();
        box.onsets.reserve(positions.size());
        for (const ColumnPosition& position : positions) {
            box.onsets.push_back(
                MeasureOnset{.at = (position.start / length).toDouble(), .x = position.x});
            columnBoxes.push_back(
                ColumnBox{.measure = m, .start = position.start, .x = position.x});
        }
        measures.push_back(std::move(box));
        const BarlineKind closes = closingBarline(song, m);
        // The barline after what closes the measure on any staff.
        double closing = barline;
        for (const auto& writer : writers) {
            closing = std::max(closing, writer->ending(m, barline));
        }
        double after = closing;
        for (const auto& writer : writers) {
            after = std::max(after, writer->barline(m, closing, closes));
        }
        barlineEnds.push_back(after);
        x = after;
    }

    // Staves one under the other, far enough apart for their ink.
    DisplayList system;
    system.width = x;
    double previousY = 0.0;
    double previousBottom = 0.0;
    double previousHeight = 0.0;
    for (std::size_t s = 0; s < writers.size(); ++s) {
        DisplayList staff = writers[s]->finish(x);
        double y = 0.0;
        if (s == 0) {
            system.top = staff.top;
        } else {
            y = std::max(previousY + previousHeight + options.staffDistance,
                         previousBottom + options.staffInkGap - staff.top);
        }
        staff.staves.push_back(StaffBox{.track = staves[s].track,
                                        .staff = staves[s].staff,
                                        .view = staves[s].view,
                                        .x = 0.0,
                                        .y = 0.0,
                                        .width = x,
                                        .height = writers[s]->height(),
                                        .lines = writers[s]->lineCount()});
        shift(staff, 0.0, y);
        previousY = y;
        previousBottom = staff.bottom;
        previousHeight = writers[s]->height();
        system.bottom = staff.bottom;
        append(system, std::move(staff));
    }
    markRepeats(system, song, measures, barlineEnds, font);
    markNavigation(system, song, measures, barlineEnds, font);
    markTempo(system, song, measures, font);
    // The names and the brace go left of the system once it is drawn.
    const double names = options.named ? nameIndent(song, staves) : 0.0;
    const double indent = names + braceRoom(staves);
    markSections(system, song, measures, barlineEnds, font, options.room - indent);
    const double height = previousY + previousHeight;
    if (writers.size() > 1) {
        // The line joining the staves at the start of the system.
        const double thin = font.defaults().thinBarlineThickness;
        system.lines.push_back(LineItem{.from = {thin / 2, 0.0},
                                        .to = {thin / 2, height},
                                        .thickness = thin,
                                        .role = Role::Barline,
                                        .measure = static_cast<std::uint32_t>(first)});
    }
    if (options.numbered) {
        TextItem number;
        number.text = std::to_string(first + 1);
        number.origin = {0.0, kMeasureNumberY};
        number.size = kMeasureNumberSize;
        number.align = TextAlign::Left;
        number.face = TextFace::Italic;
        number.role = Role::MeasureNumber;
        number.measure = static_cast<std::uint32_t>(first);
        raiseOverInk(number, system, font);
        system.top = std::min(system.top, number.origin.y - kTextAscent * kMeasureNumberSize);
        system.texts.push_back(std::move(number));
    }
    for (MeasureBox& measure : measures) {
        measure.height = height;
    }
    system.measures = std::move(measures);
    system.columns = std::move(columnBoxes);
    braceStaves(system, staves, font);
    if (indent > 0.0) {
        shift(system, indent, 0.0);
        system.width += indent;
    }
    if (names > 0.0) {
        nameTracks(system, song, staves, names);
    }
    system.systems.push_back(SystemBox{.firstMeasure = first,
                                       .measureCount = last - first,
                                       .x = 0.0,
                                       .y = 0.0,
                                       .width = system.width,
                                       .height = height,
                                       .top = system.top,
                                       .bottom = system.bottom});
    return system;
}

} // namespace detail

DisplayList layoutSystem(const core::Song& song, std::span<const StaffSelection> staves,
                         const EngravingFont& font, const StaffLayoutOptions& options) {
    if (staves.empty()) {
        throw std::invalid_argument("layoutSystem: no staves");
    }
    if (options.firstMeasure >= song.measureCount()) {
        throw std::out_of_range("layoutSystem: no measure " + std::to_string(options.firstMeasure));
    }
    const std::size_t first = options.firstMeasure;
    const std::size_t last = first + std::min(options.measureCount, song.measureCount() - first);
    return detail::layoutLine(song, staves, font, first, last, {});
}

namespace {

// Appends the staves of track `t` shown as `view` with `tabRhythm`: a staff
// without a tuning shows standard notation in every view.
void selectTrack(const core::Song& song, std::size_t t, TrackView view, TabRhythm tabRhythm,
                 std::vector<StaffSelection>& selection) {
    if (t >= song.trackCount()) {
        throw std::out_of_range("selectTracks: no such track");
    }
    const bool standard = view != TrackView::Tablature;
    const bool tablature = view != TrackView::Standard;
    for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
        const bool fretted = song.track(t).staff(s).isFretted();
        if (standard || !fretted) {
            selection.push_back({.track = t, .staff = s, .view = StaffView::Standard});
        }
        if (tablature && fretted) {
            selection.push_back(
                {.track = t, .staff = s, .view = StaffView::Tablature, .tabRhythm = tabRhythm});
        }
    }
}

} // namespace

bool showsTabRhythm(const StaffSelection& selection,
                    std::span<const StaffSelection> staves) noexcept {
    if (selection.view != StaffView::Tablature) {
        return false;
    }
    switch (selection.tabRhythm) {
    case TabRhythm::Auto:
        return std::ranges::none_of(staves, [&](const StaffSelection& other) {
            return other.track == selection.track && other.staff == selection.staff &&
                   other.view == StaffView::Standard;
        });
    case TabRhythm::Show:
        return true;
    case TabRhythm::Hide:
        return false;
    }
    return false;
}

std::vector<StaffSelection> selectTracks(const core::Song& song,
                                         std::span<const std::size_t> tracks, TrackView view,
                                         TabRhythm tabRhythm) {
    std::vector<StaffSelection> selection;
    for (const std::size_t t : tracks) {
        selectTrack(song, t, view, tabRhythm, selection);
    }
    return selection;
}

std::vector<StaffSelection> selectTracks(const core::Song& song,
                                         std::span<const std::size_t> tracks, TrackView view,
                                         std::span<const TabRhythm> tabRhythms) {
    if (tabRhythms.size() != tracks.size()) {
        throw std::invalid_argument("selectTracks: a tab rhythm choice for each track");
    }
    std::vector<StaffSelection> selection;
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        selectTrack(song, tracks[i], view, tabRhythms[i], selection);
    }
    return selection;
}

std::vector<StaffSelection> selectTracks(const core::Song& song,
                                         std::span<const std::size_t> tracks,
                                         std::span<const TrackView> views, TabRhythm tabRhythm) {
    if (views.size() != tracks.size()) {
        throw std::invalid_argument("selectTracks: a view for each track");
    }
    std::vector<StaffSelection> selection;
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        selectTrack(song, tracks[i], views[i], tabRhythm, selection);
    }
    return selection;
}

std::vector<StaffSelection> selectTracks(const core::Song& song,
                                         std::span<const std::size_t> tracks,
                                         std::span<const TrackView> views,
                                         std::span<const TabRhythm> tabRhythms) {
    if (views.size() != tracks.size()) {
        throw std::invalid_argument("selectTracks: a view for each track");
    }
    if (tabRhythms.size() != tracks.size()) {
        throw std::invalid_argument("selectTracks: a tab rhythm choice for each track");
    }
    std::vector<StaffSelection> selection;
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        selectTrack(song, tracks[i], views[i], tabRhythms[i], selection);
    }
    return selection;
}

bool hasTablature(const core::Song& song, std::span<const std::size_t> tracks) {
    return std::ranges::any_of(tracks, [&song](std::size_t t) {
        if (t >= song.trackCount()) {
            throw std::out_of_range("hasTablature: no such track");
        }
        const core::Track& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            if (track.staff(s).isFretted()) {
                return true;
            }
        }
        return false;
    });
}

DisplayList layoutStaff(const core::Song& song, std::size_t track, std::size_t staff,
                        const EngravingFont& font, const StaffLayoutOptions& options) {
    const StaffSelection selection{.track = track, .staff = staff, .view = StaffView::Standard};
    return layoutSystem(song, std::span(&selection, 1), font, options);
}

} // namespace ghostnote::notation
