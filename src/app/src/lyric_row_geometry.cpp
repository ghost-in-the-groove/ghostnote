// SPDX-License-Identifier: AGPL-3.0-or-later
#include "lyric_row_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ghostnote::app {

namespace {

constexpr double kSpace = 0.24;       // between two words on a note, of the words' size
constexpr double kAfterWord = 0.32;   // at least, before the next note
constexpr double kAfterHyphen = 0.44; // the same with a hyphen to draw
constexpr double kTimeSlack = 1e-9;

// What a syllable without a note takes past the last one.
double leftoverRoom(double width, double size) {
    return width + size * kAfterWord;
}

} // namespace

LyricRowGeometry layOutLyricRow(const LyricRowContent& content, const LyricRowStyle& style) {
    LyricRowGeometry out;
    const std::size_t count = content.starts.size();
    if (count == 0) {
        return out;
    }
    // The words on each note, and how long it lasts to the next one.
    std::vector<double> words(count);
    std::vector<double> after(count);
    std::vector<double> marks(count);
    std::vector<double> lasts(count);
    std::vector<char> bar(count);
    double left = 0.0;      // the words without a note
    double leftAfter = 0.0; // and what follows each
    for (std::size_t k = 0; k < content.notes.size(); ++k) {
        const std::size_t note = content.notes[k];
        if (note >= count) {
            left += content.widths[k];
            leftAfter += kAfterWord;
            continue;
        }
        if (words[note] > 0.0 && content.wordStart[k] != 0) {
            words[note] += style.size * kSpace;
        }
        words[note] += content.widths[k];
        after[note] = content.wordEnd[k] != 0 ? kAfterWord : style.flowing ? 0.0 : kAfterHyphen;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const double end = i + 1 < count ? content.starts[i + 1] : content.length;
        lasts[i] = std::max(end - content.starts[i], 0.0);
        bar[i] =
            i > 0 && std::ranges::any_of(
                         content.bars,
                         [&](double at) { return std::abs(at - content.starts[i]) < kTimeSlack; })
                ? char{1}
                : char{0};
        for (const auto& [at, width] : content.marks) {
            if (at > content.starts[i] - kTimeSlack && at < end - kTimeSlack) {
                marks[i] = std::max(marks[i], width);
            }
        }
    }
    const auto least = [&](std::size_t i, double scale) {
        const double sung = words[i] > 0.0 ? words[i] * scale + style.size * scale * after[i] : 0.0;
        return std::max({sung, marks[i], style.flowing ? 0.0 : style.leastNote});
    };
    const auto room = [&](std::size_t i, bool first) {
        return bar[i] != 0 && !first && !style.flowing ? style.barRoom : 0.0;
    };
    const auto needed = [&](double scale) {
        double sum = left * scale + leftAfter * style.size * scale;
        for (std::size_t i = 0; i < count; ++i) {
            sum += least(i, scale) + room(i, i == 0);
        }
        return sum;
    };
    // One line at the size that fits. The words shrink in proportion, the rest
    // does not, so the size is looked for.
    const double smallest = std::min(style.leastSize / style.size, 1.0);
    out.scale = 1.0;
    if (needed(1.0) > style.width) {
        double low = smallest;
        double high = 1.0;
        for (int i = 0; i < 12; ++i) {
            const double middle = (low + high) / 2.0;
            (needed(middle) > style.width ? high : low) = middle;
        }
        out.scale = low;
    }
    // Where each line starts.
    std::vector<std::size_t> starts{0};
    if (needed(out.scale) > style.width + 0.5) {
        out.scale = smallest;
        double used = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t first = starts.back();
            const double wide = least(i, out.scale) + room(i, i == first);
            if (i > first && used + wide > style.width) {
                // Back to the last barline of the line's second half.
                std::size_t cut = i;
                for (std::size_t j = i; j > first + (i - first) / 2; --j) {
                    if (bar[j] != 0) {
                        cut = j;
                        break;
                    }
                }
                starts.push_back(cut);
                used = 0.0;
                for (std::size_t j = cut; j < i; ++j) {
                    used += least(j, out.scale) + room(j, j == cut);
                }
                used += least(i, out.scale) + room(i, i == cut);
            } else {
                used += wide;
            }
        }
    }
    out.lines = starts.size();
    out.columns.resize(count);
    for (std::size_t line = 0; line < out.lines; ++line) {
        const std::size_t from = starts[line];
        const std::size_t to = line + 1 < out.lines ? starts[line + 1] : count;
        double width = style.width;
        if (to == count) {
            width -= left * out.scale + leftAfter * style.size * out.scale;
        }
        double bars = 0.0;
        double most = 0.0;
        for (std::size_t i = from; i < to; ++i) {
            bars += room(i, i == from);
            most = std::max(most, lasts[i]);
        }
        // How wide a whole note is: the most that fits, no note under its words.
        const auto taken = [&](double whole) {
            double sum = bars;
            for (std::size_t i = from; i < to; ++i) {
                sum += std::max(least(i, out.scale), lasts[i] * whole);
            }
            return sum;
        };
        double low = 0.0;
        double high = most > 0.0 && !style.flowing ? width / most : 0.0;
        for (int i = 0; i < 24; ++i) {
            const double middle = (low + high) / 2.0;
            (taken(middle) > width ? high : low) = middle;
        }
        double x = 0.0;
        for (std::size_t i = from; i < to; ++i) {
            x += room(i, i == from);
            const double wide = std::max(least(i, out.scale), lasts[i] * low);
            out.columns[i] = {.x = x, .width = wide, .line = line};
            x += wide;
        }
    }
    out.spots = lyricSpots(out, content, content.notes, style);
    return out;
}

std::vector<LyricRowGeometry::Spot> lyricSpots(const LyricRowGeometry& geometry,
                                               const LyricRowContent& content,
                                               std::span<const std::size_t> notes,
                                               const LyricRowStyle& style) {
    std::vector<LyricRowGeometry::Spot> spots(notes.size());
    if (geometry.columns.empty()) {
        return spots;
    }
    const double size = style.size * geometry.scale;
    const LyricRowGeometry::Column& last = geometry.columns.back();
    double past = last.x + last.width;
    for (std::size_t k = 0; k < notes.size(); ++k) {
        LyricRowGeometry::Spot& spot = spots[k];
        spot.width = content.widths[k] * geometry.scale;
        if (notes[k] >= geometry.columns.size()) {
            spot.x = past;
            spot.line = last.line;
            past += leftoverRoom(spot.width, size);
            continue;
        }
        const LyricRowGeometry::Column& column = geometry.columns[notes[k]];
        spot.line = column.line;
        spot.x = column.x;
        if (k > 0 && notes[k - 1] == notes[k]) {
            spot.x = spots[k - 1].x + spots[k - 1].width +
                     (content.wordStart[k] != 0 ? size * kSpace : 0.0);
        }
    }
    return spots;
}

LyricRowGeometry::Spot LyricRowGeometry::at(const LyricRowContent& content, double at) const {
    if (columns.empty()) {
        return {};
    }
    const auto after = std::ranges::upper_bound(content.starts, at + kTimeSlack);
    const auto i = after == content.starts.begin()
                       ? std::size_t{0}
                       : static_cast<std::size_t>(after - content.starts.begin()) - 1;
    const double end = i + 1 < content.starts.size() ? content.starts[i + 1] : content.length;
    const double lasts = end - content.starts[i];
    const double part = lasts > 0.0 ? std::clamp((at - content.starts[i]) / lasts, 0.0, 1.0) : 0.0;
    return {.x = columns[i].x + columns[i].width * part, .width = 0.0, .line = columns[i].line};
}

std::size_t LyricRowGeometry::noteNear(double x, std::size_t line, std::size_t least) const {
    std::size_t best = std::min(least, columns.empty() ? 0 : columns.size() - 1);
    double away = std::numeric_limits<double>::infinity();
    for (std::size_t i = best; i < columns.size(); ++i) {
        // A note of another line only when this one has none left.
        const double apart = line > columns[i].line ? static_cast<double>(line - columns[i].line)
                                                    : static_cast<double>(columns[i].line - line);
        const double distance = std::abs(columns[i].x - x) + apart * 1e6;
        if (distance < away) {
            away = distance;
            best = i;
        }
    }
    return best;
}

std::optional<std::size_t> LyricRowGeometry::syllableNear(double x, std::size_t line) const {
    std::optional<std::size_t> best;
    double away = std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k < spots.size(); ++k) {
        const Spot& spot = spots[k];
        const double apart = line > spot.line ? static_cast<double>(line - spot.line)
                                              : static_cast<double>(spot.line - line);
        const double distance = std::max({spot.x - x, x - spot.x - spot.width, 0.0}) + apart * 1e6;
        if (distance < away) {
            away = distance;
            best = k;
        }
    }
    return best;
}

} // namespace ghostnote::app
