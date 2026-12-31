// SPDX-License-Identifier: AGPL-3.0-or-later
// What differs between a song before and after an edit (ADR-0232).
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/song_changes.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

constexpr std::array<std::pair<Bus, std::string_view>, 3> kBuses{
    {{Bus::Reverb, "reverb-bus"}, {Bus::Delay, "delay-bus"}, {Bus::Master, "master-bus"}}};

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

// Which parts of a track differ, its measures and layouts aside.
std::vector<std::string_view> trackParts(const Track& a, const Track& b) {
    std::vector<std::string_view> parts;
    const auto part = [&parts](bool differs, std::string_view name) {
        if (differs) {
            parts.push_back(name);
        }
    };
    part(a.name() != b.name() || a.shortName() != b.shortName(), "name");
    part(!(a.instrument() == b.instrument()), "instrument");
    part(a.icon() != b.icon(), "icon");
    part(a.playingStyle() != b.playingStyle(), "playing-style");
    part(a.variedTakes() != b.variedTakes(), "varied-takes");
    part(a.doubled() != b.doubled(), "doubled");
    part(a.humanTouch() != b.humanTouch(), "human-touch");
    part(a.smartArticulations() != b.smartArticulations(), "smart-articulations");
    bool staves = a.staffCount() != b.staffCount();
    for (std::size_t s = 0; !staves && s < a.staffCount(); ++s) {
        const Staff& old = a.staff(s);
        const Staff& now = b.staff(s);
        staves =
            old.clef() != now.clef() || old.tuning() != now.tuning() || old.capo() != now.capo();
    }
    part(staves, "staves");
    part(a.hasColour() != b.hasColour() || !(a.colour() == b.colour()), "colour");
    part(!(a.mix() == b.mix()), "mix");
    part(a.mixChanges() != b.mixChanges(), "mix-changes");
    part(!(a.sends() == b.sends()), "sends");
    part(a.effects() != b.effects(), "effects");
    part(a.rigs() != b.rigs(), "rigs");
    part(a.rigChanges() != b.rigChanges(), "rig-changes");
    return parts;
}

// Whether two tracks differ in something no part names and no other answer of
// SongChanges covers: a field of Track that trackParts() does not know. Their
// measures and layouts are answered apart, so a track that differs in those is
// explained; only then is Track's own comparison of no use.
bool differsOtherwise(const Track& a, const Track& b) {
    if (!(a.measureLayouts() == b.measureLayouts())) {
        return false;
    }
    for (std::size_t s = 0; s < a.staffCount(); ++s) {
        const Staff& old = a.staff(s);
        const Staff& now = b.staff(s);
        if (old.measureCount() != now.measureCount()) {
            return false;
        }
        for (std::size_t m = 0; m < old.measureCount(); ++m) {
            if (!(old.sharedMeasure(m) == now.sharedMeasure(m))) {
                return false;
            }
        }
    }
    return !(a == b);
}

bool sameLayout(const Song& before, const Song& after) {
    if (!(before.layoutSettings() == after.layoutSettings()) ||
        !(before.measureLayouts(LayoutScope::song()) ==
          after.measureLayouts(LayoutScope::song()))) {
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
auto issueKey(const Issue& issue) {
    return std::tuple{issue.track, issue.staff, issue.measure, issue.voice,
                      issue.beat,  issue.note,  issue.kind};
}

bool issueBefore(const Issue& a, const Issue& b) {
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
        if (t >= before.trackCount()) {
            changes.tracks.push_back({.track = t, .parts = {"new"}});
            continue;
        }
        const Track& old = before.track(t);
        const Track& now = after.track(t);
        std::vector<std::string_view> parts = trackParts(old, now);
        if (parts.empty() && differsOtherwise(old, now)) {
            parts.emplace_back("other");
        }
        if (!parts.empty()) {
            changes.tracks.push_back({.track = t, .parts = std::move(parts)});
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
    if (!(before.recording() == after.recording())) {
        changes.song.emplace_back("recording");
    }
    for (const auto& [bus, name] : kBuses) {
        if (before.effects(ChainPlace::ofBus(bus)) != after.effects(ChainPlace::ofBus(bus))) {
            changes.song.emplace_back(name);
        }
    }
    // The measures, the tracks and the parts above found nothing: a field of
    // Song that none of them knows must still not read as no change.
    if (changes.nothing() && !(before == after)) {
        changes.song.emplace_back("other");
    }
    // Sorted and compared in one pass each way, as a song may have thousands.
    std::vector<Issue> old = validateChangedStaves(before, after);
    std::vector<Issue> now = validateChangedStaves(after, before);
    std::ranges::sort(old, issueBefore);
    std::ranges::sort(now, issueBefore);
    std::ranges::set_difference(now, old, std::back_inserter(changes.raised), issueBefore);
    std::ranges::set_difference(old, now, std::back_inserter(changes.cleared), issueBefore);
    return changes;
}

} // namespace ghostnote::core
