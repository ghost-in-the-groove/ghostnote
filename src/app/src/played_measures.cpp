// SPDX-License-Identifier: AGPL-3.0-or-later
#include "played_measures.hpp"

#include <ghostnote/core/song.hpp>

#include <QString>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

// How close to a measure's start a time counts as that measure.
constexpr double kEarly = 1e-3;
// How far into a measure a step back returns to its start, not the one before.
constexpr double kStepBack = 0.05;

} // namespace

PlayedMeasures::PlayedMeasures(std::vector<audio::PlayedMeasure> measures)
    : measures_(std::make_shared<const std::vector<audio::PlayedMeasure>>(std::move(measures))) {}

std::span<const audio::PlayedMeasure> PlayedMeasures::line() const {
    if (!measures_) {
        return {};
    }
    return *measures_;
}

int PlayedMeasures::count() const {
    return static_cast<int>(line().size());
}

bool PlayedMeasures::holds(std::span<const audio::PlayedMeasure> measures) const {
    return std::ranges::equal(line(), measures);
}

int PlayedMeasures::onLine(int playedMeasure) const {
    return std::clamp(playedMeasure, 0, count() - 1);
}

int PlayedMeasures::playedMeasureAt(double seconds) const {
    if (line().empty()) {
        return -1;
    }
    const auto after =
        std::ranges::upper_bound(line(), seconds + kEarly, {}, &audio::PlayedMeasure::start);
    return onLine(static_cast<int>(std::distance(line().begin(), after)) - 1);
}

double PlayedMeasures::startOf(int playedMeasure) const {
    return line().empty() ? 0.0 : line()[static_cast<std::size_t>(onLine(playedMeasure))].start;
}

double PlayedMeasures::endOf(int playedMeasure) const {
    return line().empty() ? 0.0 : line()[static_cast<std::size_t>(onLine(playedMeasure))].end;
}

int PlayedMeasures::writtenMeasureOf(int playedMeasure) const {
    if (playedMeasure < 0 || playedMeasure >= count()) {
        return -1;
    }
    return static_cast<int>(line()[static_cast<std::size_t>(playedMeasure)].measure);
}

QVariantList PlayedMeasures::playedMeasuresIn(double from, double to) const {
    const int first = playedMeasureAt(from);
    if (first < 0) {
        return {};
    }
    // The last that starts before the loop ends.
    const auto past =
        std::ranges::lower_bound(line(), to - kEarly, {}, &audio::PlayedMeasure::start);
    const int last = std::max(first, static_cast<int>(std::distance(line().begin(), past)) - 1);
    return {first, last};
}

QVariantList PlayedMeasures::writtenMeasuresIn(double from, double to) const {
    const QVariantList played = playedMeasuresIn(from, to);
    if (played.isEmpty()) {
        return {};
    }
    const auto first = static_cast<std::size_t>(played[0].toInt());
    const auto length = static_cast<std::size_t>(played[1].toInt()) - first + 1;
    const auto [least, greatest] =
        std::ranges::minmax(line().subspan(first, length), {}, &audio::PlayedMeasure::measure);
    return {static_cast<int>(least.measure), static_cast<int>(greatest.measure)};
}

int PlayedMeasures::nearestStart(double seconds, int atMost) const {
    if (line().empty()) {
        return -1;
    }
    int best = 0;
    for (int played = 1; played <= onLine(atMost); ++played) {
        if (std::abs(seconds - startOf(played)) < std::abs(seconds - startOf(best))) {
            best = played;
        }
    }
    return best;
}

int PlayedMeasures::nearestEnd(double seconds, int atLeast) const {
    if (line().empty()) {
        return -1;
    }
    int best = onLine(atLeast);
    for (int played = best + 1; played < count(); ++played) {
        if (std::abs(seconds - endOf(played)) <= std::abs(seconds - endOf(best))) {
            best = played;
        }
    }
    return best;
}

double PlayedMeasures::stepFrom(double seconds, bool forward) const {
    const int at = playedMeasureAt(seconds);
    if (at < 0) {
        return 0.0;
    }
    if (forward) {
        return at + 1 < count() ? startOf(at + 1) : endOf(at);
    }
    if (seconds > startOf(at) + kStepBack) {
        return startOf(at);
    }
    return startOf(at - 1);
}

QVariantList PlayedMeasures::startsEvery(int step) const {
    QVariantList starts;
    if (step < 1) {
        return starts;
    }
    starts.reserve((count() + step - 1) / step);
    for (int played = 0; played < count(); played += step) {
        starts.append(startOf(played));
    }
    return starts;
}

QVariantList sectionsAsPlayed(const core::Song& song, std::span<const audio::PlayedMeasure> line) {
    // The section each written measure is in: the last named by then.
    std::vector<std::string_view> inForce(song.measureCount());
    std::string_view current;
    for (std::size_t measure = 0; measure < inForce.size(); ++measure) {
        if (const std::string& name = song.measureHeader(measure).section; !name.empty()) {
            current = name;
        }
        inForce[measure] = current;
    }
    QVariantList marks;
    std::string_view shown;
    for (const audio::PlayedMeasure& played : line) {
        if (played.measure >= inForce.size()) {
            continue;
        }
        const std::string_view name = inForce[played.measure];
        if (name != shown || !song.measureHeader(played.measure).section.empty()) {
            marks.append(
                QVariantMap{{QStringLiteral("name"),
                             QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()))},
                            {QStringLiteral("seconds"), played.start}});
        }
        shown = name;
    }
    return marks;
}

} // namespace ghostnote::app
