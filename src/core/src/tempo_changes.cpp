// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo_changes.hpp>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace ghostnote::core {

namespace {

bool samePlace(const ReadTempo& a, const ReadTempo& b) {
    return a.measure == b.measure && a.offset == b.offset;
}

} // namespace

SettledTempos settleTempoChanges(const Song& song, std::span<const ReadTempo> read) {
    SettledTempos settled{.start = song.startTempo()};

    // The very start, and places in the song's measures, in order of place;
    // the reading order kept at a place.
    std::vector<ReadTempo> placed;
    placed.reserve(read.size());
    for (const ReadTempo& change : read) {
        const bool atStart = change.measure == 0 && change.offset.isZero();
        if (atStart ||
            (change.measure < song.measureCount() && change.offset >= Fraction(0) &&
             change.offset < song.measureHeader(change.measure).timeSignature.measureLength())) {
            placed.push_back(change);
        }
    }
    std::ranges::stable_sort(placed, [](const ReadTempo& a, const ReadTempo& b) {
        return std::tie(a.measure, a.offset) < std::tie(b.measure, b.offset);
    });

    Tempo inForce = settled.start;
    for (auto it = placed.begin(); it != placed.end();) {
        // Of several at one place, the last tempo read counts; the change is
        // gradual when any read there is. A tempo that is no speed is not read.
        const auto groupStart = it;
        std::optional<Tempo> tempo;
        bool gradual = false;
        bool any = false;
        for (; it != placed.end() && samePlace(*it, *groupStart); ++it) {
            if (it->bpm) {
                const double bpm = *it->bpm;
                if (!std::isfinite(bpm) || bpm <= 0.0) {
                    settled.dropped.push_back(it->measure);
                    continue;
                }
                if (bpm < Tempo::kMinBpm || bpm > Tempo::kMaxBpm) {
                    settled.clamped.push_back(it->measure);
                }
                tempo = Tempo(std::clamp(bpm, Tempo::kMinBpm, Tempo::kMaxBpm), it->beatUnit);
            }
            gradual = gradual || it->gradual;
            any = true;
        }
        if (!any) {
            continue;
        }
        const TempoChange change{
            .offset = groupStart->offset, .tempo = tempo.value_or(inForce), .gradual = gradual};
        inForce = change.tempo;
        if (groupStart->measure == 0 && groupStart->offset.isZero()) {
            settled.start = change.tempo;
            if (!gradual || song.measureCount() == 0) {
                continue; // a gradual start is a change at the start as well
            }
        }
        settled.changes.push_back({.measure = groupStart->measure, .change = change});
    }
    return settled;
}

} // namespace ghostnote::core
