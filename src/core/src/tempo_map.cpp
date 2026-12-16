// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/core/tempo_map.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <vector>

namespace ghostnote::core {

TempoMap::TempoMap(const Song& song, double speed) : speed_(speed) {
    // Every change along the song, with its slope: towards the next change's
    // speed when it is gradual.
    struct Change {
        std::size_t measure = 0;
        double offset = 0.0; // in the measure
        double at = 0.0;     // in the song
        double speed = 0.0;
        bool gradual = false;
        double slope = 0.0;
    };
    std::vector<Change> changes;
    std::vector<double> starts; // of the measures, in the song
    starts.reserve(song.measureCount());
    Fraction start;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        starts.push_back(start.toDouble());
        for (const TempoChange& change : song.measureHeader(m).tempoChanges) {
            changes.push_back({.measure = m,
                               .offset = change.offset.toDouble(),
                               .at = (start + change.offset).toDouble(),
                               .speed = speedOf(change.tempo),
                               .gradual = change.gradual});
        }
        start += song.measureHeader(m).timeSignature.measureLength();
    }
    for (std::size_t c = 0; c < changes.size(); ++c) {
        Change& change = changes[c];
        if (change.gradual && c + 1 < changes.size() && changes[c + 1].at > change.at) {
            change.slope = (changes[c + 1].speed - change.speed) / (changes[c + 1].at - change.at);
        }
    }

    first_.reserve(song.measureCount() + 1);
    double current = speedOf(song.startTempo()); // at `from`
    double slope = 0.0;
    double from = 0.0;
    std::size_t c = 0;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        first_.push_back(segments_.size());
        segments_.push_back({.offset = 0.0,
                             .seconds = 0.0,
                             .speed = current + slope * (starts[m] - from),
                             .slope = slope});
        for (; c < changes.size() && changes[c].measure == m; ++c) {
            const Segment& before = segments_.back();
            segments_.push_back(
                {.offset = changes[c].offset,
                 .seconds = before.seconds + rampSeconds(before.speed, before.slope,
                                                         changes[c].offset - before.offset),
                 .speed = changes[c].speed,
                 .slope = changes[c].slope});
            current = changes[c].speed;
            slope = changes[c].slope;
            from = changes[c].at;
        }
        hold(m, song.fermataHolds(m));
    }
    first_.push_back(segments_.size());
}

double TempoMap::secondsInto(std::size_t m, double offset) const noexcept {
    std::size_t s = first_[m];
    while (s + 1 < first_[m + 1] && segments_[s + 1].offset < offset) {
        ++s;
    }
    const Segment& segment = segments_[s];
    return segment.seconds + rampSeconds(segment.speed, segment.slope, offset - segment.offset);
}

double TempoMap::wholesInto(std::size_t m, double seconds) const noexcept {
    const std::span<const Segment> own = segments(m);
    // The last segment that starts no later than `seconds`.
    const auto after = std::ranges::upper_bound(own, seconds, {}, &Segment::seconds);
    const Segment& segment = after == own.begin() ? own.front() : *(after - 1);
    return segment.offset + rampDistance(segment.speed, segment.slope, seconds - segment.seconds);
}

std::vector<double> TempoMap::measureStarts(const Song& song) const {
    const std::size_t count = song.measureCount();
    std::vector<double> starts(count + 1, 0.0);
    for (std::size_t m = 0; m < count; ++m) {
        const double length =
            secondsInto(m, song.measureHeader(m).timeSignature.measureLength().toDouble());
        starts[m + 1] = starts[m] + std::max(0.0, length);
    }
    return starts;
}

void TempoMap::hold(std::size_t m, const std::vector<FermataHold>& holds) {
    if (holds.empty()) {
        return;
    }
    const std::vector<Segment> written(segments_.begin() + static_cast<std::ptrdiff_t>(first_[m]),
                                       segments_.end());
    std::vector<double> cuts;
    for (const Segment& segment : written) {
        cuts.push_back(segment.offset);
    }
    for (const FermataHold& held : holds) {
        cuts.push_back(held.start.toDouble());
        cuts.push_back(held.end.toDouble());
    }
    std::ranges::sort(cuts);
    cuts.erase(std::ranges::unique(cuts).begin(), cuts.end());
    segments_.resize(first_[m]);
    std::size_t s = 0; // the written segment in force
    std::size_t h = 0; // the first hold not ended
    for (const double cut : cuts) {
        while (s + 1 < written.size() && written[s + 1].offset <= cut) {
            ++s;
        }
        while (h < holds.size() && holds[h].end.toDouble() <= cut) {
            ++h;
        }
        const double stretch =
            h < holds.size() && holds[h].start.toDouble() <= cut ? holds[h].stretch : 1.0;
        const Segment& at = written[s];
        Segment next{.offset = cut,
                     .seconds = 0.0,
                     .speed = (at.speed + at.slope * (cut - at.offset)) / stretch,
                     .slope = at.slope / stretch,
                     .stretch = stretch};
        if (segments_.size() > first_[m]) {
            const Segment& before = segments_.back();
            next.seconds =
                before.seconds + rampSeconds(before.speed, before.slope, cut - before.offset);
        }
        segments_.push_back(next);
    }
}

} // namespace ghostnote::core
