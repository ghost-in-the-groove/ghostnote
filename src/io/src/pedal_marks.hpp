// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal: the sustain pedal an importer reads, put on the beats that can hold
// it (ADR-0092). One rule for every importer.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::io::detail {

/// The pedal down in a measure, from `down` to `up` whole notes into it.
/// `goesOn`: it was pressed in a measure before.
struct PedalPress {
    core::Fraction down{};
    core::Fraction up{};
    bool goesOn = false;
};

/// A voice of the measure and where its beats meet: 0 and the end of each.
struct PedalVoice {
    explicit PedalVoice(core::Voice& of) : voice(&of), bounds(1) {
        bounds.reserve(of.beats.size() + 1);
        for (const core::Beat& beat : of.beats) {
            bounds.push_back(bounds.back() + beat.duration.length());
        }
    }

    /// The last bound at or before `at`, which is not negative.
    [[nodiscard]] const core::Fraction& before(const core::Fraction& at) const {
        return *std::prev(std::ranges::upper_bound(bounds, at));
    }

    core::Voice* voice;
    std::vector<core::Fraction> bounds;
};

/// Where the beats can hold presses each changed straight into the next: the
/// beats wholly from `down` to `up`, a change on those at each of `changes`.
struct PedalFit {
    core::Fraction down{};
    core::Fraction up{};
    std::vector<core::Fraction> changes{};
    bool lifts = true;     // the pedal comes up, and is changed, where the file says
    bool exact = true;     // and goes down there
    bool toTheEnd = false; // it stays down to the end of the measure

    friend bool operator==(const PedalFit&, const PedalFit&) = default;
};

/// Whether the beats of `voices` wholly from `from` to `to` leave no gap there.
inline bool coversPedal(std::span<const PedalVoice> voices, const core::Fraction& from,
                        const core::Fraction& to) {
    core::Fraction covered = from;
    for (bool grew = true; grew && covered < to;) {
        grew = false;
        for (const PedalVoice& voice : voices) {
            const auto first = std::ranges::lower_bound(voice.bounds, from);
            if (first != voice.bounds.end() && *first <= covered && voice.before(to) > covered) {
                covered = voice.before(to);
                grew = true;
            }
        }
    }
    return covered >= to;
}

/// The nearest that `voices` hold of `run`: the pedal comes up where a beat
/// ends, there or as soon after as one does, and goes down where one starts,
/// there or as late before. Nothing when no beat sounds under it.
inline std::optional<PedalFit> fitPedal(std::span<const PedalVoice> voices,
                                        std::span<const PedalPress> run) {
    core::Fraction end;
    for (const PedalVoice& voice : voices) {
        end = std::max(end, voice.bounds.back());
    }
    const core::Fraction& down = run.front().down;
    const core::Fraction lift = std::min(run.back().up, end);
    if (down >= lift) {
        return std::nullopt;
    }
    PedalFit fit{.up = end};
    std::vector<core::Fraction> starts;
    for (const PedalVoice& voice : voices) {
        if (const auto up = std::ranges::lower_bound(voice.bounds, lift);
            up != voice.bounds.end()) {
            fit.up = std::min(fit.up, *up);
        }
        starts.push_back(voice.before(down));
    }
    // The voice with a beat ending at `up` covers it from its own start.
    std::ranges::sort(starts, std::greater<>{});
    fit.down = *std::ranges::find_if(starts, [&](const core::Fraction& start) {
        return start < fit.up && coversPedal(voices, start, fit.up);
    });
    fit.lifts = fit.up == lift;
    for (const PedalPress& press : run.subspan(1)) {
        if (press.down >= lift) {
            break;
        }
        core::Fraction change = fit.changes.empty() ? fit.down : fit.changes.back();
        for (const PedalVoice& voice : voices) {
            const auto next = std::ranges::upper_bound(voice.bounds, press.down);
            if (next != voice.bounds.end() && *next <= fit.up) {
                change = std::max(change, *std::prev(next));
            }
        }
        fit.changes.push_back(change);
        fit.lifts = fit.lifts && change == press.down;
    }
    fit.exact = fit.lifts && fit.down == down;
    fit.toTheEnd = fit.up == end;
    return fit;
}

struct MarkedPedal {
    bool asWritten = true; // each note under it stops where the file has it
    bool held = false;     // it is down at the end of the measure
};

/// Puts `presses`, in order and apart, on the beats of a measure of a track
/// under the sustain pedal (ADR-0092). Every beat a press holds from its start
/// to its end takes the mark, so that the pedal the model joins from them lasts
/// what the file says; a longer beat under it stays out. The beats are those of
/// the first of `staves` with any, or of all of them when that one cannot hold
/// the press as it is. `held`: the measure before ended with the pedal down.
/// Times nearer than `tolerance` to where a beat starts or ends are there.
inline MarkedPedal markPedalPresses(std::span<core::Measure* const> staves,
                                    std::vector<PedalPress> presses, bool held,
                                    const core::Fraction& tolerance = {}) {
    std::vector<PedalVoice> all;
    std::size_t own = 0;
    for (core::Measure* const staff : staves) {
        for (core::Voice& voice : staff->voices) {
            if (!voice.beats.empty()) {
                all.emplace_back(voice);
            }
        }
        own = own == 0 ? all.size() : own;
    }
    const auto settle = [&](core::Fraction& at) {
        core::Fraction nearest = at;
        core::Fraction distance = tolerance;
        const auto consider = [&](const core::Fraction& bound) {
            const core::Fraction away = bound < at ? at - bound : bound - at;
            if (away < distance) {
                distance = away;
                nearest = bound;
            }
        };
        for (const PedalVoice& voice : all) {
            const auto next = std::ranges::upper_bound(voice.bounds, at);
            consider(*std::prev(next));
            if (next != voice.bounds.end()) {
                consider(*next);
            }
        }
        at = nearest;
    };
    for (PedalPress& press : presses) {
        settle(press.down);
        settle(press.up);
    }

    MarkedPedal marked;
    std::optional<PedalFit> last;
    for (std::size_t first = 0; first < presses.size();) {
        std::size_t next = first + 1;
        while (next < presses.size() && presses[next].down == presses[next - 1].up) {
            ++next;
        }
        const auto run = std::span<const PedalPress>(presses).subspan(first, next - first);
        first = next;
        auto voices = std::span<const PedalVoice>(all).first(own);
        std::optional<PedalFit> fit = fitPedal(voices, run);
        if (!fit || !fit->exact) {
            if (std::optional<PedalFit> wider = fitPedal(all, run); wider != fit) {
                fit = std::move(wider);
                voices = all;
            }
        }
        if (!fit) {
            continue; // no beat to hold it
        }
        // Pressed again right where it was down: changed there.
        const bool wasDown = (held && fit->down.isZero()) ||
                             (last && last->down < fit->down && last->up >= fit->down);
        const bool changesFirst =
            wasDown && (!run.front().goesOn || std::ranges::binary_search(fit->changes, fit->down));
        for (const PedalVoice& voice : voices) {
            const auto from = std::ranges::lower_bound(voice.bounds, fit->down);
            for (auto i = static_cast<std::size_t>(from - voice.bounds.begin());
                 i + 1 < voice.bounds.size() && voice.bounds[i + 1] <= fit->up; ++i) {
                core::Pedal& pedal = voice.voice->beats[i].effects.pedal;
                const core::Fraction& start = voice.bounds[i];
                if (start == fit->down ? changesFirst
                                       : std::ranges::binary_search(fit->changes, start)) {
                    pedal = core::Pedal::Change;
                } else if (pedal == core::Pedal::None) {
                    pedal = core::Pedal::Down;
                }
            }
        }
        // Down before the file has it, it holds what ended in between.
        const core::Fraction& down = run.front().down;
        const bool holdsEnded = std::ranges::any_of(all, [&](const PedalVoice& voice) {
            for (std::size_t i = 0; i + 1 < voice.bounds.size() && voice.bounds[i + 1] <= down;
                 ++i) {
                if (voice.bounds[i + 1] > fit->down && !voice.voice->beats[i].isRest()) {
                    return true;
                }
            }
            return false;
        });
        marked.asWritten = marked.asWritten && fit->lifts && !holdsEnded;
        marked.held = fit->toTheEnd;
        last = std::move(fit);
    }
    return marked;
}

} // namespace ghostnote::io::detail
