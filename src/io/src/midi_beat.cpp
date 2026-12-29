// SPDX-License-Identifier: AGPL-3.0-or-later
#include "midi_beat.hpp"

#include <ghostnote/core/percussion.hpp>

#include "midi_shared.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {

namespace {

// Notes struck together, and how hard their bass drum and their snare are.
struct Attack {
    double tick = 0;
    double kick = 0;
    double snare = 0;
    bool crash = false;
};

// A grid of `steps` to the beat: 4 for sixteenths, 3 for triplets.
struct Beat {
    double step = 0;  // ticks
    double first = 0; // the tick of a step
    int steps = 4;
};

constexpr std::size_t kFewestAttacks = 16;
constexpr double kSlowest = 50.0; // beats a minute looked for
constexpr double kFastest = 210.0;
constexpr double kUsual = 100.0;     // the likeliest, two tempos an octave apart being alike
constexpr double kTogether = 0.02;   // seconds between the notes of one attack
constexpr double kOnGrid = 0.6;      // how much of the attacks a grid must hold (steadiness())
constexpr double kFits = 0.9;        // the least score of a beat worth taking
constexpr double kFileFits = 0.7;    // of the best score, enough to keep the file's own beat
constexpr double kLoosest = 0.2;     // of a step: how far from it the attacks may be
constexpr std::size_t kWindow = 256; // attacks looked at for the tempo, the rest for its detail
constexpr double kWindowSeconds = 120.0;
constexpr int kLeastDivision = 24; // ticks a quarter that tell a hand from a grid

// What the file says of its own beat, or nullopt when it says too much (changes
// of tempo or meter follow a player already) or counts in dotted beats.
struct Said {
    double bpm = 120.0;
    int beats = 4; // quarter notes in a measure
};

std::optional<Said> readSaid(const MidiFile& file) {
    Said said;
    for (const MidiTrack& track : file.tracks) {
        for (const MidiEvent& event : track.events) {
            if (event.status != kMetaEvent) {
                continue;
            }
            const auto byteAt = [&event](std::size_t i) {
                return static_cast<int>(static_cast<std::uint8_t>(event.payload[i]));
            };
            if (event.type == kMetaTempo && event.payload.size() >= 3) {
                const int micros = (byteAt(0) << 16) | (byteAt(1) << 8) | byteAt(2);
                if (event.tick != 0 || micros == 0) {
                    return std::nullopt;
                }
                said.bpm = 60e6 / micros;
            } else if (event.type == kMetaTimeSignature && event.payload.size() >= 2) {
                // shortcut: only meters counted in quarter notes, extend to 6/8
                // when a performance written in it comes up.
                if (event.tick != 0 || byteAt(1) != 2 || byteAt(0) == 0 || byteAt(0) > 12) {
                    return std::nullopt;
                }
                said.beats = byteAt(0);
            }
        }
    }
    return said;
}

std::vector<Attack> attacksOf(const MidiFile& file, double together) {
    struct Struck {
        std::int64_t tick;
        int key;      // 0 off the drums
        double force; // of its loudness: ghost notes count little
    };
    std::vector<Struck> struck;
    for (const MidiTrack& track : file.tracks) {
        for (const MidiEvent& event : track.events) {
            if (event.isChannelMessage() && event.kind() == kNoteOn && event.data[1] > 0) {
                const double force = event.data[1] / 127.0;
                struck.push_back({.tick = event.tick,
                                  .key = event.channel() == kPercussionChannel ? event.data[0] : 0,
                                  .force = force * force});
            }
        }
    }
    std::ranges::stable_sort(struck, {}, &Struck::tick);
    std::vector<Attack> attacks;
    for (std::size_t i = 0; i < struck.size();) {
        Attack attack;
        double sum = 0;
        const std::size_t first = i;
        for (; i < struck.size() &&
               static_cast<double>(struck[i].tick - struck[first].tick) <= together;
             ++i) {
            sum += static_cast<double>(struck[i].tick - struck[first].tick);
            switch (core::drumSound(struck[i].key).group) {
            case core::DrumGroup::Kick:
                attack.kick = std::max(attack.kick, struck[i].force);
                break;
            case core::DrumGroup::Snare:
                attack.snare = std::max(attack.snare, struck[i].force);
                break;
            case core::DrumGroup::Crashes:
                attack.crash = true;
                break;
            default:
                break;
            }
        }
        attack.tick =
            static_cast<double>(struck[first].tick) + (sum / static_cast<double>(i - first));
        attacks.push_back(attack);
    }
    return attacks;
}

// Whether the notes were written on a grid and not played.
bool written(std::span<const Attack> attacks, int division) {
    constexpr std::array kGrids{32, 24, 14, 10, 9};
    constexpr double kLeastStep = 8.0; // a finer grid is near any tick
    const double near = division >= 480 ? 1.0 : 0.5;
    const auto on = std::ranges::count_if(attacks, [&](const Attack& attack) {
        return std::ranges::any_of(kGrids, [&](int grid) {
            while (static_cast<double>(division) / grid < kLeastStep && grid % 2 == 0) {
                grid /= 2;
            }
            const double step = static_cast<double>(division) / grid;
            return step >= kLeastStep &&
                   std::abs(attack.tick - (std::round(attack.tick / step) * step)) <= near;
        });
    });
    return static_cast<std::size_t>(on) * 10 >= attacks.size() * 9;
}

// Around a circle that `perTick` turns each tick, the mean place of the attacks:
// its length is 1 when all fall on one step and near 0 when they fall anywhere.
std::complex<double> steadiness(std::span<const Attack> attacks, double perTick) {
    std::complex<double> sum;
    for (const Attack& attack : attacks) {
        sum += std::polar(1.0, 2 * std::numbers::pi * perTick * (attack.tick - attacks[0].tick));
    }
    return sum / static_cast<double>(attacks.size());
}

// How well the attacks fit `perTick` beats a tick, `bpm` a minute: on its
// sixteenths or triplets, better on the beat and its half, and best with the bass
// drum and the snare taking turns on the beats.
double scoreOf(std::span<const Attack> attacks, bool backbeat, double perTick, double bpm) {
    std::array<std::complex<double>, 4> parts{}; // the beat in 1, 2, 3 and 4
    std::complex<double> turns;
    double force = 0;
    for (const Attack& attack : attacks) {
        const auto half =
            std::polar(1.0, std::numbers::pi * perTick * (attack.tick - attacks[0].tick));
        const auto beat = half * half;
        auto place = beat;
        for (auto& part : parts) {
            part += place;
            place *= beat;
        }
        turns += (attack.kick - attack.snare) * half;
        force += std::abs(attack.kick - attack.snare);
    }
    const auto count = static_cast<double>(attacks.size());
    const double grid = std::max(std::abs(parts[2]), std::abs(parts[3])) / count;
    if (grid < kOnGrid) {
        return 0;
    }
    const double octaves = std::log2(bpm / kUsual) / 0.9;
    return grid *
           (1 + ((std::abs(parts[0]) + std::abs(parts[1])) / (2 * count)) +
            (backbeat && force > 0 ? 4 * std::abs(turns) / force : 0)) *
           std::exp(-0.5 * octaves * octaves);
}

// The straight line of the attacks over the steps nearest to them, with more of
// them at each turn: an error too small to matter in the first ones would be
// whole steps by the end of a song.
void refine(Beat& beat, std::span<const Attack> attacks, std::size_t from) {
    for (std::size_t count = from;; count = std::min(count * 2, attacks.size())) {
        double steps = 0;
        double ticks = 0;
        for (const Attack& attack : attacks.first(count)) {
            steps += std::round((attack.tick - beat.first) / beat.step);
            ticks += attack.tick;
        }
        steps /= static_cast<double>(count);
        ticks /= static_cast<double>(count);
        double across = 0;
        double along = 0;
        for (const Attack& attack : attacks.first(count)) {
            const double step = std::round((attack.tick - beat.first) / beat.step) - steps;
            across += step * (attack.tick - ticks);
            along += step * step;
        }
        if (along > 0 && across > 0) {
            beat.step = across / along;
            beat.first = ticks - (steps * beat.step);
        }
        if (count == attacks.size()) {
            return;
        }
    }
}

// The beat the attacks were played on, or nullopt when they follow the file's or
// none that is steady.
// shortcut: one tempo for the whole file, follow it measure by measure when
// recordings that speed up have to be read.
std::optional<Beat> playedBeat(std::span<const Attack> attacks, const Said& said, int division) {
    // The tempo comes from the first attacks, up to a long silence.
    std::size_t window = std::min(attacks.size(), kWindow);
    const double longest = kWindowSeconds * said.bpm / 60 * division;
    while (attacks[window - 1].tick - attacks[0].tick > longest) {
        --window;
    }
    if (window < kFewestAttacks) {
        return std::nullopt;
    }
    const auto heard = attacks.first(window);
    const bool backbeat =
        std::ranges::count_if(
            heard, [](const Attack& attack) { return attack.kick > attack.snare; }) >= 3 &&
        std::ranges::count_if(heard,
                              [](const Attack& attack) { return attack.snare > attack.kick; }) >= 3;

    const double perBpm = 1.0 / (said.bpm * division); // beats a tick, for each beat a minute
    const double finest = 1.0 / (16 * (heard.back().tick - heard.front().tick) * perBpm);
    double bpm = 0;
    double best = 0;
    for (double tried = kSlowest; tried <= kFastest; tried += finest) {
        if (const double score = scoreOf(heard, backbeat, tried * perBpm, tried); score > best) {
            best = score;
            bpm = tried;
        }
    }
    const double beatTicks = division;
    const bool keeps = backbeat
                           ? scoreOf(heard, backbeat, 1 / beatTicks, said.bpm) >= kFileFits * best
                           : std::max(std::abs(steadiness(heard, 3 / beatTicks)),
                                      std::abs(steadiness(heard, 4 / beatTicks))) >= 0.5;
    if (!keeps && best < kFits) {
        return std::nullopt;
    }
    const double perTick = keeps ? 1 / beatTicks : bpm * perBpm;
    const auto triplets = steadiness(heard, 3 * perTick);
    const auto sixteenths = steadiness(heard, 4 * perTick);
    Beat beat{.steps = std::abs(triplets) > std::abs(sixteenths) ? 3 : 4};
    beat.step = 1 / (perTick * beat.steps);
    const auto place = beat.steps == 3 ? triplets : sixteenths;
    beat.first = attacks[0].tick + (std::arg(place) / (2 * std::numbers::pi) * beat.step);
    if (keeps) {
        // On the file's tempo, but maybe not on its beat: a start cut late.
        const double off = std::remainder(beat.first, beat.step);
        if (std::abs(place) < kOnGrid || std::abs(off) <= beat.step / 4) {
            return std::nullopt;
        }
        return beat;
    }
    refine(beat, attacks, window);
    double squares = 0;
    for (const Attack& attack : attacks) {
        const double off = std::remainder(attack.tick - beat.first, beat.step);
        squares += off * off;
    }
    if (std::sqrt(squares / static_cast<double>(attacks.size())) > kLoosest * beat.step) {
        return std::nullopt;
    }
    return beat;
}

// The tick where the measures start: that of the steps up to a measure before
// the first attack which has most of them on a beat, the bass drum on the odd
// ones, the snare on the even ones and the crashes on the first; the first
// attack's own when nothing tells.
double measureStart(std::span<const Attack> attacks, const Beat& beat, int beats) {
    const std::int64_t measure = std::int64_t{beat.steps} * beats;
    const auto stepOf = [&beat](const Attack& attack) {
        return std::llround((attack.tick - beat.first) / beat.step);
    };
    std::int64_t start = 0;
    double best = -1;
    for (std::int64_t before = 0; before < measure; ++before) {
        const std::int64_t tried = stepOf(attacks[0]) - before;
        double score = -0.01 * static_cast<double>(before);
        for (const Attack& attack : attacks) {
            const std::int64_t at = (stepOf(attack) - tried) % measure;
            if (at % beat.steps != 0) {
                score += at * 2 % beat.steps == 0 ? 0.25 : 0.0;
                continue;
            }
            const bool odd = at / beat.steps % 2 == 0;
            score +=
                0.5 + (attack.kick > 0 && odd ? 1.0 : 0.0) + (attack.snare > 0 && !odd ? 1.0 : 0.0);
            if (at == 0) {
                score += (attack.kick > 0 ? 1.0 : 0.0) + (attack.crash ? 2.0 : 0.0);
            }
        }
        if (score > best) {
            best = score;
            start = tried;
        }
    }
    // The measures before it that the file has room for are silence it keeps.
    const double tick = beat.first + (static_cast<double>(start) * beat.step);
    const double length = static_cast<double>(measure) * beat.step;
    return tick - (std::max(0.0, std::floor(tick / length)) * length);
}

} // namespace

void followPlayedBeat(MidiFile& file, Warnings& warnings) {
    const std::optional<Said> said = readSaid(file);
    if (!said || file.division < kLeastDivision) {
        return;
    }
    const std::vector<Attack> attacks = attacksOf(file, kTogether * file.division * said->bpm / 60);
    if (attacks.size() < kFewestAttacks || written(attacks, file.division)) {
        return;
    }
    const std::optional<Beat> beat = playedBeat(attacks, *said, file.division);
    if (!beat) {
        return;
    }
    const double start = measureStart(attacks, *beat, said->beats);
    const double quarter = beat->step * beat->steps;
    double bpm = said->bpm * file.division / quarter;
    if (std::abs(bpm - std::round(bpm)) < 0.1) {
        bpm = std::round(bpm); // what was meant: over a song, less than the hand strays
    }
    const int division = std::max(file.division, 960); // its ticks no longer are the notes' own
    const auto moved = [&](std::int64_t tick) {
        return std::max<std::int64_t>(
            0, std::llround((static_cast<double>(tick) - start) / quarter * division));
    };
    for (MidiTrack& track : file.tracks) {
        std::erase_if(track.events, [](const MidiEvent& event) {
            return event.status == kMetaEvent && event.type == kMetaTempo;
        });
        for (MidiEvent& event : track.events) {
            event.tick = moved(event.tick);
        }
        track.end = moved(track.end);
    }
    file.division = division;
    const auto micros = static_cast<std::uint32_t>(microsecondsFromBpm(bpm));
    std::string payload;
    for (const int shift : {16, 8, 0}) {
        payload.push_back(static_cast<char>((micros >> shift) & 0xFFU));
    }
    auto& conductor = file.tracks.front().events;
    conductor.insert(
        conductor.begin(),
        MidiEvent{.status = kMetaEvent, .type = kMetaTempo, .payload = std::move(payload)});
    warnings.addWith("", "measures laid on the beat the notes were played on: {} bpm",
                     {std::format("{}", std::round(bpm * 100) / 100)});
}

} // namespace ghostnote::io::detail
