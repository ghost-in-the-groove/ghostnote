// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/message_context.hpp>
#include <ghostnote/chat/tools.hpp>
#include <ghostnote/steps/compact_notation.hpp>

#include "json.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <optional>
#include <utility>

namespace ghostnote::chat {
namespace {
constexpr std::size_t kMaxContext = 32768;
constexpr std::size_t kMaxMentions = 16;
constexpr std::string_view kDelimiters = " \t\r\n.,!?;:()[]{}";

std::string summary(const core::Song& song) {
    auto result = songSummary(song);
    auto append = [&](const std::string& line) {
        if (result.size() + line.size() + 1 >= 1024) {
            return false;
        }
        result += '\n';
        result += line;
        return true;
    };
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const auto& header = song.measureHeader(m);
        if ((m == 0 || header.keySignature != song.measureHeader(m - 1).keySignature) &&
            !append(std::format("key {} {}", m, header.keySignature.toString()))) {
            return result;
        }
        if (!header.section.empty() &&
            (header.section.size() > 1024 ||
             !append(std::format("section {} {}", m, json::quote(header.section))))) {
            return result;
        }
        for (const auto& change : header.tempoChanges) {
            if (!append(std::format("tempo {} at {} {} bpm beat {}{}", m, change.offset.toString(),
                                    change.tempo.bpm(), change.tempo.beatUnit().toString(),
                                    change.gradual ? " gradual" : ""))) {
                return result;
            }
        }
    }
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const auto& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const auto& staff = track.staff(s);
            if (staff.tuning() &&
                !append(std::format("tuning {} {} capo {}", steps::staffName(t, s),
                                    staff.tuning()->toString(), staff.capo()))) {
                return result;
            }
        }
    }
    return result;
}

struct Passage {
    std::size_t first;
    std::size_t last;
};

std::optional<Passage> measures(std::string_view name, std::size_t count) {
    if (!name.starts_with('m')) {
        return {};
    }
    name.remove_prefix(1);
    auto number = [count](std::string_view token) -> std::size_t {
        std::size_t value = 0;
        const auto* end = token.data() + token.size();
        const auto [last, ec] = std::from_chars(token.data(), end, value);
        return (last == end && ec == std::errc{} && value <= count) ? value : 0;
    };
    const auto dash = name.find('-');
    const auto first = number(name.substr(0, dash));
    const auto last = dash == name.npos ? first : number(name.substr(dash + 1));
    if (first == 0 || last < first) {
        return {};
    }
    return Passage{first - 1, last - 1};
}

struct References {
    std::vector<std::string> names;
    std::vector<std::size_t> tracks;
    std::vector<Passage> ranges;
};

References resolve(const core::Song& song, std::string_view prompt) {
    References refs;
    std::size_t seen = 0;
    for (auto pos = prompt.find('@'); pos != prompt.npos && seen < kMaxMentions;
         pos = prompt.find('@', pos + 1)) {
        if (pos && !kDelimiters.contains(prompt[pos - 1])) {
            continue;
        }
        ++seen;
        const auto rest = prompt.substr(pos + 1);
        std::string_view name;
        if (rest.starts_with('"')) {
            const auto end = rest.find('"', 1);
            if (end == rest.npos) {
                break;
            }
            name = rest.substr(1, end - 1);
        } else {
            name = rest.substr(0, rest.find_first_of(kDelimiters));
        }
        if (name.empty() || name.size() > 256) {
            continue;
        }
        const auto token = prompt.substr(pos, 1 + name.size() + (rest.starts_with('"') ? 2 : 0));
        pos += token.size() - 1;
        if (std::ranges::contains(refs.names, token)) {
            continue;
        }
        if (const auto range = measures(name, song.measureCount())) {
            refs.ranges.push_back(*range);
            refs.names.emplace_back(token);
            continue;
        }
        std::size_t track = 0;
        while (track < song.trackCount() && song.track(track).name() != name) {
            ++track;
        }
        if (track < song.trackCount()) {
            refs.tracks.push_back(track);
            refs.names.emplace_back(token);
            continue;
        }
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            if (song.measureHeader(m).section == name) {
                auto end = m + 1;
                while (end < song.measureCount() && song.measureHeader(end).section.empty()) {
                    ++end;
                }
                refs.ranges.push_back({m, end - 1});
                refs.names.emplace_back(token);
                break;
            }
        }
    }
    return refs;
}

// Avoid materialising thousands of measures just to keep the first 32 KiB.
void appendMeasures(std::string& result, const core::Song& song, References& refs) {
    if (!song.measureCount() || !song.trackCount()) {
        return;
    }
    if (refs.ranges.empty()) {
        refs.ranges.push_back({0, song.measureCount() - 1});
    }
    bool firstBlock = true;
    for (const auto& range : refs.ranges) {
        for (auto m = range.first; m <= range.last;) {
            const auto tracks = refs.tracks.empty() ? song.trackCount() : refs.tracks.size();
            const auto last = std::min(range.last, m + 128 / tracks);
            for (const auto& line : steps::readLines(song, {m, last, refs.tracks})) {
                if (!firstBlock && line.starts_with("tuning ")) {
                    continue;
                }
                const auto quoted =
                    line.starts_with("section ") ? json::quote(line) : std::string{};
                const auto& data = quoted.empty() ? line : quoted;
                if (result.size() + data.size() + 5 > kMaxContext) {
                    result += "\n...";
                    return;
                }
                result += '\n';
                result += data;
            }
            firstBlock = false;
            m = last + 1;
        }
    }
}
} // namespace

std::string MessageContext::compose(const Host& host, std::string_view prompt, int scope) {
    previous_ = summary_;
    if (scope < 1 || scope > 3) {
        return {};
    }
    auto result = contextHeader(host);
    auto current = summary(host.song());
    if (current != summary_) {
        result += '\n';
        result += current;
    }
    auto refs = resolve(host.song(), prompt);
    if (scope > 1 || !refs.names.empty()) {
        if (scope > 1) {
            refs.ranges.clear();
        }
        if (scope == 3) {
            refs.tracks.clear();
        } else if (scope == 2 || refs.tracks.empty()) {
            const auto track = host.stepState().session.caret().track;
            if (track < host.song().trackCount() && !std::ranges::contains(refs.tracks, track)) {
                refs.tracks.push_back(track);
            }
        }
        appendMeasures(result, host.song(), refs);
    }
    summary_ = std::move(current);
    return result;
}

std::string MessageContext::preview(const Host& host, std::string_view prompt, int scope) const {
    auto copy = *this;
    return copy.compose(host, prompt, scope);
}

std::vector<std::string> MessageContext::mentions(const Host& host, std::string_view prompt) const {
    return resolve(host.song(), prompt).names;
}

std::vector<std::string> MessageContext::suggestions(const Host& host,
                                                     std::string_view prefix) const {
    std::vector<std::string> results;
    const auto& song = host.song();
    auto offer = [&](std::string_view name) {
        if (name.empty() || name.size() > 256 || name.find_first_of("\"\r\n") != name.npos) {
            return;
        }
        auto item = name.find_first_of(kDelimiters) == name.npos ? "@" + std::string(name)
                                                                 : "@\"" + std::string(name) + "\"";
        if (item.starts_with(prefix) && !std::ranges::contains(results, item)) {
            results.push_back(std::move(item));
        }
    };
    if (song.measureCount()) {
        offer(std::format("m{}", host.stepState().session.caret().measure + 1));
    }
    for (std::size_t t = 0; t < song.trackCount() && results.size() < kMaxMentions; ++t) {
        offer(song.track(t).name());
    }
    for (std::size_t m = 0; m < song.measureCount() && results.size() < kMaxMentions; ++m) {
        offer(song.measureHeader(m).section);
    }
    return results;
}

void MessageContext::rollback() {
    summary_ = previous_;
}
void MessageContext::reset() {
    previous_.clear();
    summary_.clear();
}
} // namespace ghostnote::chat
