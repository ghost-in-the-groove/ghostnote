// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_preview.hpp"

#include "chat_host.hpp"

#include <algorithm>
#include <exception>
#include <iterator>
#include <string_view>

namespace ghostnote::app {
namespace {

// Only note entry and navigation. Never resolve a file, another document,
// the system clipboard or an arbitrary tool while waiting for permission.
bool noteStep(std::string_view step) {
    constexpr std::string_view verbs[]{"write",       "note",        "roll-add", "roll-move",
                                       "roll-length", "roll-remove", "caret",    "duration",
                                       "fret",        "pitch",       "rest",     "right",
                                       "left",        "voice",       "delete"};
    return std::ranges::find(verbs, step.substr(0, step.find(' '))) != std::end(verbs);
}

QVariantList notes(const core::Song& song, const core::Staff& staff, std::size_t first,
                   std::size_t end) {
    QVariantList result;
    const auto start = song.secondsAt(first);
    for (auto m = first; m < end; ++m) {
        for (const auto& voice : staff.measure(m).voices) {
            core::Fraction offset;
            for (const auto& beat : voice.beats) {
                const auto next = offset + beat.duration.length();
                const auto from = song.secondsAt(m, offset) - start;
                const auto to = song.secondsAt(m, next) - start;
                for (const auto& note : beat.notes) {
                    result.append(
                        QVariantMap{{"key", note.pitch.midiNumber()}, {"from", from}, {"to", to}});
                    if (result.size() == 256) {
                        return result;
                    }
                }
                offset = next;
            }
        }
    }
    return result;
}

QVariantMap compare(const core::Song& before, const core::Song& after) {
    if (before.measureCount() != after.measureCount() ||
        before.trackCount() != after.trackCount()) {
        return {};
    }
    for (std::size_t t = 0; t < after.trackCount(); ++t) {
        const auto& track = after.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const auto& a = before.track(t).staff(s);
            const auto& b = track.staff(s);
            for (std::size_t m = 0; m < after.measureCount(); ++m) {
                if (&a.measure(m) == &b.measure(m) || a.measure(m) == b.measure(m)) {
                    continue;
                }
                auto end = m + 1;
                while (end < after.measureCount() && end < m + 4 &&
                       a.measure(end) != b.measure(end)) {
                    ++end;
                }
                QVariantList bars;
                for (auto i = m; i < end; ++i) {
                    bars.append(after.secondsAt(i) - after.secondsAt(m));
                }
                return {{"track", QString::fromStdString(track.name())},
                        {"first", static_cast<int>(m + 1)},
                        {"bars", bars},
                        {"seconds", after.secondsAt(end) - after.secondsAt(m)},
                        {"tempo", after.tempoAt(m).bpm()},
                        {"original", notes(before, a, m, end)},
                        {"proposal", notes(after, b, m, end)}};
            }
        }
    }
    return {};
}
} // namespace

QVariantMap chatPreview(const ChatHost& host, std::span<const std::string> lines) {
    if (lines.empty() || lines.size() > 64) {
        return {};
    }
    std::size_t bytes = 0;
    for (const auto& line : lines) {
        bytes += line.size();
        if (bytes > 8192 || !noteStep(line)) {
            return {};
        }
    }
    try {
        const auto& original = host.song();
        core::Document scratch(original);
        auto state = host.stepState();
        for (const auto& line : lines) {
            steps::runStep(scratch, line, state);
        }
        return compare(original, scratch.song());
    } catch (const std::exception&) {
        // The real tool reports any error if the player approves it.
        return {};
    }
}
} // namespace ghostnote::app
