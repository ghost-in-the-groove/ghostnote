// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/mix_changes.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

constexpr std::size_t kParameters = 5; // volume, pan, program, reverb send, delay send

/// Whole notes from the start of the song to places met in order: each
/// measure's length is added once, so a track's changes, in order, take one
/// walk over the measures.
class Places {
public:
    explicit Places(const Song& song) : song_(song) {}

    [[nodiscard]] Fraction at(std::size_t measure, const Fraction& offset) {
        measure = std::min(measure, song_.measureCount());
        if (measure < next_) { // back: from the start again
            next_ = 0;
            start_ = {};
        }
        for (; next_ < measure; ++next_) {
            start_ += song_.measureHeader(next_).timeSignature.measureLength();
        }
        return start_ + offset;
    }

private:
    const Song& song_;
    std::size_t next_ = 0;
    Fraction start_;
};

bool isProgram(const MixChange& change) noexcept {
    return change.parameter == MixParameter::Program;
}

bool isSend(const MixChange& change) noexcept {
    return change.parameter == MixParameter::ReverbSend ||
           change.parameter == MixParameter::DelaySend;
}

bool samePlace(const MixChange& a, const MixChange& b) noexcept {
    return a.measure == b.measure && a.offset == b.offset;
}

} // namespace

bool hasChanges(const Track& track, MixParameter parameter) noexcept {
    return std::ranges::contains(track.mixChanges(), parameter, &MixChange::parameter);
}

bool hasLevelChanges(const Track& track) noexcept {
    return std::ranges::any_of(track.mixChanges(), [](const MixChange& change) {
        return change.parameter == MixParameter::Volume || change.parameter == MixParameter::Pan;
    });
}

bool hasSendChanges(const Track& track) noexcept {
    return std::ranges::any_of(track.mixChanges(), isSend);
}

double startValue(const Track& track, MixParameter parameter) noexcept {
    switch (parameter) {
    case MixParameter::Volume:
        return track.mix().volume;
    case MixParameter::Pan:
        return track.mix().pan;
    case MixParameter::Program:
        return static_cast<double>(track.instrument().midiProgram);
    case MixParameter::ReverbSend:
        return track.sends().reverb;
    case MixParameter::DelaySend:
        return track.sends().delay;
    }
    return 0.0;
}

double mixValueAt(const Song& song, std::size_t track, MixParameter parameter, std::size_t measure,
                  const Fraction& offset) {
    const Track& of = song.track(track);
    const Fraction at = Places(song).at(measure, offset);
    Places places(song);
    double value = startValue(of, parameter);
    const MixChange* last = nullptr;
    Fraction lastAt;
    for (const MixChange& change : changesOf(of, parameter)) {
        const Fraction where = places.at(change.measure, change.offset);
        if (where > at) {
            if (last == nullptr || !last->gradual) {
                return value;
            }
            const double share = ((at - lastAt) / (where - lastAt)).toDouble();
            return last->value + ((change.value - last->value) * share);
        }
        last = &change;
        lastAt = where;
        value = change.value;
    }
    return value;
}

int programBefore(const Track& track, std::size_t measure, const Fraction& offset) noexcept {
    int program = track.instrument().midiProgram;
    for (const MixChange& change : changesOf(track, MixParameter::Program)) {
        if (change.measure > measure || (change.measure == measure && change.offset >= offset)) {
            break;
        }
        program = static_cast<int>(change.value);
    }
    return program;
}

std::vector<Fraction> writtenPlaces(const Song& song, std::span<const MixChange> changes) {
    std::vector<Fraction> places;
    places.reserve(changes.size());
    Places walk(song);
    for (const MixChange& change : changes) {
        places.push_back(walk.at(change.measure, change.offset));
    }
    return places;
}

bool sameSoundChanges(std::span<const MixChange> a, std::span<const MixChange> b) noexcept {
    return std::ranges::equal(changesOf(a, MixParameter::Program),
                              changesOf(b, MixParameter::Program));
}

std::vector<std::size_t> soundChangeMeasures(std::span<const MixChange> was,
                                             std::span<const MixChange> is) {
    std::vector<std::size_t> measures;
    const auto mark = [&measures](std::size_t m) {
        if (measures.empty() || measures.back() != m) {
            measures.push_back(m);
        }
    };
    // Both lists are in order of place, so one walk compares them.
    auto a = changesOf(was, MixParameter::Program);
    auto b = changesOf(is, MixParameter::Program);
    auto i = a.begin();
    auto j = b.begin();
    while (i != a.end() || j != b.end()) {
        if (j == b.end() || (i != a.end() && mixChangeBefore(*i, *j))) {
            mark(i->measure);
            ++i;
        } else if (i == a.end() || mixChangeBefore(*j, *i)) {
            mark(j->measure);
            ++j;
        } else {
            if (i->value != j->value) {
                mark(i->measure);
            }
            ++i;
            ++j;
        }
    }
    // A change taken away before one added can mark a measure out of order.
    std::ranges::sort(measures);
    const auto [from, to] = std::ranges::unique(measures);
    measures.erase(from, to);
    return measures;
}

SettledMix settleMixChanges(const Song& song, std::size_t track, std::span<const MixChange> read,
                            MixSettling settling) {
    const Track& of = song.track(track);
    const bool drums = of.instrument().kind == InstrumentKind::Percussion;
    SettledMix settled{
        .mix = of.mix(), .sends = of.sends(), .program = of.instrument().midiProgram};

    // In the song's measures, in order of place, the reading order kept at a place.
    std::vector<MixChange> placed;
    placed.reserve(read.size());
    for (const MixChange& change : read) {
        if (change.measure < song.measureCount() && change.offset >= Fraction(0) &&
            change.offset < song.measureHeader(change.measure).timeSignature.measureLength()) {
            placed.push_back(change);
        }
    }
    std::ranges::stable_sort(placed, [](const MixChange& a, const MixChange& b) {
        return std::tie(a.measure, a.offset) < std::tie(b.measure, b.offset);
    });

    std::array<double, kParameters> inForce{settled.mix.volume, settled.mix.pan,
                                            static_cast<double>(settled.program),
                                            settled.sends.reverb, settled.sends.delay};
    std::array<bool, kParameters> moving{}; // the last change kept is gradual
    for (auto it = placed.begin(); it != placed.end();) {
        // Of several of one parameter at one place, the last read counts; the
        // place's changes are next to each other.
        std::array<const MixChange*, kParameters> lastAtPlace{};
        const auto groupStart = it;
        for (; it != placed.end() && samePlace(*it, *groupStart); ++it) {
            const auto p = static_cast<std::size_t>(std::to_underlying(it->parameter));
            if (p < kParameters) {
                lastAtPlace[p] = &*it;
            }
        }
        const bool atStart = groupStart->measure == 0 && groupStart->offset.isZero();
        for (std::size_t p = 0; p < kParameters; ++p) {
            const MixChange* change = lastAtPlace[p];
            if (change == nullptr) {
                continue;
            }
            if (isProgram(*change)) {
                const auto program = static_cast<int>(change->value);
                if (drums) { // the kit plays whatever program a change names
                    if (!atStart && program != settled.program) {
                        settled.droppedSounds.push_back(change->measure);
                    }
                    continue;
                }
                if (atStart) {
                    settled.program = program;
                } else if (program != static_cast<int>(inForce[p])) {
                    settled.changes.push_back({.measure = change->measure,
                                               .offset = change->offset,
                                               .parameter = MixParameter::Program,
                                               .value = static_cast<double>(program)});
                }
                inForce[p] = static_cast<double>(program);
                continue;
            }
            if (atStart) {
                switch (change->parameter) {
                case MixParameter::Volume:
                    settled.mix.volume = change->value;
                    break;
                case MixParameter::Pan:
                    settled.mix.pan = change->value;
                    break;
                case MixParameter::ReverbSend:
                    settled.sends.reverb = change->value;
                    break;
                case MixParameter::DelaySend:
                    settled.sends.delay = change->value;
                    break;
                case MixParameter::Program:
                    break;
                }
                if (change->gradual) {
                    settled.changes.push_back(*change);
                }
            } else if (change->gradual || moving[p] ||
                       (settling.keepRepeatedLevels && !isSend(*change)) ||
                       change->value != inForce[p]) {
                settled.changes.push_back(*change);
            } else {
                continue; // leaves the value in force as it was
            }
            inForce[p] = change->value;
            moving[p] = change->gradual;
        }
    }
    return settled;
}

} // namespace ghostnote::core
