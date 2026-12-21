// SPDX-License-Identifier: AGPL-3.0-or-later
// What a run of edit steps changed in a song (ADR-0232).
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/steps/song_changes.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <tuple>
#include <vector>

namespace ghostnote::steps {

namespace {

using core::Song;
using core::Track;

// Whether measure `a` of `before` and measure `b` of `after` hold the same:
// their headers, and the measure of every staff of the tracks both have.
bool sameMeasure(const Song& before, std::size_t a, const Song& after, std::size_t b) {
    if (!(before.measureHeader(a) == after.measureHeader(b))) {
        return false;
    }
    const std::size_t tracks = std::min(before.trackCount(), after.trackCount());
    for (std::size_t t = 0; t < tracks; ++t) {
        const Track& old = before.track(t);
        const Track& now = after.track(t);
        const std::size_t staves = std::min(old.staffCount(), now.staffCount());
        for (std::size_t s = 0; s < staves; ++s) {
            if (!(old.staff(s).sharedMeasure(a) == now.staff(s).sharedMeasure(b))) {
                return false;
            }
        }
    }
    return true;
}

void addMeasure(std::vector<MeasureSpan>& spans, std::size_t m) {
    if (!spans.empty() && spans.back().last + 1 == m) {
        spans.back().last = m;
    } else {
        spans.push_back(MeasureSpan{.first = m, .last = m});
    }
}

std::vector<MeasureSpan> changedMeasures(const Song& before, const Song& after) {
    std::vector<MeasureSpan> spans;
    const std::size_t old = before.measureCount();
    const std::size_t now = after.measureCount();
    if (old == now) {
        for (std::size_t m = 0; m < now; ++m) {
            if (!sameMeasure(before, m, after, m)) {
                addMeasure(spans, m);
            }
        }
        return spans;
    }
    // Measures came or went: what stays the same from the start and from the
    // end, and the span between them.
    const std::size_t shorter = std::min(old, now);
    std::size_t start = 0;
    while (start < shorter && sameMeasure(before, start, after, start)) {
        ++start;
    }
    std::size_t end = 0;
    while (end < shorter - start && sameMeasure(before, old - 1 - end, after, now - 1 - end)) {
        ++end;
    }
    if (now - end > start) {
        spans.push_back(MeasureSpan{.first = start, .last = now - end - 1});
    }
    return spans;
}

// A track's own settings, its measures aside.
bool sameSettings(const Track& a, const Track& b) {
    if (a.name() != b.name() || a.shortName() != b.shortName() || a.icon() != b.icon() ||
        !(a.instrument() == b.instrument()) || !(a.mix() == b.mix()) ||
        a.mixChanges() != b.mixChanges() || a.staffCount() != b.staffCount()) {
        return false;
    }
    for (std::size_t s = 0; s < a.staffCount(); ++s) {
        const core::Staff& old = a.staff(s);
        const core::Staff& now = b.staff(s);
        if (old.clef() != now.clef() || old.tuning() != now.tuning() || old.capo() != now.capo()) {
            return false;
        }
    }
    return true;
}

bool sameLayout(const Song& before, const Song& after) {
    if (!(before.layoutSettings() == after.layoutSettings()) ||
        !(before.measureLayouts(core::LayoutScope::song()) ==
          after.measureLayouts(core::LayoutScope::song()))) {
        return false;
    }
    const std::size_t tracks = std::min(before.trackCount(), after.trackCount());
    for (std::size_t t = 0; t < tracks; ++t) {
        if (!(before.track(t).measureLayouts() == after.track(t).measureLayouts())) {
            return false;
        }
    }
    return true;
}

// Where an issue is, then what it is: validate()'s order, made total.
auto issueKey(const core::Issue& issue) {
    return std::tuple{issue.track, issue.staff, issue.measure, issue.voice,
                      issue.beat,  issue.note,  issue.kind};
}

bool issueBefore(const core::Issue& a, const core::Issue& b) {
    return issueKey(a) < issueKey(b);
}

} // namespace

SongChanges songChanges(const Song& before, const Song& after) {
    SongChanges changes;
    changes.measures = changedMeasures(before, after);
    if (before.measureCount() != after.measureCount()) {
        changes.measureCount = std::pair{before.measureCount(), after.measureCount()};
    }
    if (before.trackCount() != after.trackCount()) {
        changes.trackCount = std::pair{before.trackCount(), after.trackCount()};
    }
    for (std::size_t t = 0; t < after.trackCount(); ++t) {
        if (t >= before.trackCount() || !sameSettings(before.track(t), after.track(t))) {
            changes.tracks.push_back(t);
        }
    }
    if (!(before.info() == after.info())) {
        changes.song.emplace_back("credits");
    }
    if (!(before.startTempo() == after.startTempo())) {
        changes.song.emplace_back("tempo");
    }
    if (before.loops() != after.loops()) {
        changes.song.emplace_back("loops");
    }
    if (!sameLayout(before, after)) {
        changes.song.emplace_back("layout");
    }
    // Sorted and compared in one pass each way, as a song may have thousands.
    std::vector<core::Issue> old = core::validateChangedStaves(before, after);
    std::vector<core::Issue> now = core::validateChangedStaves(after, before);
    std::ranges::sort(old, issueBefore);
    std::ranges::sort(now, issueBefore);
    std::ranges::set_difference(now, old, std::back_inserter(changes.raised), issueBefore);
    std::ranges::set_difference(old, now, std::back_inserter(changes.cleared), issueBefore);
    return changes;
}

} // namespace ghostnote::steps
